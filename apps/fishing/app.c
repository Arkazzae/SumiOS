/* Fishing with the device as the rod: swing it to cast, wait for the bite, jerk it to strike, lean
 * back to wind in. Space, Enter and the arrows do the same without moving it. */
#include <math.h>
#include <string.h>

#include "fishing.h"

enum {
    HOLD_FILL = 500000,  /* Space held this long without a swing fills the strength by itself, */
    FILL_TIME = 1600000, /* up and down again in this time. */
    NOTE_TIME = 3000000,
    LATE = 25000, /* A key can come a frame after the picture it answers. */
    POLL = 1000000,
    SENSOR_WAKES = 1000000, /* Longer than the motion sensor needs to start. */
    SHORTEST = 5,           /* Metres. */
    LONGEST = 60,
    NO_PITCH = INT32_MIN,
};

/* Tones: hertz and milliseconds. */
enum {
    SPLASH_HZ = 330,
    SPLASH_MS = 60,
    NIBBLE_HZ = 150,
    NIBBLE_MS = 40,
    BITE_HZ = 880,
    BITE_MS = 120,
    CAUGHT_HZ = 1320,
    CAUGHT_MS = 150,
    BROKE_HZ = 110,
    BROKE_MS = 300,
};

static hour_t hour_now(void)
{
    os_time_t t;
    if (!os_time(&t))
        return EVENING;
    if (t.hour >= 21 || t.hour < 5)
        return NIGHT;
    return t.hour < 8 || t.hour >= 18 ? EVENING : DAY;
}

static void say(game_t *g, text_t note, int64_t at)
{
    g->note = (int16_t)note;
    g->note_until = at + NOTE_TIME;
}

static void go(game_t *g, screen_t screen)
{
    g->screen = screen;
    g->note = NO_NOTE;
    g->holding = false;
    if (screen == CAST)
        g->hour = hour_now();
}

static bool valid(const record_t *r)
{
    if (r->version != RECORD_VERSION || r->best_throw > LONGEST)
        return false;
    /* The lengths are not compared with the table, so a change there never costs an album. */
    for (int k = 0; k < KINDS; k++)
        if (!r->count[k] != !r->longest[k] || r->longest[k] > 999)
            return false;
    return true;
}

static void save(const game_t *g)
{
    os_save("record", &g->record, sizeof g->record);
}

/* --- Casting --- */

static int fill(int64_t held)
{
    int up = (int)(held % FILL_TIME * 2000 / FILL_TIME);
    return up <= 1000 ? up : 2000 - up;
}

static void cast(game_t *g, int strength)
{
    int root = (int)sqrtf((float)(strength * 1000));
    g->metres = (uint8_t)(SHORTEST + ((LONGEST - SHORTEST) * root + 500) / 1000);
    g->best_before = g->record.best_throw;
    if (g->metres > g->record.best_throw)
        g->record.best_throw = g->metres;
    g->record.throws++;
    go(g, FLY);
}

static void let_go(game_t *g, int64_t at)
{
    int64_t held = at > g->hold_at ? at - g->hold_at : 0;
    int swing = motion_swing(&g->motion, at);
    g->holding = false;
    if (swing)
        cast(g, swing);
    else if (held >= HOLD_FILL)
        cast(g, fill(held - HOLD_FILL));
    else
        say(g, g->sensor ? TEXT_SWING_HARDER : TEXT_HOLD_LONGER, at);
}

static void hold(game_t *g, int64_t at)
{
    g->holding = true;
    g->hold_at = at;
}

/* What the rod on the screen shows. */
static void look(game_t *g, int64_t now)
{
    int bend = 0;
    if (g->holding) {
        int64_t held = now - g->hold_at;
        bend = motion_swing(&g->motion, now);
        if (held >= HOLD_FILL && !motion_swinging(&g->motion, now)) {
            int filled = fill(held - HOLD_FILL);
            bend = filled > bend ? filled : bend;
        }
    }
    g->bend = (int16_t)(bend / 25 * 25);
    g->rod = (int16_t)(g->sensor ? motion_rod(&g->motion) / 5 * 5 : 0);
}

/* --- Waiting --- */

static void new_fish(game_t *g, int64_t at)
{
    g->fish = fish_next(at, g->metres, g->hour);
    g->heard = 0;
}

static void splash(game_t *g, int64_t at)
{
    os_tone(SPLASH_HZ, SPLASH_MS);
    go(g, WAIT);
    g->splash_at = g->jerk_at = at;
    new_fish(g, at);
}

static void hook(game_t *g, int64_t at)
{
    go(g, REEL);
    g->kind = g->fish.kind;
    g->cm = g->fish.cm;
    reel_start(&g->reel, g->metres, g->kind, at);
    g->hooked_pitch = g->sensor ? motion_held(&g->motion) : NO_PITCH;
    g->wind_key = g->give_key = false;
}

/* A jerk of the device, Space or Enter. */
static void pull(game_t *g, int64_t at, bool by_key)
{
    switch (fish_phase(&g->fish, at)) {
    case NIBBLE:
        say(g, TEXT_TOO_SOON, at);
        new_fish(g, at);
        break;
    case BITE:
        hook(g, at);
        break;
    case GONE:
        break;
    default:
        if (by_key)
            say(g, TEXT_WAIT_FOR_BITE, at);
    }
}

static void watch(game_t *g, int64_t now)
{
    if (g->sensor && motion_jerk(&g->motion, g->jerk_at))
        pull(g, now, false);
    g->jerk_at = now;
    if (g->screen != WAIT)
        return;
    phase_t phase = fish_phase(&g->fish, now);
    if (phase == GONE && now >= g->fish.bite_end + LATE) {
        say(g, TEXT_TOO_LATE, now);
        new_fish(g, now);
    } else if (phase == BITE && g->heard != BITE_HEARD) {
        os_tone(BITE_HZ, BITE_MS);
        g->heard = BITE_HEARD;
    } else if (phase == NIBBLE && g->heard != fish_nibble(&g->fish, now)) {
        os_tone(NIBBLE_HZ, NIBBLE_MS);
        g->heard = (uint8_t)fish_nibble(&g->fish, now);
    }
}

/* --- Winding in --- */

static void land(game_t *g)
{
    record_t *r = &g->record;
    g->verdict = !r->count[g->kind] ? FIRST : g->cm > r->longest[g->kind] ? LONGER : SHORTER;
    r->count[g->kind] += r->count[g->kind] < UINT16_MAX;
    r->longest[g->kind] = g->cm > r->longest[g->kind] ? g->cm : r->longest[g->kind];
    save(g);
    os_tone(CAUGHT_HZ, CAUGHT_MS);
    go(g, CAUGHT);
}

static void reel(game_t *g, int64_t now)
{
    if (g->sensor && g->hooked_pitch == NO_PITCH)
        g->hooked_pitch = motion_held(&g->motion);
    int wind = (g->wind_key - g->give_key) * 1000;
    if (!wind && g->sensor)
        wind = motion_lean(&g->motion, g->hooked_pitch);
    switch (reel_step(&g->reel, now, wind)) {
    case LANDED:
        land(g);
        break;
    case BROKE:
        os_tone(BROKE_HZ, BROKE_MS);
        go(g, CAST);
        say(g, TEXT_BROKE, now);
        break;
    default:
        break;
    }
}

/* --- My fish --- */

static void choose(game_t *g, int by)
{
    int at = g->chosen + by;
    if (at < 0 || at >= KINDS)
        return;
    g->chosen = (uint8_t)at;
    int row = at / 4;
    g->top = (uint8_t)(row < g->top ? row : row > g->top + 1 ? row - 1 : g->top);
}

static void album(game_t *g, int64_t at)
{
    if (g->screen == ALBUM) {
        go(g, g->back);
        if (g->screen == WAIT)
            new_fish(g, at);
    } else {
        g->back = g->screen;
        go(g, ALBUM);
    }
}

/* --- The app --- */

static void open(void *app, int64_t now)
{
    game_t *g = app;
    if (os_load("record", &g->record, sizeof g->record) != sizeof g->record || !valid(&g->record))
        g->record = (record_t){.version = RECORD_VERSION};
    g->shown.screen = NO_SCREEN;
    g->sensor = true;
    g->waking = now + SENSOR_WAKES;
    go(g, CAST);
}

static void close(void *app)
{
    save(app);
}

static void space(game_t *g, os_key_kind_t kind, int64_t now)
{
    if (kind == OS_RELEASE && g->holding)
        let_go(g, now);
    if (kind != OS_PRESS)
        return;
    if (g->screen == CAUGHT)
        go(g, CAST);
    if (g->screen == CAST)
        hold(g, now);
    else if (g->screen == WAIT)
        pull(g, now, true);
}

static void enter(game_t *g, int64_t now)
{
    if (g->screen == CAST)
        say(g, g->sensor ? TEXT_SWING_HARDER : TEXT_HOLD_LONGER, now);
    else if (g->screen == WAIT)
        pull(g, now, true);
    else if (g->screen == CAUGHT)
        go(g, CAST);
    else if (g->screen == ALBUM)
        album(g, now);
}

static void arrow(game_t *g, const os_key_t *key)
{
    bool down = key->code == OS_KEY_DOWN, up = key->code == OS_KEY_UP;
    if (g->screen == REEL && key->kind != OS_REPEAT) {
        g->wind_key = down ? key->kind == OS_PRESS : g->wind_key;
        g->give_key = up ? key->kind == OS_PRESS : g->give_key;
    } else if (g->screen == ALBUM && key->kind != OS_RELEASE) {
        choose(g, down ? 4 : up ? -4 : key->code == OS_KEY_LEFT ? -1 : 1);
    } else if (g->screen == WAIT && down && key->kind == OS_PRESS) {
        go(g, CAST);
    }
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    game_t *g = app;
    bool press = key->kind == OS_PRESS;
    switch (key->code) {
    case OS_KEY_ESC:
        if (press && g->screen == CAST)
            return false;
        if (press && g->screen == ALBUM)
            album(g, now);
        else if (press)
            go(g, CAST);
        return true;
    case OS_KEY_TAB:
        if (press &&
            (g->screen == CAST || g->screen == WAIT || g->screen == CAUGHT || g->screen == ALBUM))
            album(g, now);
        return true;
    case ' ':
        space(g, key->kind, now);
        return true;
    case OS_KEY_ENTER:
        if (press)
            enter(g, now);
        return true;
    case OS_KEY_UP:
    case OS_KEY_DOWN:
    case OS_KEY_LEFT:
    case OS_KEY_RIGHT:
        arrow(g, key);
        return true;
    default:
        return false;
    }
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    game_t *g = app;
    os_tilt_t tilt;
    if (os_tilt(&tilt)) {
        g->sensor = true;
        g->waking = 0;
        motion_add(&g->motion, &tilt, now);
    } else {
        /* It takes a quarter of a second to start. Until then the hints stay those for a swing. */
        g->sensor = now < g->waking;
        motion_forget(&g->motion);
    }
    if (g->note != NO_NOTE && now >= g->note_until)
        g->note = NO_NOTE;

    if (g->screen == FLY && g->shown.screen == FLY && now >= g->shown_at + flight_time(g->metres))
        splash(g, now);
    else if (g->screen == WAIT)
        watch(g, now);
    else if (g->screen == REEL)
        reel(g, now);
    if (g->screen == CAST)
        look(g, now);
    if (g->shown.screen != g->screen)
        g->shown_at = now;

    int64_t next = paint(g, s, now);
    if (g->note != NO_NOTE && g->note_until < next)
        next = g->note_until;
    if (g->screen == WAIT && g->fish.bite_at > now && g->fish.bite_at < next)
        next = g->fish.bite_at;
    if (g->screen == WAIT && g->fish.bite_end + LATE < next)
        next = g->fish.bite_end + LATE;
    if (g->screen == CAST && now + POLL < next)
        next = now + POLL;
    return next > now ? next : now;
}

const os_app_t app_fishing = {SUMIOS_API, sizeof(game_t), open, close, key, draw};
