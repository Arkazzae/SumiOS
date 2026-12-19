/* The launcher: the caller's apps by name, the Games tile, Store and Settings, and the games of the
 * tile, which games.c shows.
 *
 * The caller's strings end when the list changes, so the shell knows a selection by a hash of its
 * English name, which no language changes. After a change the selection is the tile with that hash
 * nearest to its old place, or else whatever is at that place now. */
#include "internal.h"

#include <stdlib.h>

static uint32_t hash(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s)
        h = (h ^ (uint8_t)*s++) * 16777619u;
    return h | 1u << 31; /* Never one of the codes of tiles and rows. */
}

static int wrap(int i, int n)
{
    return (i % n + n) % n;
}

shell_app_t app_of(const shell_t *sh, int app)
{
    shell_app_t a = {0};
    sh->config->app(app, sh->settings.language, &a);
    return a;
}

uint32_t entry_id(const shell_t *sh, int entry)
{
    return entry < SHELL_APPS_MAX ? hash(app_of(sh, entry).english) : (uint32_t)entry;
}

ui_app_t entry_tile(const shell_t *sh, int entry, gfx_icon_t *icon, const char **color_id)
{
    if (color_id && entry >= SHELL_APPS_MAX) {
        static const char *const ids[] = {"@games", "@store", "@settings"};
        *color_id = ids[entry - SHELL_APPS_MAX];
    }
    if (entry == SHELL_TILE_GAMES)
        return (ui_app_t){say(sh, TEXT_GAMES), &gfx_icon_games};
    if (entry == SHELL_TILE_STORE)
        return (ui_app_t){say(sh, TEXT_STORE), &gfx_icon_store};
    if (entry == SHELL_TILE_SETTINGS)
        return (ui_app_t){say(sh, TEXT_SETTINGS), &gfx_icon_settings};
    shell_app_t a = app_of(sh, entry);
    if (color_id)
        *color_id = a.id;
    icon->data = a.icon;
    return (ui_app_t){a.name, a.icon ? icon : NULL};
}

int row_count(const shell_t *sh)
{
    return sh->group ? sh->games + sh->config->radios
                     : sh->apps - (sh->games ? sh->games - 1 : 0) + 1 + sh->config->radios;
}

int row_entry(const shell_t *sh, int place)
{
    if (sh->group)
        return place < sh->games ? sh->order[sh->games_at + place] : SHELL_TILE_STORE;
    if (place == row_count(sh) - 1)
        return SHELL_TILE_SETTINGS;
    if (place == row_count(sh) - 2 && sh->config->radios)
        return SHELL_TILE_STORE;
    if (sh->games && place >= sh->games_at) {
        if (place == sh->games_at)
            return SHELL_TILE_GAMES;
        place += sh->games - 1;
    }
    return sh->order[place];
}

static bool grouped(const shell_t *sh, const shell_app_t *a)
{
    return sh->games && a->group == SHELL_GAMES;
}

/* By name, then by the English one. The games of the tile sort as the tile does, and among
 * themselves by their own names. The caller's number decides between twins. */
static int compare(const shell_t *sh, int i, int j)
{
    shell_app_t a = app_of(sh, i), b = app_of(sh, j);
    bool ga = grouped(sh, &a), gb = grouped(sh, &b);
    const char *tile = say(sh, TEXT_GAMES), *tile_english = text_in(NULL, TEXT_GAMES);
    int d = find_order(ga ? tile : a.name, gb ? tile : b.name);
    if (!d)
        d = find_order(ga ? tile_english : a.english, gb ? tile_english : b.english);
    if (!d)
        d = ga - gb;
    if (!d && ga)
        d = find_order(a.name, b.name);
    if (!d && ga)
        d = find_order(a.english, b.english);
    return d ? d : i - j;
}

/* Binary insertion: few calls of the caller's function, and moves of single bytes. */
static void sort(shell_t *sh)
{
    int games = 0;
    for (int i = 0; i < sh->apps; i++)
        games += app_of(sh, i).group == SHELL_GAMES;
    sh->games = (uint8_t)(games >= 2 ? games : 0);
    for (int n = 0; n < sh->apps; n++) {
        int lo = 0, hi = n;
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            if (compare(sh, sh->order[mid], n) < 0)
                lo = mid + 1;
            else
                hi = mid;
        }
        memmove(sh->order + lo + 1, sh->order + lo, (size_t)(n - lo));
        sh->order[lo] = (uint8_t)n;
    }
    sh->games_at = 0;
    while (sh->games && app_of(sh, sh->order[sh->games_at]).group != SHELL_GAMES)
        sh->games_at++;
}

void hold(shell_t *sh)
{
    sh->selected_id = entry_id(sh, row_entry(sh, (int)sh->launcher.target));
}

static void show(shell_t *sh, int place)
{
    ui_spring_rest(&sh->launcher, (float)place);
    hold(sh);
    if (sh->group)
        games_follow(sh, -1);
    redraw(sh);
}

int recognise(const shell_t *sh, uint32_t held, int old, int n, const uint8_t *found)
{
    int best = -1;
    for (int p = 0; p < n; p++)
        if (entry_id(sh, found ? found[p] : row_entry(sh, p)) == held &&
            (best < 0 || abs(p - old) < abs(best - old)))
            best = p;
    return best >= 0 ? best : clamp(old, 0, n - 1);
}

void launcher_start(shell_t *sh)
{
    sh->apps = (uint8_t)sh->config->count;
    sort(sh);
    show(sh, 0);
}

void list_apps(shell_t *sh)
{
    int old = (int)sh->launcher.target, tile = sh->games_at;
    sort(sh);
    uint32_t held = sh->selected_id;
    if (sh->group && !sh->games) {
        sh->group = false;
        old = tile;
    }
    /* A game that has gone into the tile is still there, as the tile. */
    for (int i = 0; !sh->group && i < sh->games; i++)
        if (entry_id(sh, sh->order[sh->games_at + i]) == held)
            held = SHELL_TILE_GAMES;
    /* The spring keeps its distance from the target, so a moving row moves on from the new
     * place. */
    sh->launcher.target = (float)recognise(sh, held, old, row_count(sh), NULL);
    hold(sh);
    if (sh->group)
        games_follow(sh, -1);
    sh->cover_of = GAMES_NONE;
    if (sh->screen == SHELL_SEARCH && !sh->cities)
        search_again(sh);
    redraw(sh);
}

void shell_apps(shell_t *sh, int count)
{
    sh->apps = (uint8_t)count;
    list_apps(sh);
}

/* The place of one of the caller's apps in the row it is in. */
static int place_of(const shell_t *sh, int app)
{
    int k = 0;
    while (sh->order[k] != app)
        k++;
    if (!sh->games || k < sh->games_at)
        return k;
    if (k < sh->games_at + sh->games)
        return k - sh->games_at;
    return k - sh->games + 1;
}

/* The launcher shows the chosen app when it comes back. */
void choose_entry(shell_t *sh, int entry)
{
    if (entry == SHELL_TILE_SETTINGS) {
        sh->group = false;
        show(sh, row_count(sh) - 1);
        go(sh, SHELL_SETTINGS);
        sh->depth = 0;
        open_page(sh, PAGE_MAIN, 0);
    } else if (entry == SHELL_TILE_STORE) {
        sh->group = false;
        show(sh, row_count(sh) - 2);
        open_store(sh);
    } else if (entry == SHELL_TILE_GAMES) {
        sh->group = true;
        sh->cover_of = GAMES_NONE;
        show(sh, 0);
        go(sh, SHELL_LAUNCHER);
    } else {
        shell_app_t a = app_of(sh, entry);
        sh->group = grouped(sh, &a);
        sh->cover_of = GAMES_NONE;
        show(sh, place_of(sh, entry));
        sh->open = entry;
    }
}

/* A row that wraps keeps its target within it: the spring moves by whole turns with it, which
 * looks the same. A shorter row stops at its ends. */
static void move(shell_t *sh, int step, int64_t now)
{
    int n = row_count(sh), target = (int)sh->launcher.target + step;
    if (n < UI_LAUNCHER_WRAPS && (target < 0 || target >= n))
        return;
    int turn = target - wrap(target, n);
    sh->launcher.target -= (float)turn;
    ui_spring_to(&sh->launcher, (float)(target - turn), now);
    hold(sh);
    redraw(sh);
}

static void draw_row(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at,
                     const char *left)
{
    ui_frac_t position = (ui_frac_t)(ui_spring_at(&sh->launcher, at) * UI_ONE);
    ui_launcher_t l = {.status = status(sh, left), .frac = position & (UI_ONE - 1)};
    l.light = sh->settings.icon_style == SHELL_ICONS_LIGHT;
    gfx_icon_t icons[UI_LAUNCHER_TILES];
    int n = row_count(sh), first = (position - l.frac) / UI_ONE - 3;
    for (int k = 0; k < UI_LAUNCHER_TILES; k++) {
        int place = n < UI_LAUNCHER_WRAPS ? first + k : wrap(first + k, n);
        if (place >= 0 && place < n) {
            const char **id =
                sh->settings.icon_style != SHELL_ICONS_CLASSIC ? &l.color_ids[k] : NULL;
            l.tiles[k] = entry_tile(sh, row_entry(sh, place), &icons[k], id);
        }
    }
    ui_launcher_scene(s, &l, scene);
}

static void row_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT)
        move(sh, key.code == OS_KEY_LEFT ? -1 : 1, now);
    else if (key.kind != OS_PRESS)
        return;
    else if (key.code == OS_KEY_ENTER)
        choose_entry(sh, row_entry(sh, (int)sh->launcher.target));
    else
        start_search(sh, key, false);
}

void leave_games(shell_t *sh)
{
    sh->group = false;
    show(sh, sh->games_at);
}

void launcher_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (sh->group)
        games_key(sh, key, now);
    else if (key.code == OS_KEY_ESC && key.kind == OS_PRESS)
        go(sh, SHELL_HOME);
    else
        row_key(sh, key, now);
}

void draw_launcher(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    char time[9];
    draw_row(sh, s, scene, at,
             sh->clock_known ? clock_text(sh, time, local_minutes(sh, at)) : NULL);
}
