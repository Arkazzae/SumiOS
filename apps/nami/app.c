/* Subsonic profiles. The firmware authenticates directly with the user's server. */
#include "../common/player.h"
#include "../common/vacant.h"

enum { PROFILES, ALBUMS, COVER, TRACKS };
typedef struct {
    player_t p;
    char data[4096], servers[640], *rows[20 * 4], *profiles[8 * 2];
    int op, status, server, pick, total, page, tracks_page, requested;
    bool listed;
    vacancy_t vacancy; /* Of the servers. */
    const char *notice;
} nami_t;
static void ask_for(nami_t *a, int op)
{
    player_t *m = &a->p;
    const char *actions[] = {"servers", "albums", "cover", "tracks"};
    a->op = op;
    a->notice = NULL;
    char q[192] = "";
    if (op == ALBUMS)
        snprintf(q, sizeof q, "%d\t%d", a->server, a->page);
    else if (op == TRACKS && a->requested)
        snprintf(q, sizeof q, "%d\t%.150s\t%d", a->server, a->rows[m->album * 4], a->requested);
    else if (op == COVER || op == TRACKS)
        snprintf(q, sizeof q, "%d\t%.150s", a->server, a->rows[m->album * 4]);
    a->status = os_request(actions[op], q, strlen(q),
                           op == COVER      ? sizeof m->cover
                           : op == ALBUMS   ? sizeof a->data - 1
                           : op == PROFILES ? sizeof a->servers - 1
                                            : sizeof m->buffer - 1);
}
static void albums(nami_t *a, int server)
{
    a->server = server;
    a->page = 0;
    ask_for(a, ALBUMS);
}
static void choose(nami_t *a, int album)
{
    player_t *m = &a->p;
    m->album = album;
    a->tracks_page = a->requested = 0;
    char **row = a->rows + album * 4;
    album_title(m, row[1], row[2], row[3]);
    illustration(m->cover, 96, album);
    ask_for(a, COVER);
    if (a->status != OS_PENDING)
        a->status = 0;
}
static void open_app(void *app, int64_t now)
{
    (void)now;
    nami_t *a = app;
    a->p.screen = SOURCES;
    ask_for(a, PROFILES);
}
static void close_app(void *app)
{
    os_cancel();
    erase(app, sizeof(nami_t));
}
static void finish(nami_t *a)
{
    player_t *m = &a->p;
    if (a->op == COVER) {
        int n = os_response(m->cover, sizeof m->cover);
        if (n == OS_PENDING)
            return;
        if (n != (int)sizeof m->cover)
            illustration(m->cover, 96, m->album);
        a->status = 0;
        return;
    }
    int n = answer(m->buffer, sizeof m->buffer);
    a->status = n < 0 ? n : 0;
    if (n < 0)
        return;
    if (a->op == PROFILES) {
        int total = records(m->buffer, 2, 8);
        if (total < 0 || n >= (int)sizeof a->servers) {
            a->status = OS_FAILED_REQUEST;
            return;
        }
        memcpy(a->servers, m->buffer, (size_t)n + 1);
        split(a->servers, a->profiles, total, 2);
        a->total = total;
        if (a->pick >= total)
            a->pick = 0;
        if (total == 1 && !a->listed)
            albums(a, 0); /* The only server opens by itself. */
        a->listed = true;
        a->vacancy.known = true;
    } else if (a->op == ALBUMS) {
        int total = records(m->buffer, 4, 20);
        if (total < 0 || n >= (int)sizeof a->data) {
            a->status = OS_FAILED_REQUEST;
            return;
        }
        if (!total) {
            a->notice = a->page ? T(LAST_PAGE) : T(EMPTY);
            if (a->page)
                a->page--;
            return;
        }
        memcpy(a->data, m->buffer, (size_t)n + 1);
        split(a->data, a->rows, total, 4);
        m->albums = total;
        m->screen = LIBRARY;
        choose(a, 0);
    } else {
        int total = records(m->buffer, 3, OS_TRACKS_MAX);
        if (total == 0) {
            a->notice = a->requested ? T(LAST_PAGE) : T(TRACKS);
            return;
        }
        if (total < 0) {
            a->status = OS_FAILED_REQUEST;
            return;
        }
        m->count = m->used = m->selected = 0;
        char *p = m->buffer;
        for (int i = 0; i < total; i++) {
            char *row = strsep(&p, "\n"), *name = strsep(&row, "\t"), *time = strsep(&row, "\t");
            if (strncmp(row, "https://", 8))
                continue;
            unsigned seconds = (unsigned)strtoul(time, NULL, 10);
            if (!song(m, name, row, seconds)) {
                a->notice = T(LIMIT);
                break;
            }
        }
        if (!m->count)
            a->notice = T(TRACKS);
        else {
            a->tracks_page = a->requested;
            m->started = false;
            m->screen = SONGS;
        }
    }
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    nami_t *a = app;
    player_t *m = &a->p;
    int c = lower(k->code), delta = arrow(c);
    if (k->kind == OS_RELEASE)
        return true;
    if (a->status == OS_PENDING) {
        if (c == OS_KEY_ESC) {
            os_cancel();
            a->status = 0;
        }
        return true;
    }
    bool shut = m->screen == SOURCES && a->op == ALBUMS && (a->status || a->notice);
    a->status = 0;
    a->notice = NULL;
    if (shut && c == OS_KEY_ESC)
        return true; /* From a library that did not open back to the servers. */
    if (m->screen == INFO) {
        m->screen = SOURCES;
        if (c == OS_KEY_ENTER)
            ask_for(a, PROFILES);
    } else if (m->screen == SOURCES) {
        if (delta)
            a->pick = step(a->pick, delta, a->total + 1);
        else if (c == 'r')
            ask_for(a, PROFILES);
        else if (c == OS_KEY_ENTER) {
            if (a->pick < a->total)
                albums(a, a->pick);
            else if (os_request("settings", "", 0, 1) != OS_PENDING)
                m->screen = INFO; /* An older system has no form for it. */
        } else
            return false;
    } else if (c == 's' || c == OS_KEY_TAB)
        m->screen = SOURCES;
    else if (m->screen == LIBRARY) {
        if (c == OS_KEY_ESC)
            m->screen = SOURCES;
        else if (c == 'n' || c == 'p') {
            if (c == 'n')
                a->page++;
            else if (a->page)
                a->page--;
            ask_for(a, ALBUMS);
        } else if (delta)
            choose(a, step(m->album, delta, m->albums));
        else if (c == OS_KEY_ENTER) {
            a->requested = a->tracks_page;
            ask_for(a, TRACKS);
        }
    } else if (m->screen == SONGS) {
        if (c == OS_KEY_ESC)
            m->screen = LIBRARY;
        else if (c == 'n' || (c == 'p' && a->tracks_page)) {
            a->requested = a->tracks_page + (c == 'n' ? 1 : -1);
            ask_for(a, TRACKS);
        } else if (delta)
            m->selected = step(m->selected, delta, m->count);
        else if ((c == OS_KEY_ENTER || c == ' ') && !play_song(m))
            a->notice = T(PLAY_FAIL);
    } else if (!player_key(m, c, k))
        a->notice = T(PLAY_FAIL);
    return true;
}
enum { Ground = 0x0d1b20, Cyan = 0x4fe0d1, Deep = 0x17665f, Pale = 0xb6d4d7 };

/* A sleeve with the five bars of the app and its record. When it did not work, the record stays
 * inside and the bars are flat. */
static void sleeve(gfx_surface_t *s, mood_t mood)
{
    enum { Vinyl = 0x05090b, Groove = 0x24383d };
    if (mood == WHOLE) {
        circle(s, 216, 98, 33, Vinyl);
        for (int r = 17; r <= 29; r += 4)
            ring(s, 216, 98, r, 1, Groove);
        circle(s, 216, 98, 11, Pale);
        circle(s, 216, 98, 2, Vinyl);
    }
    box(s, 146, 61, 74, 74, 10, lit(Cyan, mood));
    static const uint8_t heights[] = {14, 27, 44, 21, 33};
    if (mood != WHOLE)
        box(s, 160, 95, 46, 6, 2.4, Ground);
    else
        for (int i = 0; i < 5; i++)
            box(s, 160 + 10 * i, 98 - .5 * heights[i], 6, heights[i], 2.4, Ground);
}
static const backdrop_t no_covers = {
    {{{30, 92, 92}, {22, 72, 76}, {17, 54, 60}, {18, 60, 68}, {22, 72, 80}},
     {{22, 68, 72}, {17, 54, 60}, {14, 40, 46}, {15, 44, 50}, {17, 54, 60}},
     {{13, 27, 32}, {13, 27, 32}, {11, 23, 28}, {11, 23, 28}, {13, 27, 32}}}};
/* Before there is an album: the places of the covers, and why. */
static void no_albums(const nami_t *a, gfx_surface_t *s, bool quiet)
{
    words_t w = {"", "", NULL};
    if (a->notice)
        w = (words_t){a->notice, T(EMPTY_HINT), NULL};
    else if (!quiet && a->status) {
        w = trouble(a->status);
        if (a->status == OS_PENDING)
            w.hint = a->profiles[2 * a->server];
        else if (!w.hint || a->status == OS_FAILED_REQUEST)
            w.hint = T(ENTER_AGAIN);
    }
    mood_t mood = a->status == OS_OFFLINE                ? DARK
                  : a->status && a->status != OS_PENDING ? BROKEN
                                                         : WHOLE;
    backdrop_t mesh = no_covers;
    if (mood == DARK)
        for (int i = 0; i < 45; i++)
            mesh.rgb[i / 15][i / 3 % 5][i % 3] /= 2;
    bare_library(s, &mesh, lit(Deep, mood), Pale, false, w.title, w.hint);
    if (mood != WHOLE) { /* No notes, only the flat line of silence. */
        box(s, 82, 12, 76, 76, 11, lit(Deep, mood));
        box(s, 97, 47, 46, 6, 2.4, lit(Cyan, mood));
    }
}
/* The library keeps its covers, and the line hides both of its texts. */
static void notice(const nami_t *a, gfx_surface_t *s, const char *text)
{
    if (a->p.screen != LIBRARY) {
        toast(s, text);
        return;
    }
    box(s, 4, 92, 232, 40, 9, 0x263346);
    C(120, 117, text, SmallB, WHITE);
}
static void servers(nami_t *a, gfx_surface_t *s, int64_t now)
{
    clear(s, Ground);
    const int heights[] = {7, 13, 21, 10, 16};
    for (int i = 0; i < 5; i++)
        box(s, 12 + 4 * i, 18 - .5 * heights[i], 3, heights[i], 1.2, Cyan);
    L(39, 25, "Nami", Title, WHITE);
    R(228, 23, T(SERVERS), Caption, Pale);
    if (a->p.screen == INFO) {
        sleeve(s, WHOLE);
        say(s, (words_t){T(SETTINGS), T(SETTINGS_HINT), T(RELOAD)});
        return;
    }
    if (!a->total) {
        const words_t none = {T(NEEDS_SETUP), T(SETUP_HINT), T(ENTER_ADDS)};
        if (!vacant(s, &a->vacancy, a->status, now, none, none, sleeve))
            for (int i = 0; i < 3; i++)
                faint(s, 4, 36 + i * 29, 232, 27, 9, WHITE, 16);
        return;
    }
    int first = first_row(a->pick, a->total + 1, 3);
    for (int i = 0; i < 3 && i + first <= a->total; i++) {
        int n = i + first, y = 56 + i * 29;
        bool on = n == a->pick;
        if (on)
            box(s, 4, y - 20, 232, 29, 9, WHITE);
        if (n == a->total) {
            unsigned col = on ? 0x092321 : Cyan;
            line(s, 13, y - 2, 25, y - 2, 2, col);
            line(s, 19, y - 8, 19, y + 4, 2, col);
            L(34, y + 3, T(ADD_SERVER), Row, col);
        } else {
            fit(13, y, a->profiles[n * 2], on ? RowB : Row, on ? 0x092321 : WHITE, 116);
            label(s, 227, y - (i == 0), a->profiles[n * 2 + 1], Small, on ? 0x245d59 : Pale,
                  GFX_RIGHT, 94);
        }
    }
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    nami_t *a = app;
    player_t *m = &a->p;
    if (a->status == OS_PENDING)
        finish(a);
    int64_t next = OS_NEVER;
    bool quiet = unsaid(&a->vacancy.wait, a->status, now), said = false;
    switch (m->screen) {
    case SOURCES:
        /* A server was chosen: from here on this is its library. */
        said = a->op == ALBUMS && (a->status || a->notice);
        if (said)
            no_albums(a, s, quiet);
        else
            servers(a, s, now);
        said |= !a->total;
        break;
    case INFO:
        servers(a, s, now);
        break;
    case LIBRARY:
        said = a->notice == T(TRACKS);
        if (said)
            bare_library(s, &no_covers, Deep, Pale, false, m->title, a->notice);
        else
            library(m, s);
        break;
    case SONGS:
        album_view(m, s);
        if (a->tracks_page) {
            char number[16];
            snprintf(number, sizeof number, "%d", a->tracks_page + 1);
            box(s, 202, 9, 30, 20, 7, 0x821b38);
            C(217, 24, number, SmallB, WHITE);
        }
        break;
    case PLAYER:
        next = playing(m, s, now);
        break;
    }
    if (a->status && a->op != COVER && !quiet && !said)
        notice(a, s, reason(a->status));
    if (a->notice && !said)
        notice(a, s, a->notice);
    return a->status == OS_PENDING ? look_again(&a->vacancy.wait, now, 120000) : next;
}
const os_app_t app_nami = {SUMIOS_API, sizeof(nami_t), open_app, close_app, key, draw};
