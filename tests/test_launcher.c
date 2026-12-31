/* The launcher with 0 to 200 apps, the Games and Store tiles, and lists that change under the
 * launcher, the group and search, against a slow model of what they should show. */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "gfx/assets.h"
#include "shell/shell.h"
#include "screen.h"
#include "ui/launcher.h"

#define MS     1000LL
#define MINUTE (60 * 1000 * MS)

typedef struct {
    const char *english, *polish;
    uint8_t group;
} app_t;

static app_t list[SHELL_APPS_MAX];
static int listed;
static const char *lang = "en";

static void app(int i, const char *language, shell_app_t *out)
{
    CHECK(i >= 0 && i < listed);
    const app_t *a = &list[i];
    *out = (shell_app_t){strcmp(language, "pl") ? a->english : a->polish, a->english,
                         gfx_icon_clock.data, a->group, NULL};
}

static link_t link;
static shell_config_t config = {app, 0, true, true, true, true, "0.1.0", &link, NULL, NULL, NULL, NULL, NULL, NULL};
static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
static uint32_t seed = 1;

static uint32_t rnd(uint32_t n)
{
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 8) % n;
}

static void key(shell_t *sh, uint16_t code, os_key_kind_t kind)
{
    shell_key(sh, (os_key_t){code, 0, kind}, 0);
}

static void press(shell_t *sh, uint16_t code)
{
    key(sh, code, OS_PRESS);
    key(sh, code, OS_RELEASE);
}

static void type(shell_t *sh, const char *text)
{
    while (*text)
        press(sh, (uint16_t)*text++);
}

static void draw(shell_t *sh, int64_t at)
{
    gfx_surface_t s;
    gfx_scene_t scene;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(sh, &s, &scene, at);
}

static void start(shell_t *sh, int count)
{
    shell_settings_t settings = {"en", 7, 5, 1, 0, true, true, true, true, true, 0, false,
                                 SHELL_ICONS_CLASSIC};
    memcpy(settings.language, lang, 3);
    link = (link_t){.flash_free = 2112, .card_free = LINK_NO_CARD};
    link.wifi.connected = link.bluetooth.connected = -1;
    listed = config.count = count;
    shell_start(sh, &config, &settings);
}

static int place(const shell_t *sh)
{
    return (int)sh->launcher.target;
}

/* The model. Folding covers the letters of the names here. */
static void folded(const char *s, char *out)
{
    static const char *const marks[] = {"ą", "ę", "ó", "ł", "Ł", "ż", "Ż", "ź", "ć", "ś", "ń"};
    static const char plain[] = "aeollzzzcsn";
    while (*s) {
        size_t k = 0;
        while (k < 11 && strncmp(s, marks[k], strlen(marks[k])))
            k++;
        if (k < 11) {
            *out++ = plain[k];
            s += strlen(marks[k]);
        } else {
            *out++ = (char)tolower((unsigned char)*s++);
        }
    }
    *out = 0;
}

static int compare_names(const char *a, const char *b)
{
    char x[64], y[64];
    folded(a, x);
    folded(b, y);
    return strcmp(x, y);
}

static const char *name_of(int i)
{
    return strcmp(lang, "pl") ? list[i].english : list[i].polish;
}

static bool tile_there(void)
{
    int games = 0;
    for (int i = 0; i < listed; i++)
        games += list[i].group == SHELL_GAMES;
    return games >= 2;
}

/* By name, ties by English. The games of the tile sort as the tile, then by their own names. */
static int compare(const void *pa, const void *pb)
{
    int i = *(const int *)pa, j = *(const int *)pb;
    bool tile = tile_there(), gi = tile && list[i].group, gj = tile && list[j].group;
    const char *t = strcmp(lang, "pl") ? "Games" : "Gry";
    int d = compare_names(gi ? t : name_of(i), gj ? t : name_of(j));
    if (!d)
        d = compare_names(gi ? "Games" : list[i].english, gj ? "Games" : list[j].english);
    if (!d)
        d = gi - gj;
    if (!d && gi)
        d = compare_names(name_of(i), name_of(j));
    if (!d && gi)
        d = compare_names(list[i].english, list[j].english);
    return d ? d : i - j;
}

typedef struct {
    int sorted[SHELL_APPS_MAX];
    int row[SHELL_APPS_MAX + 2], n;   /* The main row. */
    int games[SHELL_APPS_MAX + 1], g; /* The games of the tile, none without it, then Store if there is one. */
    int tile;                         /* The place of the tile in the row. */
} rows_t;

static void model_rows(rows_t *m)
{
    bool tile = tile_there();
    for (int i = 0; i < listed; i++)
        m->sorted[i] = i;
    qsort(m->sorted, (size_t)listed, sizeof *m->sorted, compare);
    m->n = m->g = 0;
    for (int k = 0; k < listed; k++) {
        int i = m->sorted[k];
        if (tile && list[i].group) {
            if (!m->g) {
                m->tile = m->n;
                m->row[m->n++] = SHELL_TILE_GAMES;
            }
            m->games[m->g++] = i;
        } else {
            m->row[m->n++] = i;
        }
    }
    if (config.store)
        m->row[m->n++] = SHELL_TILE_STORE;
    m->row[m->n++] = SHELL_TILE_SETTINGS;
    m->games[m->g] = SHELL_TILE_STORE;
}

static const char *id_of(int entry)
{
    return entry == SHELL_TILE_GAMES      ? "#games"
           : entry == SHELL_TILE_STORE    ? "#store"
           : entry == SHELL_TILE_SETTINGS ? "#settings"
                                          : list[entry].english;
}

/* The place of `held` nearest to `old`, or else `old` within the list. */
static int nearest(const char *held, int old, const int *entries, int n)
{
    int best = -1;
    for (int p = 0; p < n; p++)
        if (!strcmp(id_of(entries[p]), held) && (best < 0 || abs(p - old) < abs(best - old)))
            best = p;
    return best >= 0 ? best : old < 0 ? 0 : old >= n ? n - 1 : old;
}

static void check_order(const shell_t *sh, const rows_t *m)
{
    for (int k = 0; k < listed; k++)
        CHECK_EQ(sh->order[k], m->sorted[k]);
    CHECK_EQ(sh->groups[SHELL_GAMES].count, m->g);
    if (m->g)
        CHECK_EQ(sh->groups[SHELL_GAMES].first, m->tile);
}

/* Numbered apps, given in a shuffled order. */
static char numbers[SHELL_APPS_MAX][16];

static void numbered(int n)
{
    for (int i = 0; i < n; i++) {
        snprintf(numbers[i], sizeof numbers[i], "A%03d", (i * 7 + 3) % n);
        list[i] = (app_t){numbers[i], numbers[i], 0};
    }
}

/* Through the whole row both ways, with presses and with repeats of a held key. Enter opens the
 * app in the middle, or Store or Settings at the end. */
static void rows(void)
{
    static const int counts[] = {0, 1, 2, 3, 4, 5, 8, 64, 200};
    for (size_t c = 0; c < sizeof counts / sizeof *counts; c++) {
        int n = counts[c], tiles = n + 2;
        shell_t sh;
        numbered(n);
        start(&sh, n);
        rows_t m;
        model_rows(&m);
        check_order(&sh, &m);
        press(&sh, OS_KEY_ENTER);
        for (int held = 0; held < 2; held++) {
            for (int dir = 1; dir >= -1; dir -= 2) {
                int expect = place(&sh);
                for (int step = 0; step < 2 * tiles + 1; step++) {
                    key(&sh, dir > 0 ? OS_KEY_RIGHT : OS_KEY_LEFT,
                        held && step ? OS_REPEAT : OS_PRESS);
                    expect += dir;
                    if (tiles >= 5)
                        expect = (expect + tiles) % tiles;
                    else
                        expect = expect < 0 ? 0 : expect >= tiles ? tiles - 1 : expect;
                    CHECK_EQ(place(&sh), expect);
                    draw(&sh, step * 30 * MS);
                    press(&sh, OS_KEY_ENTER);
                    if (expect < n) {
                        CHECK_EQ(shell_open(&sh), m.row[expect]);
                        CHECK_EQ((sh.order[expect] * 7 + 3) % n, expect);
                    } else {
                        CHECK_EQ(sh.screen, expect == n ? SHELL_STORE : SHELL_SETTINGS);
                        press(&sh, OS_KEY_ESC);
                    }
                    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
                    if (test_failures)
                        return;
                }
            }
        }
    }
}

static const app_t pool[] = {
    {"Clock", "Zegar", 0},
    {"Calendar", "Kalendarz", 0},
    {"Music", "Muzyka", 0},
    {"Reader", "Czytnik", 0},
    {"Paint", "Rysowanie", 0},
    {"Notes", "Notatki", 0},
    {"Snake", "Snake", SHELL_GAMES},
    {"Fishing", "Wędkowanie", SHELL_GAMES},
    {"Chess", "Szachy", SHELL_GAMES},
    {"Mines", "Saper", SHELL_GAMES},
    {"Zebra", "Żaba", 0},
    {"clock", "zegar", 0},
    {"Lodz", "Łódź", 0},
    {"Łódź", "Lodz", 0},
    {"Clock", "Zegar", 0},
};

static int find(const char *english)
{
    for (int i = 0; i < listed; i++)
        if (!strcmp(list[i].english, english))
            return i;
    return -1;
}

/* Others first, then the games: 0, 1, 2 and 3 of them. */
static void games(void)
{
    static const char *const names[] = {"Snake", "Fishing", "Chess"};
    for (int g = 0; g <= 3; g++) {
        listed = 0;
        for (int i = 0; i < 5; i++)
            list[listed++] = pool[i];
        for (int i = 0; i < g; i++)
            list[listed++] = (app_t){names[i], names[i], SHELL_GAMES};
        shell_t sh;
        start(&sh, listed);
        rows_t m;
        model_rows(&m);
        check_order(&sh, &m);
        CHECK_EQ(sh.groups[SHELL_GAMES].count, g >= 2 ? g : 0);
        press(&sh, OS_KEY_ENTER);
        if (g < 2) {
            /* No tile: a single game is an app of the row. */
            for (int p = 0; p < m.n; p++)
                CHECK(m.row[p] != SHELL_TILE_GAMES);
            CHECK_EQ(m.n, listed + 2);
            if (g) {
                type(&sh, "snake");
                press(&sh, OS_KEY_ENTER);
                CHECK_EQ(shell_open(&sh), find("Snake"));
                CHECK(!sh.group);
            }
            continue;
        }
        /* Calendar, Clock, Games, Music, Paint, Reader, Store, Settings. */
        CHECK_EQ(m.n, 8);
        CHECK_EQ(m.tile, 2);
        press(&sh, OS_KEY_RIGHT);
        press(&sh, OS_KEY_RIGHT);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(shell_open(&sh), -1);
        CHECK(sh.group);
        CHECK_EQ(place(&sh), 0);
        /* The group's row ends at both sides, with Store last. */
        press(&sh, OS_KEY_LEFT);
        CHECK_EQ(place(&sh), 0);
        for (int i = 0; i < g + 2; i++) {
            if (i < g) {
                press(&sh, OS_KEY_ENTER);
                CHECK_EQ(shell_open(&sh), m.games[place(&sh)]);
            }
            key(&sh, OS_KEY_RIGHT, i ? OS_REPEAT : OS_PRESS);
        }
        CHECK_EQ(place(&sh), g);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(sh.screen, SHELL_STORE);
        press(&sh, OS_KEY_ESC);
        CHECK_EQ(sh.screen, SHELL_LAUNCHER);
        CHECK(sh.group);
        CHECK_EQ(place(&sh), g);
        /* The clock at the top, so the next frame is at the next minute. */
        shell_time(&sh, 0, 0);
        draw(&sh, 5000 * MS);
        CHECK_EQ(shell_due(&sh), MINUTE);
        press(&sh, OS_KEY_ESC);
        CHECK(!sh.group);
        CHECK_EQ(place(&sh), 2);
        CHECK_EQ(sh.screen, SHELL_LAUNCHER);
        draw(&sh, 5000 * MS);
        CHECK_EQ(shell_due(&sh), MINUTE);
        press(&sh, OS_KEY_ESC);
        CHECK_EQ(sh.screen, SHELL_HOME);

        /* Search finds a game by its name. After it, the launcher shows it in the group. */
        type(&sh, "snake");
        CHECK_EQ(sh.found_count, 1);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(shell_open(&sh), find("Snake"));
        CHECK_EQ(sh.screen, SHELL_HOME);
        press(&sh, OS_KEY_ENTER);
        CHECK(sh.group);
        CHECK_EQ(m.games[place(&sh)], find("Snake"));
        press(&sh, OS_KEY_ESC);
        CHECK(!sh.group);
        CHECK_EQ(place(&sh), 2);

        /* The tile by its name, and the games after it. */
        type(&sh, "gam");
        CHECK_EQ(sh.found[0], SHELL_TILE_GAMES);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(shell_open(&sh), -1);
        CHECK_EQ(sh.screen, SHELL_LAUNCHER);
        CHECK(sh.group);
        CHECK_EQ(place(&sh), 0);
        type(&sh, "s");
        CHECK_EQ(sh.found[0], find("Snake"));
        CHECK_EQ(sh.found[1], SHELL_TILE_STORE);
        CHECK_EQ(sh.found[2], SHELL_TILE_SETTINGS);
        press(&sh, OS_KEY_ESC);
        CHECK(sh.group);

        /* G0 goes home from the group. */
        shell_go_home(&sh);
        CHECK_EQ(sh.screen, SHELL_HOME);

        /* The selected game is left alone in the group: back to the row, on it. */
        press(&sh, OS_KEY_ENTER);
        while (m.games[place(&sh)] != find("Snake"))
            press(&sh, OS_KEY_RIGHT);
        int snake = find("Snake");
        for (int i = 0; i < listed; i++)
            if (i != snake && list[i].group)
                list[i].group = 0;
        shell_apps(&sh, listed);
        model_rows(&m);
        check_order(&sh, &m);
        CHECK(!sh.group);
        CHECK_EQ(sh.screen, SHELL_LAUNCHER);
        CHECK_EQ(m.row[place(&sh)], snake);
        /* A second game comes: the selected one goes into the tile, which is then selected. */
        list[find("Fishing")].group = SHELL_GAMES;
        shell_apps(&sh, listed);
        model_rows(&m);
        check_order(&sh, &m);
        CHECK_EQ(m.row[place(&sh)], SHELL_TILE_GAMES);
        /* The last games go while the group is open: back to the place of the tile. */
        press(&sh, OS_KEY_ENTER);
        listed = 5;
        shell_apps(&sh, listed);
        CHECK(!sh.group);
        CHECK_EQ(sh.groups[SHELL_GAMES].count, 0);
        CHECK_EQ(place(&sh), m.tile);
        draw(&sh, 0);
    }
}

/* A new language sorts again. The language is chosen in Settings, which stays selected. */
static void language(void)
{
    shell_t sh;
    lang = "en";
    listed = 0;
    for (int i = 0; i < 6; i++)
        list[listed++] = pool[i];
    start(&sh, listed);
    type(&sh, "language");
    press(&sh, OS_KEY_ENTER);
    press(&sh, OS_KEY_ENTER);
    for (int i = 0; i < 4; i++)
        press(&sh, OS_KEY_DOWN);
    press(&sh, OS_KEY_ENTER);
    CHECK(!strcmp(sh.settings.language, "pl"));
    lang = "pl";
    rows_t m;
    model_rows(&m);
    check_order(&sh, &m);
    /* Czytnik, Kalendarz, Muzyka, Notatki, Rysowanie, Zegar, Sklep, Ustawienia. */
    CHECK_EQ(m.row[0], find("Reader"));
    CHECK_EQ(m.row[5], find("Clock"));
    CHECK_EQ(place(&sh), 7);
    lang = "en";
}

/* An app that comes in front of the selected one while the row moves: no jump. */
static void moving(void)
{
    shell_t sh;
    numbered(8);
    start(&sh, 8);
    press(&sh, OS_KEY_ENTER);
    shell_key(&sh, (os_key_t){OS_KEY_RIGHT, 0, OS_PRESS}, 0);
    float before = ui_spring_at(&sh.launcher, 50 * MS);
    memmove(list + 1, list, 8 * sizeof *list);
    list[0] = (app_t){"A", "A", 0};
    listed = 9;
    shell_apps(&sh, listed);
    CHECK_EQ(sh.launcher.target, 2);
    CHECK(ui_spring_at(&sh.launcher, 50 * MS) - before > 0.999f);
    CHECK(ui_spring_at(&sh.launcher, 50 * MS) - before < 1.001f);
}

/* What the model expects of the shell: the screen, the selection and search. */
typedef struct {
    rows_t m;
    uint8_t screen, back;
    bool group;
    int place;
    const char *held;
    char typed[8];
    int found[SHELL_FOUND_MAX], found_count, selected;
    const char *found_held;
} model_t;

static const int *view(const model_t *s, int *n)
{
    *n = s->group ? s->m.g + config.store : s->m.n;
    return s->group ? s->m.games : s->m.row;
}

static void hold(model_t *s)
{
    int n;
    s->held = id_of(view(s, &n)[s->place]);
}

/* 0 at the start of a word, 1 inside one, -1 not there. */
static int match_one(const char *name, const char *typed)
{
    char f[64], t[16];
    folded(name, f);
    folded(typed, t);
    int found = -1;
    for (const char *p = strstr(f, t); p; p = strstr(p + 1, t)) {
        if (p == f || !isalnum((unsigned char)p[-1]))
            return 0;
        found = 1;
    }
    return found;
}

static int match(int entry, const char *typed)
{
    bool pl = !strcmp(lang, "pl");
    const char *local = entry == SHELL_TILE_GAMES      ? (pl ? "Gry" : "Games")
                        : entry == SHELL_TILE_STORE    ? (pl ? "Sklep" : "Store")
                        : entry == SHELL_TILE_SETTINGS ? (pl ? "Ustawienia" : "Settings")
                                                       : name_of(entry);
    const char *english = entry == SHELL_TILE_GAMES      ? "Games"
                          : entry == SHELL_TILE_STORE    ? "Store"
                          : entry == SHELL_TILE_SETTINGS ? "Settings"
                                                         : list[entry].english;
    int a = match_one(local, typed), b = match_one(english, typed);
    return a < 0 || (b >= 0 && b < a) ? b : a;
}

static void model_search(model_t *s)
{
    int items[SHELL_APPS_MAX + 3], n = 0;
    for (int p = 0; p < s->m.n; p++) {
        items[n++] = s->m.row[p];
        if (s->m.row[p] == SHELL_TILE_GAMES)
            for (int k = 0; k < s->m.g; k++)
                items[n++] = s->m.games[k];
    }
    s->found_count = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n; i++)
            if (match(items[i], s->typed) == pass)
                s->found[s->found_count++] = items[i];
}

static void model_change(model_t *s)
{
    int old = s->place, tile = s->m.tile, n;
    model_rows(&s->m);
    if (s->group && !s->m.g) {
        s->group = false;
        old = tile;
    }
    const char *held = s->held;
    for (int k = 0; !s->group && k < s->m.g; k++)
        if (!strcmp(id_of(s->m.games[k]), held))
            held = "#games";
    const int *v = view(s, &n);
    s->place = nearest(held, old, v, n);
    hold(s);
    if (s->screen == SHELL_SEARCH) {
        model_search(s);
        s->selected =
            s->found_count ? nearest(s->found_held, s->selected, s->found, s->found_count) : 0;
        s->found_held = s->found_count ? id_of(s->found[s->selected]) : "";
    }
}

/* The model's place of a caller's app in the row it is in. */
static void model_show(model_t *s, int entry)
{
    int n;
    s->group = false;
    for (int k = 0; k < s->m.g; k++)
        s->group |= s->m.games[k] == entry;
    const int *v = view(s, &n);
    s->place = 0;
    while (v[s->place] != entry)
        s->place++;
    hold(s);
}

static void add_or_remove(void)
{
    uint32_t r = rnd(6);
    if ((r < 3 && listed < 16) || !listed) {
        int at = (int)rnd((uint32_t)listed + 1);
        memmove(list + at + 1, list + at, (size_t)(listed - at) * sizeof *list);
        list[at] = pool[rnd(sizeof pool / sizeof *pool)];
        if (!rnd(4))
            list[at].group ^= SHELL_GAMES;
        listed++;
    } else if (r < 5) {
        int at = (int)rnd((uint32_t)listed);
        memmove(list + at, list + at + 1, (size_t)(listed - at - 1) * sizeof *list);
        listed--;
    } else {
        for (int i = listed - 1; i > 0; i--) {
            int j = (int)rnd((uint32_t)i + 1);
            app_t t = list[i];
            list[i] = list[j];
            list[j] = t;
        }
    }
}

static void check(const shell_t *sh, const model_t *s)
{
    if (place(sh) != s->place || sh->group != s->group || sh->screen != s->screen) {
        printf("listed %d screen %d/%d group %d/%d place %d/%d held %s n %d g %d tile %d\n", listed,
               sh->screen, s->screen, sh->group, s->group, place(sh), s->place, s->held, s->m.n,
               s->m.g, s->m.tile);
        for (int i = 0; i < listed; i++)
            printf("  %d %s %d\n", i, list[i].english, list[i].group);
    }
    check_order(sh, &s->m);
    CHECK_EQ(sh->screen, s->screen);
    CHECK_EQ(sh->group, s->group);
    CHECK_EQ(place(sh), s->place);
    if (sh->screen != SHELL_SEARCH)
        return;
    if (!s->found_count) {
        CHECK(sh->found_count == 0 || sh->suggestion);
        return;
    }
    CHECK_EQ(sh->found_count, s->found_count);
    for (int i = 0; i < s->found_count; i++)
        CHECK_EQ(sh->found[i], s->found[i]);
    CHECK_EQ(sh->found_selected, s->selected);
}

/* None of these are in the names of the rows of settings in English or Polish. */
static const char *const queries[] = {"zeb", "zab", "lod", "sna", "gam", "gr",  "cl",
                                      "cal", "mu",  "fis", "min", "che", "ka",  "not",
                                      "czy", "rys", "wed", "sap", "zeg", "gry", "usta"};

static void random_steps(const char *language)
{
    shell_t sh;
    lang = language;
    listed = 0;
    start(&sh, 0);
    model_t s = {.screen = SHELL_HOME, .held = config.store ? "#store" : "#settings"};
    model_rows(&s.m);
    int failures = test_failures, under[3] = {0}, found = 0;
    for (int i = 0; i < 20000 && test_failures == failures; i++) {
        int n;
        const int *v = view(&s, &n);
        uint32_t what = rnd(20);
        if (what < 4) {
            under[s.screen == SHELL_SEARCH ? 2 : s.group]++;
            found += s.screen == SHELL_SEARCH && s.found_count > 1;
            add_or_remove();
            shell_apps(&sh, listed);
            model_change(&s);
        } else if (s.screen == SHELL_HOME) {
            if (what < 12) {
                press(&sh, OS_KEY_ENTER);
                s.screen = SHELL_LAUNCHER;
            } else {
                const char *q = queries[rnd(sizeof queries / sizeof *queries)];
                type(&sh, q);
                strcpy(s.typed, q);
                s.back = SHELL_HOME;
                s.screen = SHELL_SEARCH;
                model_search(&s);
                s.selected = 0;
                s.found_held = s.found_count ? id_of(s.found[0]) : "";
            }
        } else if (s.screen == SHELL_LAUNCHER) {
            if (what < 12) {
                int step = rnd(2) ? 1 : -1;
                key(&sh, step > 0 ? OS_KEY_RIGHT : OS_KEY_LEFT, rnd(2) ? OS_REPEAT : OS_PRESS);
                int p = s.place + step;
                if ((n >= 5 && !s.group) || (p >= 0 && p < n))
                    s.place = (p + n) % n;
                hold(&s);
            } else if (what < 15) {
                int entry = v[s.place];
                press(&sh, OS_KEY_ENTER);
                if (entry == SHELL_TILE_GAMES) {
                    s.group = true;
                    s.place = 0;
                    hold(&s);
                } else if (entry == SHELL_TILE_STORE || entry == SHELL_TILE_SETTINGS) {
                    /* Store in the group comes back to the group. */
                    CHECK_EQ(sh.screen, entry == SHELL_TILE_STORE ? SHELL_STORE : SHELL_SETTINGS);
                    press(&sh, OS_KEY_ESC);
                } else {
                    CHECK_EQ(shell_open(&sh), entry);
                }
            } else if (what < 17) {
                press(&sh, OS_KEY_ESC);
                if (s.group) {
                    s.group = false;
                    s.place = s.m.tile;
                    hold(&s);
                } else {
                    s.screen = SHELL_HOME;
                }
            } else {
                const char *q = queries[rnd(sizeof queries / sizeof *queries)];
                type(&sh, q);
                strcpy(s.typed, q);
                s.back = SHELL_LAUNCHER;
                s.screen = SHELL_SEARCH;
                model_search(&s);
                s.selected = 0;
                s.found_held = s.found_count ? id_of(s.found[0]) : "";
            }
        } else {
            if (what < 10) {
                bool up = rnd(2);
                press(&sh, up ? OS_KEY_UP : OS_KEY_DOWN);
                int k = s.selected + (up ? -1 : 1);
                if (k >= 0 && k < s.found_count)
                    s.selected = k;
                if (s.found_count)
                    s.found_held = id_of(s.found[s.selected]);
            } else if (what < 14 && s.found_count) {
                int entry = s.found[s.selected];
                press(&sh, OS_KEY_ENTER);
                s.screen = s.back;
                if (entry == SHELL_TILE_GAMES) {
                    s.screen = SHELL_LAUNCHER;
                    s.group = true;
                    s.place = 0;
                    hold(&s);
                } else if (entry == SHELL_TILE_STORE || entry == SHELL_TILE_SETTINGS) {
                    CHECK_EQ(sh.screen, entry == SHELL_TILE_STORE ? SHELL_STORE : SHELL_SETTINGS);
                    press(&sh, OS_KEY_ESC);
                    s.screen = SHELL_LAUNCHER;
                    model_show(&s, entry);
                } else {
                    CHECK_EQ(shell_open(&sh), entry);
                    model_show(&s, entry);
                }
            } else {
                press(&sh, OS_KEY_ESC);
                s.screen = s.back;
            }
        }
        check(&sh, &s);
        if (i % 8 == 0)
            draw(&sh, i * 10 * MS);
    }
    printf("%s: lists changed %d times under the row, %d in the group, %d in search (%d with more "
           "than one found)\n",
           language, under[0], under[1], under[2], found);
    CHECK(under[1] > 200 && found > 100);
    lang = "en";
}

static void styles(void)
{
    ui_launcher_t row = {
        .status = {"14:05", 3, 78, false, false, false},
        .tiles = {[1] = {"Clock", &gfx_icon_clock},
                  [2] = {"Files", &gfx_icon_files},
                  [3] = {"Games", &gfx_icon_games},
                  [4] = {"Weather", &gfx_icon_weather},
                  [5] = {"Store", &gfx_icon_store}},
        .color_ids = {[1] = "clock", "files", "@games", "weather", "@store"},
    };
    gfx_surface_t s;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    for (int light = 0; light <= 1; light++) {
        gfx_clear(&s, 0);
        row.light = light;
        gfx_scene_t scene = {.white = layer};
        ui_launcher_scene(&s, &row, &scene);
        CHECK_EQ(scene.sprite_count, 5);
        approve(light ? "launcher-light" : "launcher-color", &scene);

        /* The icon changes size slowly near each end of a one-place move. */
        ui_launcher_t zoom = {.tiles = {[3] = row.tiles[3]},
                              .color_ids = {[3] = "@games"}, .light = light};
        static const int sizes[] = {56, 53, 47, 42, 39};
        for (int i = 0; i <= 4; i++) {
            zoom.frac = i * UI_ONE / 4;
            gfx_clear(&s, 0);
            scene = (gfx_scene_t){.white = layer};
            ui_launcher_scene(&s, &zoom, &scene);
            CHECK_EQ(scene.sprite_count, 1);
            CHECK_EQ(scene.sprites[0].size, sizes[i]);
        }
    }

    /* A third-party app can have the same title as a system tile. */
    row = (ui_launcher_t){.tiles = {[3] = {"Games", &gfx_icon_clock}}};
    static uint8_t expected[sizeof layer];
    gfx_clear(&s, 0);
    ui_launcher(&s, &row);
    memcpy(expected, layer, sizeof layer);
    row.color_ids[3] = "games";
    gfx_clear(&s, 0);
    gfx_scene_t mono = {.white = layer};
    ui_launcher_scene(&s, &row, &mono);
    CHECK_EQ(mono.sprite_count, 0);
    CHECK(!memcmp(expected, layer, sizeof layer));
}

static const struct {
    const char *id, *name;
    const uint8_t *path;
} icons[] = {
#include "launcher_icons.inc"
};

enum { ICON_COUNT = sizeof icons / sizeof *icons };

/* All icon sizes during a slide, including partial columns at both ends. */
static void slide(void)
{
    gfx_surface_t s;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    for (int i = 0; i < ICON_COUNT; i++) {
        ui_launcher_t row = {.light = i % 2, .frac = i * UI_ONE / ICON_COUNT};
        for (int k = 0; k < UI_LAUNCHER_TILES; k++) {
            row.tiles[k].name = "App";
            row.color_ids[k] = icons[i].id;
        }
        gfx_scene_t scene = {.white = layer};
        gfx_clear(&s, 0);
        ui_launcher_scene(&s, &row, &scene);
        CHECK(scene.sprite_count >= 4 && scene.sprite_count <= 5);
        for (int x = 0; x < GFX_W; x += GFX_STREAM_COLUMNS) {
            _Alignas(16) uint16_t strip[GFX_STREAM_COLUMNS * GFX_ROWS];
            gfx_stream(&scene, x, GFX_STREAM_COLUMNS, strip);
        }
    }
}

/* Compare the selected tile in all three styles, including the actual packed
 * path. A path with a filled-in cutout can be well formed but still unreadable. */
static void catalog(void)
{
    enum {
        COLUMNS = 5, ROWS = (ICON_COUNT + COLUMNS - 1) / COLUMNS,
        SIDE = 80, TILE = 86, WIDTH = 3 * SIDE, HEIGHT = TILE + 27
    };
    static uint16_t grid[ROWS * HEIGHT][COLUMNS * WIDTH];
    static _Alignas(16) uint16_t panel[GFX_W * GFX_ROWS];
    gfx_surface_t s;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    for (int i = 0; i < ICON_COUNT; i++) {
        int left = i % COLUMNS * WIDTH, top = i / COLUMNS * HEIGHT;
        gfx_icon_t icon = {icons[i].path};
        for (int mode = 0; mode < 3; mode++) {
            ui_launcher_t row = {.tiles = {[3] = {"", &icon}},
                                 .color_ids = {[3] = mode ? icons[i].id : NULL},
                                 .light = mode == 2};
            gfx_scene_t scene = {.white = layer};
            gfx_clear(&s, 0);
            ui_launcher_scene(&s, &row, &scene);
            if (mode && !scene.sprite_count)
                printf("No colour artwork for %s\n", icons[i].id);
            CHECK_EQ(scene.sprite_count, mode != 0);
            for (int x = 0; x < GFX_W; x += GFX_STREAM_COLUMNS)
                gfx_stream(&scene, x, GFX_STREAM_COLUMNS, panel + x * GFX_ROWS);
            for (int x = 0; x < SIDE; x++)
                for (int y = 0; y < TILE; y++)
                    grid[top + y][left + mode * SIDE + x] =
                        panel[((GFX_W - SIDE) / 2 + x) * GFX_ROWS + 19 + y];
        }
        gfx_surface_t label;
        gfx_surface_init(&label, grid[top + TILE], COLUMNS * WIDTH, HEIGHT - TILE, GFX_RGB565);
        gfx_style_t style = {UI_FONT_APP, GFX_CENTER, 0, {0xffff, 255}};
        gfx_text(&label, left + WIDTH / 2, 18, icons[i].name, strlen(icons[i].name), &style);
    }
    test_failures += !picture_same("tests/screens/launcher-icons.png", &grid[0][0],
                                   COLUMNS * WIDTH, ROWS * HEIGHT);
}

/* Both groups can be present at once, in either order. The single native game
 * becomes a plain app again, but the last emulator keeps its group. */
static void emulators(void)
{
    static const app_t installed[] = {
        {"Game Boy", "Game Boy", SHELL_EMULATORS},
        {"Snake", "Wąż", SHELL_GAMES},
        {"Fishing", "Wędkowanie", SHELL_GAMES},
        {"Other console", "Druga konsola", SHELL_EMULATORS},
        {"Weather", "Pogoda", 0},
    };
    const char *languages[] = {"en", "pl", "ru", "es", "fr", "de"};
    for (unsigned l = 0; l < sizeof languages / sizeof *languages; ++l) {
        lang = languages[l];
        memcpy(list, installed, sizeof installed);
        shell_t sh;
        start(&sh, 5);
        type(&sh, "emulators");
        CHECK_EQ(sh.found_count, 1);
        CHECK_EQ(sh.found[0], SHELL_TILE_EMULATORS);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(sh.group, SHELL_EMULATORS);
        CHECK_EQ(sh.groups[SHELL_EMULATORS].count, 2);
        CHECK_EQ(sh.groups[SHELL_GAMES].count, 2);
        CHECK_EQ(sh.groups[SHELL_EMULATORS].tile < sh.groups[SHELL_GAMES].tile, l != 2);
        press(&sh, OS_KEY_RIGHT);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(shell_open(&sh), l == 1 ? 0 : 3);
        press(&sh, OS_KEY_ESC);
        CHECK_EQ(place(&sh), sh.groups[SHELL_EMULATORS].tile);
        type(&sh, "game boy");
        CHECK_EQ(sh.found_count, 1);
        CHECK_EQ(sh.found[0], 0);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(shell_open(&sh), 0);
        CHECK_EQ(sh.group, SHELL_EMULATORS);
        shell_apps(&sh, listed = 3);
        CHECK_EQ(sh.group, SHELL_EMULATORS);
        CHECK_EQ(place(&sh), 0);
        CHECK_EQ(sh.groups[SHELL_EMULATORS].count, 1);
        press(&sh, OS_KEY_RIGHT);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(sh.screen, SHELL_STORE);
        press(&sh, OS_KEY_ESC);
        CHECK_EQ(sh.group, SHELL_EMULATORS);
        press(&sh, OS_KEY_ESC);
        type(&sh, "games");
        CHECK_EQ(sh.found[0], SHELL_TILE_GAMES);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(sh.group, SHELL_GAMES);
        shell_apps(&sh, listed = 2);
        CHECK(!sh.group && !sh.groups[SHELL_GAMES].count);
        type(&sh, "emulators");
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(sh.group, SHELL_EMULATORS);
        shell_apps(&sh, listed = 0);
        CHECK(!sh.group && !sh.groups[SHELL_EMULATORS].count);
        draw(&sh, 1000 * MS);
    }
    lang = "en";
}

static void leave_light(void)
{
    shell_t sh;
    start(&sh, 0);
    sh.settings.icon_style = SHELL_ICONS_LIGHT;
    press(&sh, OS_KEY_ENTER);
    draw(&sh, 0);
    CHECK_EQ(layer[0], 0xee);
    CHECK_EQ(layer[sizeof layer - 1], 0xee);
    press(&sh, OS_KEY_ESC);
    draw(&sh, 0);
    CHECK_EQ(layer[0], 0);
    CHECK_EQ(layer[sizeof layer - 1], 0);
}

int main(void)
{
    styles();
    slide();
    catalog();
    emulators();
    leave_light();
    rows();
    games();
    language();
    moving();
    random_steps("en");
    random_steps("pl");
    config.store = false; /* Settings right after the apps, and only games in the group. */
    random_steps("en");
    TEST_END();
}
