#include <stdlib.h>
#include <string.h>

#include "stage/stage.h"
#include "test.h"
#include "words.h"

#include "fishing.h"

extern const os_app_t app_fishing;

enum {
    PIKE,
    PERCH,
    CARP,
    BOOT,
    TROUT,
    CATFISH,
    BREAM,
    ROACH,
    ZANDER,
    EEL,
    TENCH,
    CAN,
    BOTTLE,
    CROWN
};
enum { STEP = 17, SECOND = 1000000 };

static void at_hour(int hour)
{
    stage_time(&(os_time_t){2026, 12, 17, 3, (uint8_t)hour, 0, 0, 60});
}

static void keep(const record_t *r)
{
    os_save("record", r, sizeof *r);
}

static record_t kept(void)
{
    record_t r = {0};
    os_load("record", &r, sizeof r);
    return r;
}

/* --- What lives in the water, without the screen --- */

static void test_kinds(void)
{
    int picked[KINDS] = {0}, crowns = 0, far = 0;
    for (int hour = DAY; hour <= NIGHT; hour++) {
        for (int metres = 5; metres <= 60; metres++) {
            for (uint32_t r = 0; r < 2000; r++) {
                int k = fish_pick(metres, (hour_t)hour, r * 2654435761u);
                CHECK(kinds[k].metres <= metres && kinds[k].hours & 1 << hour);
                picked[k]++;
                if (metres >= 50) {
                    far++;
                    crowns += k == CROWN;
                }
            }
        }
    }
    for (int k = 0; k < KINDS; k++)
        CHECK(picked[k] > 0);
    /* The crown is the rarest find, and only far out. */
    CHECK(crowns * 50 < far);
    CHECK(fish_pick(5, NIGHT, 12345) != CATFISH);

    /* Nobody waits longer than 25 seconds, and the shadow and the nibbles come before the bite. */
    stage_random(7);
    for (int i = 0; i < 3000; i++) {
        int64_t from = (int64_t)i * SECOND;
        fish_t f = fish_next(from, 5 + i % 56, (hour_t)(i % 3));
        CHECK(f.bite_at >= from + WAIT_LEAST && f.bite_at <= from + WAIT_MOST);
        CHECK(f.near_at >= from && f.near_at < f.bite_at && f.bite_end > f.bite_at);
        CHECK(f.nibbles >= 1 && f.nibbles <= 3);
        CHECK(f.bite_at - f.nibbles * NIBBLE_GAP >= from + SECOND);
        CHECK(f.cm >= kinds[f.kind].cm_least && f.cm <= kinds[f.kind].cm_most);
        CHECK(fish_phase(&f, from) == QUIET || f.near_at == from);
        CHECK(fish_phase(&f, f.bite_at - NIBBLE_GAP) == NIBBLE);
        CHECK(fish_phase(&f, f.bite_at) == BITE && fish_phase(&f, f.bite_end) == GONE);
        CHECK(fish_dip(&f, f.bite_at - NIBBLE_GAP + NIBBLE_TIME / 3) > 900);
        CHECK(fish_size(&f) >= 0 && fish_size(&f) <= 1000);
    }
    CHECK_EQ(kind_grams(PIKE, 74), 3099);
}

static void test_fight(void)
{
    /* Winding in all the time breaks the line against a strong fish, giving line never does. */
    stage_random(3);
    reel_t r;
    reel_start(&r, 60, CATFISH, 0);
    reel_end_t end = REELING;
    for (int64_t t = 0; end == REELING && t < 60 * SECOND; t += 16812)
        end = reel_step(&r, t, 1000);
    CHECK(end == BROKE);

    reel_start(&r, 60, CATFISH, 0);
    for (int64_t t = 0; t < 60 * SECOND; t += 16812)
        CHECK(reel_step(&r, t, -1000) == REELING);
    CHECK(r.left == 80000 && r.strain == 0);

    /* A boot hardly pulls, so winding brings it in. A gap of an hour counts as one step. */
    reel_start(&r, 20, BOOT, 0);
    end = REELING;
    for (int64_t t = 0; end == REELING && t < 60 * SECOND; t += 16812)
        end = reel_step(&r, t, 1000);
    CHECK(end == LANDED);
    reel_start(&r, 20, BOOT, 0);
    CHECK(reel_step(&r, 3600LL * SECOND, 1000) == REELING && r.left > 19000);
    CHECK(reel_step(&r, 0, 1000) == REELING);
}

/* --- The sensor, without the screen --- */

static void add(motion_t *m, int64_t *at, int x, int y, int z)
{
    *at += 16812;
    motion_add(m, &(os_tilt_t){(int16_t)x, (int16_t)y, (int16_t)z}, *at);
}

static void test_motion(void)
{
    motion_t m = {0};
    int64_t at = 0;
    /* Lying still, then carried about: no swing and no jerk. */
    for (int i = 0; i < 60; i++)
        add(&m, &at, 0, 866, 500);
    CHECK(motion_swing(&m, at) == 0 && motion_rod(&m) == 0);
    int64_t since = at;
    for (int i = 0; i < 120; i++)
        add(&m, &at, 30 * (i % 7 - 3), 866 + 60 * (i % 8 < 4 ? i % 4 : 4 - i % 4) - 120, 500);
    CHECK(motion_swing(&m, at) == 0 && !motion_jerk(&m, since));

    /* A jerk counts once, a sensor stuck at its end does not go on jerking. */
    since = at;
    add(&m, &at, 2000, 2000, 2000);
    CHECK(motion_jerk(&m, since));
    since = at;
    for (int i = 0; i < 20; i++)
        add(&m, &at, 2000, 2000, 2000);
    CHECK(!motion_jerk(&m, since));
    CHECK(motion_swing(&m, at) == 1000);

    /* The largest readings there are do not overflow. */
    for (int i = 0; i < 50; i++)
        add(&m, &at, i % 2 ? INT16_MIN : INT16_MAX, INT16_MIN, INT16_MAX);
    CHECK(motion_swing(&m, at) == 1000);

    /* Leaning back from where the fish was hooked winds, leaning forward gives line. */
    motion_forget(&m);
    add(&m, &at, 0, 866, 500);
    int32_t hooked = motion_pitch(&m);
    CHECK_EQ(hooked, 300);
    add(&m, &at, 0, 500, 866);
    CHECK_EQ(motion_lean(&m, hooked), 1000);
    add(&m, &at, 0, 985, 174);
    CHECK(motion_lean(&m, hooked) < -500);
    add(&m, &at, 0, 860, 510);
    CHECK_EQ(motion_lean(&m, hooked), 0);
    /* Lying in bed, holding it above the face: it works from there too. */
    add(&m, &at, 0, -500, -866);
    hooked = motion_pitch(&m);
    add(&m, &at, 0, -866, -500);
    CHECK(motion_lean(&m, hooked) == -1000 || motion_lean(&m, hooked) == 1000);
}

/* --- Keys that come a frame after the picture, calling the app directly --- */

static void test_late_keys(void)
{
    game_t *g = calloc(1, sizeof *g);
    uint16_t *pixels = aligned_alloc(16, GFX_W * GFX_ROWS * sizeof *pixels);
    gfx_surface_t s;
    gfx_surface_init(&s, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    stage_tilt(NULL);
    app_fishing.open(g, 0);
    const fish_t fish = {.near_at = 1 * SECOND,
                         .bite_at = 5 * SECOND,
                         .bite_end = 5900000,
                         .cm = 20,
                         .kind = PERCH,
                         .nibbles = 1};
    os_key_t space = {' ', 0, OS_PRESS};

    /* The picture after the end still shows the bite; the key pressed before the end hooks. */
    g->screen = WAIT;
    g->metres = 20;
    g->fish = fish;
    app_fishing.draw(g, &s, 4990000);
    app_fishing.draw(g, &s, 5 * SECOND);
    app_fishing.draw(g, &s, 5910000);
    CHECK(g->screen == WAIT && g->fish.bite_at == fish.bite_at);
    app_fishing.key(g, &space, 5895000);
    CHECK(g->screen == REEL && g->kind == PERCH);
    /* A key older than the picture of the bite was a pull at the nibble before it. */
    g->screen = WAIT;
    g->fish = fish;
    app_fishing.draw(g, &s, 5 * SECOND);
    app_fishing.key(g, &space, 3800000);
    CHECK(g->screen == WAIT && g->note == TEXT_TOO_SOON && g->fish.bite_at > 7 * SECOND);
    /* Too late: the next picture says so, a key from just after the end changes nothing. */
    g->fish = fish;
    g->note = NO_NOTE;
    app_fishing.draw(g, &s, 5930000);
    CHECK(g->screen == WAIT && g->note == TEXT_TOO_LATE);
    app_fishing.key(g, &space, 5920000);
    CHECK(g->screen == WAIT);

    /* Letting go of Space a frame before the picture that showed holding it still casts. */
    g->screen = CAST;
    g->note = NO_NOTE;
    app_fishing.key(g, &space, 10 * SECOND);
    app_fishing.draw(g, &s, 10800000);
    app_fishing.key(g, &(os_key_t){' ', 0, OS_RELEASE}, 10790000);
    CHECK(g->screen == FLY);
    /* A release without a press does nothing. */
    g->screen = CAST;
    app_fishing.key(g, &(os_key_t){' ', 0, OS_RELEASE}, 11 * SECOND);
    CHECK(g->screen == CAST && g->note == NO_NOTE);

    /* Waiting draws the float and the rings only, not the whole screen. */
    g->screen = WAIT;
    g->splash_at = 20 * SECOND;
    g->fish = fish_next(20 * SECOND, 20, EVENING);
    g->fish.near_at = g->fish.bite_at = g->fish.bite_end = 1000LL * SECOND;
    app_fishing.draw(g, &s, 20 * SECOND);
    gfx_surface_clean(&s);
    app_fishing.draw(g, &s, 20 * SECOND + 33333);
    CHECK(s.dirty_x0 >= 58 && s.dirty_x1 <= 168);
    /* The cast screen without a sensor does not draw again by itself. */
    g->screen = CAST;
    app_fishing.draw(g, &s, 21 * SECOND);
    gfx_surface_clean(&s);
    app_fishing.draw(g, &s, 22 * SECOND);
    CHECK(s.dirty_x0 >= s.dirty_x1);

    stage_tilt(&(os_tilt_t){0, 0, 1000});
    free(pixels);
    free(g);
}

/* --- Through the stage, as a person plays --- */

/* Holds Space with the device still, so the strength fills by itself, and lets go. `seed` decides
 * what comes to the float. */
static void hold_and_cast(int ms, uint32_t seed)
{
    stage_key(' ', 0, OS_PRESS);
    stage_wait(ms);
    stage_random(seed);
    stage_key(' ', 0, OS_RELEASE);
}

static void sense(int x, int y, int z)
{
    x = x > 2000 ? 2000 : x;
    y = y > 2000 ? 2000 : y;
    z = z > 2000 ? 2000 : z;
    stage_tilt(&(os_tilt_t){(int16_t)x, (int16_t)y, (int16_t)z});
    stage_wait(STEP);
}

/* Held in both hands, the screen leaning back a little. */
static void still(int ms)
{
    for (int t = 0; t < ms; t += STEP)
        sense(0, 866, 500);
}

/* Winds up backwards, swings forward in `ms` with up to `peak` more than gravity, lets go of Space
 * at the end and brakes. Readings beyond 2 g are cut off, as the sensor does. */
static void swing(int peak, int ms)
{
    stage_key(' ', 0, OS_PRESS);
    for (int i = 1; i <= 18; i++)
        sense(0, 866 - 366 * i / 18, 500 + 366 * i / 18);
    int n = ms / STEP;
    for (int i = 1; i <= n; i++) {
        int extra = peak * (i <= n / 2 ? i : n + 1 - i) / (n / 2);
        sense(0, 500 + 366 * i / n + extra, 866 - 366 * i / n + extra / 2);
    }
    stage_key(' ', 0, OS_RELEASE);
    for (int i = 0; i < 3; i++)
        sense(0, 866 - peak / 3, 500);
    still(100);
}

static int thrown(void (*how)(void))
{
    stage_forget();
    stage_open(&app_fishing);
    still(500);
    how();
    stage_close();
    return kept().best_throw;
}

static void soft(void)
{
    swing(800, 200);
}

static void good(void)
{
    swing(1500, 200);
}

static void hard(void)
{
    swing(3000, 170);
}

/* The sensor stops answering in the middle of a swing held long enough: the strength fills. */
static void lost(void)
{
    stage_key(' ', 0, OS_PRESS);
    sense(0, 500, 866);
    stage_tilt(NULL);
    stage_wait(600);
    stage_key(' ', 0, OS_RELEASE);
    stage_tilt(&(os_tilt_t){0, 866, 500});
}

static void test_swings(void)
{
    int a = thrown(soft), b = thrown(good), c = thrown(hard);
    CHECK(a >= 5 && a < b && b < c && c >= 50);
    CHECK(thrown(lost) >= 5);

    /* Carried about while Space is pressed briefly: no swing, so it says what to do. */
    stage_forget();
    stage_open(&app_fishing);
    stage_key(' ', 0, OS_PRESS);
    for (int i = 0; i < 20; i++)
        sense(30 * (i % 5 - 2), 866 + (i % 8 < 4 ? i % 4 : 4 - i % 4) * 60 - 120, 500);
    stage_key(' ', 0, OS_RELEASE);
    CHECK(stage_picture("swing-hint"));
    still(3100);
    CHECK(stage_picture("cast-day"));
    stage_close();
    CHECK_EQ(kept().throws, 0);
}

/* A seed for the fight: the fish waits at least `calm` before it pulls for at least `spell`, then
 * waits at least `calm_after`. */
static uint32_t fight_seed(int metres, int kind, int64_t calm, int64_t spell, int64_t calm_after)
{
    for (uint32_t seed = 1;; seed++) {
        stage_random(seed);
        reel_t r;
        reel_start(&r, metres, kind, 0);
        int64_t at = r.spell_at, end = r.spell_end;
        reel_step(&r, end, 0);
        if (at >= calm && end - at >= spell && r.spell_at - end >= calm_after)
            return seed;
    }
}

static reel_t fight(uint32_t seed, int metres, int kind)
{
    reel_t r;
    stage_random(seed);
    reel_start(&r, metres, kind, 0);
    return r;
}

static void test_round(void)
{
    stage_forget();
    stage_language("pl");
    at_hour(19);
    stage_open(&app_fishing);
    CHECK(stage_picture("fish-cast"));
    stage_close();

    /* The record of 38 m is beaten in the air. */
    keep(&(record_t){.version = RECORD_VERSION, .best_throw = 38});
    stage_open(&app_fishing);
    hold_and_cast(790, 1);
    stage_wait(370);
    CHECK(stage_picture("fish-fly"));
    stage_wait(370);
    CHECK(stage_picture("fly-record"));
    stage_press(OS_KEY_ESC, 0);

    /* 31 m out, a perch comes closer and nibbles. Pulling at a nibble scares it away. */
    hold_and_cast(662, 14984);
    stage_wait(727 + 14300);
    CHECK(stage_picture("fish-wait"));
    stage_wait(700);
    CHECK(stage_tone() == 150);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("too-soon"));
    stage_close();
    CHECK_EQ(kept().throws, 2);

    at_hour(22);
    stage_open(&app_fishing);
    hold_and_cast(662, 24928);
    stage_wait(727 + 14300);
    CHECK(stage_picture("fish-night"));
    stage_close();

    /* A pike of 74 cm, longer than the one caught before: strike, wind in, give line, land it. */
    at_hour(19);
    keep(&(record_t){.version = RECORD_VERSION, .best_throw = 38, .count = {1}, .longest = {60}});
    stage_open(&app_fishing);
    hold_and_cast(505, 4505);
    stage_wait(570 + 9170 + 200);
    CHECK(stage_picture("fish-bite"));
    CHECK(stage_tone() == 880);
    uint32_t seed = fight_seed(14, PIKE, 1300000, 1500000, 3000000);
    reel_t plan = fight(seed, 14, PIKE);
    stage_random(seed);
    stage_press(' ', 0);
    CHECK(stage_picture("fish-reel"));
    stage_wait((int)(plan.spell_at - 1450000) / 1000);
    stage_key(OS_KEY_DOWN, 0, OS_PRESS);
    stage_wait(1450 + 1300);
    CHECK(stage_picture("fish-pull"));
    stage_key(OS_KEY_DOWN, 0, OS_RELEASE);
    stage_wait((int)(plan.spell_end - plan.spell_at) / 1000 - 1300 + 50);
    stage_key(OS_KEY_DOWN, 0, OS_PRESS);
    stage_wait(3000);
    stage_key(OS_KEY_DOWN, 0, OS_RELEASE);
    CHECK(stage_picture("fish-caught"));
    CHECK(stage_tone() == 1320);
    stage_close();
    /* Saved at once, and checked when it is loaded. */
    record_t r = kept();
    CHECK(r.count[PIKE] == 2 && r.longest[PIKE] == 74);

    keep(
        &(record_t){.version = RECORD_VERSION, .count = {1, 3, 2, 1}, .longest = {74, 31, 52, 29}});
    stage_open(&app_fishing);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("fish-album"));
    stage_close();
    stage_language("en");
}

/* The rod makes room for the hint in every language. */
static void test_hint(const char *language)
{
    stage_forget();
    stage_language(language);
    at_hour(19);
    stage_tilt(NULL);
    stage_open(&app_fishing);
    stage_wait(1200);
    CHECK(pictured("cast-keys", language));
    stage_close();
    stage_language("en");
    stage_tilt(&(os_tilt_t){0, 866, 500});
}

/* Without the sensor: the keys do everything, and the hints name them. */
static void test_keys(void)
{
    stage_forget();
    at_hour(19);
    stage_tilt(NULL);
    stage_open(&app_fishing);
    stage_wait(500);
    CHECK(stage_picture("cast-starting")); /* The sensor may still be starting. */
    stage_wait(700);
    CHECK(stage_picture("cast-keys"));
    stage_press(' ', 0);
    CHECK(stage_tone() == 0);
    stage_hold(' ', 400);
    stage_wait(100);
    CHECK(kept().throws == 0);
    hold_and_cast(522, 4505);
    stage_wait(570 + 9170 + 200);
    CHECK(stage_picture("bite-keys"));
    stage_random(fight_seed(14, PIKE, 0, 1600000, 0));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("reel-keys"));
    stage_key(OS_KEY_UP, 0, OS_PRESS);
    stage_wait(1000);
    stage_key(OS_KEY_UP, 0, OS_RELEASE);
    stage_key(OS_KEY_DOWN, 0, OS_PRESS);
    for (int i = 0; i < 500 && stage_tone() != 110; i++)
        stage_wait(STEP);
    stage_key(OS_KEY_DOWN, 0, OS_RELEASE);
    CHECK(stage_picture("broke"));
    stage_wait(3100);
    CHECK(stage_picture("cast-keys"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    stage_tilt(&(os_tilt_t){0, 866, 500});
}

/* By day, with the sensor: a jerk hooks, leaning back winds in. */
static void test_day(void)
{
    stage_forget();
    at_hour(12);
    stage_open(&app_fishing);
    still(200);
    hold_and_cast(662, 190);
    still(727 + 5000);
    CHECK(stage_picture("wait-day"));
    still(2140 + 150);
    for (int i = 0; i < 6; i++)
        sense(300, 1900, 1400);
    still(200);
    for (int n = 0; n < 1000 && stage_tone() != 1320; n++)
        sense(0, 500, 866);
    still(500);
    CHECK(stage_picture("caught-bottle"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    CHECK(kept().count[BOTTLE] == 1);

    /* Every kind caught once: all of them in colour, three rows down. */
    record_t all = {.version = RECORD_VERSION, .best_throw = 60, .throws = 99};
    for (int k = 0; k < KINDS; k++) {
        all.count[k] = (uint16_t)(k + 1);
        all.longest[k] = kinds[k].cm_most;
    }
    keep(&all);
    stage_open(&app_fishing);
    stage_press(OS_KEY_TAB, 0);
    for (int i = 0; i < 4; i++)
        stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("album-all"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

/* Saved values that are cut off, too long, from another version or out of range start fresh. */
static void test_saved(void)
{
    record_t good = {.version = RECORD_VERSION, .best_throw = 30, .count = {2}, .longest = {50}};
    record_t bad[4] = {good, good, good, good};
    bad[0].version = 9;
    bad[1].best_throw = 200;
    bad[2].longest[PIKE] = 1000;
    bad[3].count[PIKE] = 0;
    for (int i = 0; i < 6; i++) {
        stage_forget();
        if (i < 4) {
            keep(&bad[i]);
        } else {
            uint8_t bytes[sizeof good + 8] = {RECORD_VERSION};
            os_save("record", bytes, i == 4 ? sizeof good - 1 : sizeof bytes);
        }
        stage_open(&app_fishing);
        stage_close();
        record_t r = kept();
        CHECK(r.version == RECORD_VERSION && r.best_throw == 0 && r.count[PIKE] == 0);
    }
    stage_forget();
    keep(&good);
    stage_open(&app_fishing);
    stage_close();
    CHECK(kept().count[PIKE] == 2);
}

/* Esc leads out of every screen, back to casting and from there out of the app. */
static void test_esc(void)
{
    stage_forget();
    at_hour(19);
    stage_open(&app_fishing);
    hold_and_cast(600, 1);
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ESC, 0);
    hold_and_cast(600, 1);
    stage_wait(2000);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    CHECK_EQ(kept().throws, 2);
}

/* Every text has room where it stands. */
static void words(void)
{
    static const text_place_t places[] = {
        /* Left of the line that hangs from the rod, and the rod steps aside by 30 px at most. */
        {TEXT_SWING, OS_FONT_19_BOLD, 160, 0},
        {TEXT_HOLD, OS_FONT_19_BOLD, 160, 0},
        {TEXT_LET_GO, OS_FONT_14, 158, 0},
        {TEXT_LET_GO_IN_TIME, OS_FONT_14, 158, 0},
        {TEXT_SWING_HARDER, OS_FONT_12, 216, 0},
        {TEXT_HOLD_LONGER, OS_FONT_12, 216, 0},
        {TEXT_NEW_RECORD, OS_FONT_12, 216, 0},
        {TEXT_QUIET, OS_FONT_12, 216, 0},
        {TEXT_BROKE, OS_FONT_12, 216, 0},
        {TEXT_TOO_LATE, OS_FONT_12, 216, 0},
        {TEXT_TOO_SOON, OS_FONT_12, 150, 0}, /* Next to the metres at night. */
        {TEXT_WAIT_FOR_BITE, OS_FONT_12, 150, 0},
        {TEXT_STRIKE_HOW, OS_FONT_14_BOLD, 216, 0},
        {TEXT_STRIKE_KEYS, OS_FONT_14_BOLD, 216, 0},
    };
    WORDS_FIT(places);
    both_fit(TEXT_GIVE, OS_FONT_19_BOLD, TEXT_GIVE_KEYS, OS_FONT_14, 216);
    both_fit(TEXT_GIVE, OS_FONT_19_BOLD, TEXT_GIVE_HOW, OS_FONT_14, 216);
    both_fit(TEXT_WIND, OS_FONT_15_BOLD, TEXT_WIND_KEYS, OS_FONT_14, 216);
    both_fit(TEXT_WIND, OS_FONT_15_BOLD, TEXT_WIND_HOW, OS_FONT_14, 216);
    char line[48];
    for (int l = 0; l < TEXT_LANGUAGES; l++)
        for (int k = 0; k < KINDS; k++) {
            /* In the album, with a large count and the longest one. */
            const char *lang = text_codes[l], *name = text_in(lang, kinds[k].name);
            int used = text_wide(name, OS_FONT_19_BOLD) + 8;
            CHECK(fits(lang, text_in(lang, TEXT_NOT_YET), OS_FONT_14, 216 - used, 0));
            used += text_wide(text_cm(lang, line, sizeof line, 188), OS_FONT_15_BOLD) + 8;
            CHECK(fits(lang, text_caught(lang, line, sizeof line, 25), OS_FONT_14, 216 - used, 0));
        }
}

int main(void)
{
    test_kinds();
    test_fight();
    test_motion();
    test_late_keys();
    test_swings();
    test_round();
    test_keys();
    test_hint("pl");
    for (int i = 0; i < LANGUAGES; i++)
        test_hint(languages[i]);
    test_day();
    test_saved();
    test_esc();
    words();
    TEST_END();
}
