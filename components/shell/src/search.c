/* Search for apps and the rows of the main page of settings, or for cities when a time zone is
 * chosen. */
#include "internal.h"

#include "ui/search.h"

_Static_assert((int)SHELL_APPS_MAX + ROWS_MAIN <= (int)SHELL_FOUND_MAX &&
                   (int)CITY_COUNT <= (int)SHELL_FOUND_MAX,
               "a search can find every app and row, or every city");

static int main_rows(const shell_t *sh)
{
    return items(sh, PAGE_MAIN);
}

int item_count(const shell_t *sh)
{
    return sh->cities ? CITY_COUNT : sh->config->count + main_rows(sh);
}

/* The item found at place `i` of everything there is to find. */
static int item_at(const shell_t *sh, int i)
{
    if (sh->cities || i < sh->config->count)
        return i;
    item_t it;
    item(sh, PAGE_MAIN, i - sh->config->count, &it, 0);
    return SHELL_APPS_MAX + it.what;
}

static const char *name_in(const shell_t *sh, int found, const char *language)
{
    if (sh->cities)
        return city_name(language, found);
    if (found >= SHELL_APPS_MAX)
        return text_in(language, row_text(found - SHELL_APPS_MAX));
    if (found == sh->config->settings)
        return text_in(language, TEXT_SETTINGS);
    return sh->config->apps[found].name;
}

/* A setting or a city is found by its English name as well. */
static int match(const shell_t *sh, int found)
{
    int a = find_match(name_in(sh, found, sh->settings.language), sh->typed);
    int b = find_match(name_in(sh, found, NULL), sh->typed);
    return a < 0 || (b >= 0 && b < a) ? b : a;
}

static int distance(const shell_t *sh, int found)
{
    int a = find_distance(name_in(sh, found, sh->settings.language), sh->typed);
    int b = find_distance(name_in(sh, found, NULL), sh->typed);
    return a < b ? a : b;
}

static void search(shell_t *sh)
{
    int total = item_count(sh), best = -1, best_distance = 255, chars = 0;
    for (const char *p = sh->typed; *p; p++)
        chars += (*p & 0xc0) != 0x80;
    sh->found_count = 0;
    sh->found_selected = 0;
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

static bool type(shell_t *sh, os_key_t key)
{
    if (!type_into(sh->typed, &sh->typed_len, SHELL_TYPED_MAX, key))
        return false;
    search(sh);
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
    } else if (found >= SHELL_APPS_MAX) {
        ui_spring_rest(&sh->launcher, (float)sh->config->settings);
        go(sh, SHELL_SETTINGS);
        open_row(sh, found - SHELL_APPS_MAX);
    } else {
        choose_app(sh, found);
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
                sh->found_selected = (uint8_t)i;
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
    int count = 0;
    for (int i = first; i < sh->found_count && count < shown; i++, count++) {
        int found = sh->found[i];
        const char *name = name_in(sh, found, sh->settings.language);
        if (sh->cities)
            results[count] =
                (ui_result_t){&gfx_icon_clock, name, city_time(sh, times[count], found, at)};
        else if (found >= SHELL_APPS_MAX)
            results[count] = (ui_result_t){row_icon(found - SHELL_APPS_MAX), name, kinds[1]};
        else
            results[count] = (ui_result_t){sh->config->apps[found].icon, name, kinds[0]};
    }
    if (sh->found_count && !sh->suggestion) {
        const char *name = name_in(sh, sh->found[sh->found_selected], sh->settings.language);
        if (!find_distance(name, sh->typed))
            completion = name + find_skip(name, sh->typed);
    }
    ui_search(s, &(ui_search_t){sh->typed, completion, message, results, count,
                                sh->found_selected - first});
}
