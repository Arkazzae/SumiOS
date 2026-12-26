/* The Games screen: the chosen game on its cover, and the row of games with Store at the end.
 *
 * The ring is at the launcher's target and follows its spring. The row moves only when the chosen
 * place would leave the screen, so the ring travels and the row mostly stands. A cover is asked of
 * the caller once when the chosen game changes, into the picture memory it lends. */
#include "internal.h"

enum {
    MARGIN = 12,
    RIGHT = GFX_W - MARGIN - UI_GAMES_SMALL_W, /* The furthest a whole place goes to the right. */
};

static int place_count(const shell_t *sh)
{
    return row_count(sh);
}

static int chosen(const shell_t *sh)
{
    return (int)sh->launcher.target;
}

/* The app at a place, or -1 for Store. */
static int app_at(const shell_t *sh, int place)
{
    const shell_group_t *group = &sh->groups[sh->group];
    return place < group->count ? sh->order[group->first + place] : -1;
}

void games_follow(shell_t *sh, int64_t now)
{
    int x = MARGIN + UI_GAMES_STEP * chosen(sh);
    float offset = sh->games_row.target;
    if (x - offset > RIGHT)
        offset = (float)(x - RIGHT);
    if (x - offset < MARGIN)
        offset = (float)(x - MARGIN);
    if (now < 0)
        ui_spring_rest(&sh->games_row, offset);
    else if (offset != sh->games_row.target)
        ui_spring_to(&sh->games_row, offset, now);
}

bool games_settled(const shell_t *sh, int64_t at)
{
    return ui_spring_settled(&sh->launcher, at) && ui_spring_settled(&sh->games_row, at);
}

void games_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (key.kind == OS_RELEASE)
        return;
    int place = chosen(sh);
    if (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT) {
        int to = clamp(place + (key.code == OS_KEY_LEFT ? -1 : 1), 0, place_count(sh) - 1);
        if (to == place)
            return;
        ui_spring_to(&sh->launcher, (float)to, now);
        games_follow(sh, now);
        hold(sh);
        redraw(sh);
    } else if (key.kind != OS_PRESS) {
        return;
    } else if (key.code == OS_KEY_ESC) {
        leave_games(sh);
    } else if (key.code == OS_KEY_ENTER) {
        if (app_at(sh, place) >= 0)
            choose_entry(sh, app_at(sh, place));
        else
            open_store(sh); /* Leaving it comes back here. */
    } else {
        start_search(sh, key, false);
    }
}

int shell_cover_wanted(const shell_t *sh)
{
    if (sh->over >= 0 || sh->screen != SHELL_LAUNCHER || !sh->group || sh->cover ||
        sh->cover_of < 0 || !sh->lent || sh->lent_size * 2 < SHELL_COVER_BYTES)
        return -1;
    return app_at(sh, chosen(sh)) == sh->cover_of ? sh->cover_of : -1;
}

void shell_cover_ready(shell_t *sh, int i, const uint8_t *cover)
{
    if (i < 0 || i != shell_cover_wanted(sh))
        return;
    memcpy(sh->lent, cover, SHELL_COVER_BYTES);
    sh->cover = (const uint8_t *)sh->lent;
    redraw(sh);
}

void games_load(shell_t *sh)
{
    int app = app_at(sh, chosen(sh));
    if (app == sh->cover_of)
        return;
    sh->cover_of = (int16_t)app;
    sh->cover = NULL;
    sh->played = 0;
    if (app < 0)
        return;
    uint8_t *room = sh->lent_size * 2 >= SHELL_COVER_BYTES ? (uint8_t *)sh->lent : NULL;
    if (sh->config->cover)
        sh->cover = sh->config->cover(app, room);
    if (sh->config->played)
        sh->played = sh->config->played(app);
}

const char *shell_played_text(const char *language, char *out, size_t size, uint32_t seconds)
{
    if (!seconds)
        return NULL;
    char time[24];
    uint32_t minutes = seconds < 60 ? 1 : seconds / 60, hours = minutes / 60;
    if (!hours)
        text_minutes(language, time, sizeof time, (int)minutes);
    else if (minutes % 60)
        text_hours_minutes(language, time, sizeof time, (int)hours, (int)(minutes % 60));
    else
        text_hours(language, time, sizeof time, (int)hours);
    return text_played(language, out, size, time);
}

/* The small cover of a game that is not chosen: only one in flash, as a read from the card is
 * made only for the chosen game. */
static ui_games_place_t place_of(const shell_t *sh, int place, gfx_icon_t *icon)
{
    if (place >= place_count(sh))
        return (ui_games_place_t){0};
    int app = app_at(sh, place);
    if (app < 0)
        return (ui_games_place_t){.label = say(sh, TEXT_STORE), .used = true};
    const uint8_t *cover = app == sh->cover_of ? sh->cover
                           : sh->config->cover ? sh->config->cover(app, NULL)
                                               : NULL;
    icon->data = app_of(sh, app).icon;
    return (ui_games_place_t){
        .cover = cover ? (const uint16_t *)(const void *)(cover + SHELL_COVER_SMALL) : NULL,
        .icon = icon->data ? icon : NULL,
        .used = true};
}

void draw_games(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    char time[9], played[48];
    gfx_icon_t icons[UI_GAMES_PLACES], large;
    int place = chosen(sh), app = app_at(sh, place);
    float offset = ui_spring_at(&sh->games_row, at);
    ui_games_t g = {
        .title = say(sh, sh->group == SHELL_EMULATORS ? TEXT_EMULATORS : TEXT_GAMES),
        .time = sh->clock_known ? clock_text(sh, time, local_minutes(sh, at)) : NULL,
        .offset = (gfx_fx_t)(offset * 256),
        .ring = (ui_frac_t)(ui_spring_at(&sh->launcher, at) * UI_ONE),
    };
    if (app >= 0) {
        shell_app_t a = app_of(sh, app);
        large.data = a.icon;
        g.name = a.name;
        g.play = say(sh, sh->group == SHELL_EMULATORS ? TEXT_OPEN : TEXT_PLAY);
        g.played = shell_played_text(sh->settings.language, played, sizeof played, sh->played);
        g.icon = a.icon ? &large : NULL;
        if (sh->cover) {
            g.palette = (const uint16_t *)(const void *)sh->cover;
            g.picture = sh->cover + SHELL_COVER_PICTURE;
        }
    } else {
        g.name = say(sh, TEXT_STORE);
        g.icon = &gfx_icon_store;
    }
    /* The first place that shows, in part or whole. */
    int px = (int)offset;
    g.first =
        px > MARGIN + UI_GAMES_SMALL_W ? (px - MARGIN - UI_GAMES_SMALL_W) / UI_GAMES_STEP + 1 : 0;
    for (int k = 0; k < UI_GAMES_PLACES; k++)
        g.places[k] = place_of(sh, g.first + k, &icons[k]);
    ui_games(s, &g);
    ui_games_scene(&g, &sh->games_layers, scene);
}
