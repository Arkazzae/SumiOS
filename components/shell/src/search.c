/* Search for apps and the rows of the main page of settings, or for cities when a time zone is
 * chosen. The row for apps from outside is found as well, since a question of the system names it
 * and it lies a page deeper. */
#include "internal.h"

#include "ui/search.h"

enum { FOUND_OUTSIDE = SHELL_ROWS + ROWS_MAIN };
_Static_assert((int)FOUND_OUTSIDE < (int)SHELL_FOUND_MAX && SHELL_FOUND_MAX <= 256 &&
                   (int)CITY_COUNT <= SHELL_FOUND_MAX,
               "a search can find every app, tile and row, or every city, and each fits a byte");

static int row_of(int found)
{
    return found == FOUND_OUTSIDE ? ROW_OUTSIDE : found - SHELL_ROWS;
}

static int main_rows(const shell_t *sh)
{
    return items(sh, PAGE_MAIN);
}

static int tile_count(const shell_t *sh)
{
    int n = sh->apps + sh->config->store;
    for (int g = 1; g < SHELL_GROUPS; g++)
        n += sh->groups[g].count != 0;
    return n;
}

int item_count(const shell_t *sh)
{
    return sh->cities ? CITY_COUNT : tile_count(sh) + 1 + main_rows(sh) + sh->config->link->outside;
}

/* The item found at place `i` of everything there is to find: the apps in the order of the
 * launcher with the games after their tile, Store, Settings and the rows of settings. */
static int item_at(const shell_t *sh, int i)
{
    int tiles = tile_count(sh);
    if (sh->cities)
        return i;
    if (i < tiles) {
        if (sh->config->store && i == tiles - 1)
            return SHELL_TILE_STORE;
        int app = i;
        for (int g = 1; g < SHELL_GROUPS; g++) {
            const shell_group_t *group = &sh->groups[g];
            if (!group->count || i < group->search)
                continue;
            if (i == group->search)
                return SHELL_TILE_GAMES + g - 1;
            app--;
        }
        return sh->order[app];
    }
    if (i == tiles)
        return SHELL_TILE_SETTINGS;
    if (i == tiles + 1 + main_rows(sh))
        return FOUND_OUTSIDE;
    item_t it;
    item(sh, PAGE_MAIN, i - tiles - 1, &it, 0);
    return SHELL_ROWS + it.what;
}

/* The name in the language of the device, and the one in English, also found. */
static void names(const shell_t *sh, int found, const char *out[2])
{
    const char *l = sh->settings.language;
    if (sh->cities) {
        out[0] = city_name(l, found);
        out[1] = city_name(NULL, found);
    } else if (found < SHELL_APPS_MAX) {
        shell_app_t a = app_of(sh, found);
        out[0] = a.name;
        out[1] = a.english;
    } else {
        text_t id = found >= SHELL_ROWS         ? row_text(row_of(found))
                    : found == SHELL_TILE_GAMES ? TEXT_GAMES
                    : found == SHELL_TILE_EMULATORS ? TEXT_EMULATORS
                    : found == SHELL_TILE_STORE ? TEXT_STORE
                                                : TEXT_SETTINGS;
        out[0] = text_in(l, id);
        out[1] = text_in(NULL, id);
    }
}

static int match(const shell_t *sh, int found)
{
    const char *n[2];
    names(sh, found, n);
    int a = find_match(n[0], sh->typed), b = find_match(n[1], sh->typed);
    return a < 0 || (b >= 0 && b < a) ? b : a;
}

static int distance(const shell_t *sh, int found)
{
    const char *n[2];
    names(sh, found, n);
    int a = find_distance(n[0], sh->typed), b = find_distance(n[1], sh->typed);
    return a < b ? a : b;
}

static void select_found(shell_t *sh, int i)
{
    sh->found_selected = (uint8_t)i;
    sh->found_id = sh->found_count && !sh->cities ? entry_id(sh, sh->found[i]) : 0;
}

static void search(shell_t *sh)
{
    int total = item_count(sh), best = -1, best_distance = 255, chars = 0;
    for (const char *p = sh->typed; *p; p++)
        chars += (*p & 0xc0) != 0x80;
    sh->found_count = 0;
    sh->suggestion = false;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < total; i++)
            if (match(sh, item_at(sh, i)) == pass)
                sh->found[sh->found_count++] = (uint8_t)item_at(sh, i);
    if (sh->found_count)
        return;
    for (int i = 0; i < total; i++) {
        int d = distance(sh, item_at(sh, i));
        if (d < best_distance) {
            best = item_at(sh, i);
            best_distance = d;
        }
    }
    if (best >= 0 && best_distance * 3 <= chars) {
        sh->found[sh->found_count++] = (uint8_t)best;
        sh->suggestion = true;
    }
}

void search_again(shell_t *sh)
{
    uint32_t held = sh->found_id;
    int old = sh->found_selected;
    search(sh);
    select_found(sh, sh->found_count ? recognise(sh, held, old, sh->found_count, sh->found) : 0);
}

static bool type(shell_t *sh, os_key_t key)
{
    int max = SHELL_TYPED_MAX + (key.code >= 0x400 && key.code < 0x500);
    for (const char *p = sh->typed; *p; p++)
        max += (*p & 0xfc) == 0xd0; /* The first byte of U+0400 to U+04FF. */
    if (!type_into(sh->typed, &sh->typed_len, max, key))
        return false;
    search(sh);
    select_found(sh, 0);
    return true;
}

/* Any character but a space starts a search with itself. */
void start_search(shell_t *sh, os_key_t key, bool cities)
{
    if (key.code == ' ' || key.kind != OS_PRESS)
        return;
    sh->typed_len = 0;
    sh->typed[0] = 0;
    sh->cities = cities;
    if (!type(sh, key))
        return;
    sh->back = sh->screen;
    go(sh, SHELL_SEARCH);
}

static void choose(shell_t *sh, int found, int64_t now)
{
    go(sh, sh->back);
    if (sh->cities) {
        choose_city(sh, found, now);
    } else if (found >= SHELL_ROWS) {
        choose_entry(sh, SHELL_TILE_SETTINGS);
        open_row(sh, row_of(found));
    } else {
        choose_entry(sh, found);
    }
}

void search_key(shell_t *sh, os_key_t key, int64_t now)
{
    bool press = key.kind == OS_PRESS;
    switch (key.code) {
    case OS_KEY_UP:
    case OS_KEY_DOWN:
        if (sh->found_count) {
            int step = key.code == OS_KEY_UP ? -1 : 1;
            int i = clamp(sh->found_selected + step, 0, sh->found_count - 1);
            if (i != sh->found_selected) {
                select_found(sh, i);
                redraw(sh);
            }
        }
        return;
    case OS_KEY_BACKSPACE:
    case OS_KEY_DELETE:
        do
            sh->typed_len--;
        while (sh->typed_len && (sh->typed[sh->typed_len] & 0xc0) == 0x80);
        sh->typed[sh->typed_len] = 0;
        if (!sh->typed_len) {
            go(sh, sh->back);
            return;
        }
        search(sh);
        select_found(sh, 0);
        redraw(sh);
        return;
    case OS_KEY_ESC:
        if (press)
            go(sh, sh->back);
        return;
    case OS_KEY_ENTER:
        if (press && sh->found_count)
            choose(sh, sh->found[sh->found_selected], now);
        return;
    }
    if (type(sh, key))
        redraw(sh);
}

void draw_search(const shell_t *sh, gfx_surface_t *s, int64_t at)
{
    const char *kinds[2] = {say(sh, TEXT_APP), say(sh, TEXT_SETTING)};
    const char *message = NULL, *completion = NULL;
    char times[3][9];
    int shown = 3;
    if (!sh->found_count || sh->suggestion) {
        message = say(sh, sh->suggestion ? TEXT_DID_YOU_MEAN : TEXT_NO_RESULTS);
        shown = 2;
    }
    int first = clamp(sh->found_selected - shown + 1, 0, sh->found_count);
    ui_result_t results[3];
    gfx_icon_t icons[3];
    const char *n[2];
    int count = 0;
    for (int i = first; i < sh->found_count && count < shown; i++, count++) {
        int found = sh->found[i];
        names(sh, found, n);
        if (sh->cities) {
            results[count] =
                (ui_result_t){&gfx_icon_clock, n[0], city_time(sh, times[count], found, at)};
        } else if (found >= SHELL_ROWS) {
            int row = row_of(found);
            /* These names need the room of the kind. */
            bool alone = row == ROW_INTERNET || row == ROW_LOCK || row == ROW_NOTICES || row == ROW_OUTSIDE ||
                         row == ROW_GUEST;
            results[count] = (ui_result_t){row_icon(row), n[0], alone ? NULL : kinds[1]};
        } else {
            ui_app_t tile = entry_tile(sh, found, &icons[count], NULL);
            bool group = found == SHELL_TILE_GAMES || found == SHELL_TILE_EMULATORS;
            results[count] = (ui_result_t){tile.icon, tile.name, group ? say(sh, TEXT_GROUP) : kinds[0]};
        }
    }
    if (sh->found_count && !sh->suggestion) {
        names(sh, sh->found[sh->found_selected], n);
        if (!find_distance(n[0], sh->typed))
            completion = n[0] + find_skip(n[0], sh->typed);
    }
    ui_search(s, &(ui_search_t){sh->typed, completion, message, results, count,
                                sh->found_selected - first});
}
