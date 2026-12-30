/* Albums are directories, so a rescan does not have to open each MP3. */
#include "../common/player.h"

enum { LOOK = 3000000 }; /* So often it looks for a first album. */

typedef struct {
    player_t p;
    char albums[28][132];
    int scroll;
    os_folder_t *scan;
    int64_t since; /* When the scan started. */
    bool tracks, root, more, opened;
    bool looked, no_card; /* The card has been read through once, and there was none. */
    const char *notice;
} music_t;

static bool mp3(const char *name)
{
    size_t n = strlen(name);
    return n > 4 && name[n - 4] == '.' && lower(name[n - 3]) == 'm' && lower(name[n - 2]) == 'p' &&
           name[n - 1] == '3';
}
static void path(char *out, const music_t *a, const char *file)
{
    const char *album = a->albums[a->p.album];
    snprintf(out, OS_PATH_MAX + 1, "/music%s%s%s%s", *album ? "/" : "", album, *file ? "/" : "",
             file);
}
static void choose(music_t *a, int index)
{
    player_t *m = &a->p;
    m->album = index;
    char text[132], file[OS_PATH_MAX + 1];
    strcpy(text, a->albums[index]);
    char *sep = strstr(text, " - ");
    if (sep)
        *sep = 0;
    album_title(m, sep ? sep + 3 : *text ? text : T(ROOT), sep ? text : "MP3", "");
    path(file, a, "cover.565");
    os_file_t *f = os_open(file, OS_READ);
    bool ok = f && os_read(f, m->cover, sizeof m->cover) == sizeof m->cover;
    if (f)
        os_close(f);
    if (!ok)
        illustration(m->cover, 96, (int[]){0, 2, 4, 3, 1}[index % 5]);
}

static void scan(music_t *a, bool tracks, int64_t now)
{
    player_t *m = &a->p;
    a->notice = NULL;
    a->since = now;
    a->tracks = tracks;
    char file[OS_PATH_MAX + 1] = "/music";
    if (tracks) {
        path(file, a, "");
        m->selected = m->used = m->count = 0;
        m->started = false;
    } else {
        m->screen = LIBRARY;
        m->albums = 0;
        a->root = false;
    }
    a->scan = os_folder_open(file);
    if (!a->scan) {
        a->looked = true;
        a->no_card = os_error() == OS_NO_CARD;
    }
}
static void advance_scan(music_t *a)
{
    player_t *m = &a->p;
    os_entry_t e;
    for (int i = 0; i < 8; i++) {
        if (!os_folder_next(a->scan, &e)) {
            bool failed = os_error() != OS_OK;
            os_folder_close(a->scan);
            a->scan = NULL;
            a->looked = true;
            a->no_card = false;
            if (failed)
                a->notice = T(CARD);
            if (a->tracks) {
                if (m->count)
                    m->screen = SONGS;
                else if (!failed)
                    a->notice = T(TRACKS);
            } else {
                if (a->root)
                    a->albums[m->albums++][0] = 0;
                if (m->albums)
                    choose(a, m->album < m->albums ? m->album : 0);
            }
            return;
        }
        if (e.name[0] == '.' || !valid_utf8(e.name, strlen(e.name)))
            continue;
        if (!a->tracks) {
            if (e.folder) {
                if (m->albums >= 27 || strlen(e.name) >= sizeof a->albums[0]) {
                    a->notice = T(LIMIT);
                    continue;
                }
                strcpy(a->albums[m->albums++], e.name);
            } else if (mp3(e.name))
                a->root = true;
        } else if (!e.folder && mp3(e.name)) {
            char file[OS_PATH_MAX + 1];
            path(file, a, e.name);
            e.name[strlen(e.name) - 4] = 0;
            if (!song(m, e.name, file, 0))
                a->notice = T(LIMIT);
        }
    }
}
static void open_app(void *app, int64_t now)
{
    music_t *a = app;
    char file[OS_PATH_MAX + 1];
    if (os_opened(file, sizeof file)) {
        /* A single track, even when it is outside the album folders. */
        player_t *m = &a->p;
        const char *name = strrchr(file, '/') + 1;
        char title[OS_NAME_MAX + 1];
        copy_text(title, sizeof title, name);
        if (mp3(title))
            title[strlen(title) - 4] = 0;
        a->opened = true;
        album_title(m, title, "MP3", "");
        illustration(m->cover, 96, 0);
        m->albums = 1;
        m->screen = SONGS;
        os_entry_t entry;
        if (!song(m, title, file, 0) || !os_look(file, &entry) || entry.folder || !play_song(m))
            a->notice = T(PLAY_FAIL);
        return;
    }
    uint8_t last = 0;
    if (os_load("album", &last, 1) == 1 && last < 28)
        a->p.album = last;
    scan(a, false, now);
}
static void close_app(void *app)
{
    music_t *a = app;
    if (a->opened)
        return;
    if (a->scan)
        os_folder_close(a->scan);
    uint8_t last = (uint8_t)a->p.album;
    os_save("album", &last, 1);
}
static void lyrics(music_t *a)
{
    player_t *m = &a->p;
    char name[OS_PATH_MAX + 1];
    strcpy(name, m->tracks[m->selected].source);
    strcpy(name + strlen(name) - 3, "txt");
    os_file_t *f = os_open(name, OS_READ);
    if (!f) {
        a->notice = T(LYRICS);
        return;
    }
    size_t n = os_read(f, m->buffer, sizeof m->buffer - 1);
    bool ok = os_close(f);
    if (!ok || !n || !valid_utf8(m->buffer, n)) {
        a->notice = T(LYRICS);
        return;
    }
    char *at = m->buffer;
    for (size_t i = 0; i < n; i++)
        if (m->buffer[i] != '\r')
            *at++ = m->buffer[i];
    *at = 0;
    m->screen = LYRICS;
    a->scroll = 0;
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    music_t *a = app;
    player_t *m = &a->p;
    if (k->kind == OS_RELEASE)
        return true;
    int c = lower(k->code), d = arrow(c);
    if (a->opened && c == OS_KEY_ESC && m->screen != LYRICS)
        return false;
    if (a->scan)
        return c != OS_KEY_ESC;
    a->notice = NULL;
    if (m->screen == LIBRARY) {
        if (c == 'r' || (c == OS_KEY_ENTER && !m->albums))
            scan(a, false, now);
        else if (d && m->albums)
            choose(a, step(m->album, d, m->albums));
        else if (c == OS_KEY_ENTER)
            scan(a, true, now);
        else
            return false;
    } else if (m->screen == SONGS) {
        if (c == OS_KEY_ESC)
            m->screen = LIBRARY;
        else if (d)
            m->selected = step(m->selected, d, m->count);
        else if ((c == OS_KEY_ENTER || c == ' ') && !play_song(m))
            a->notice = T(PLAY_FAIL);
    } else if (m->screen == LYRICS) {
        if (c == 'l' || c == OS_KEY_ESC)
            m->screen = PLAYER;
        else if (d > 0 && a->more)
            a->scroll++;
        else if (d < 0 && a->scroll)
            a->scroll--;
    } else if (c == 'l')
        lyrics(a);
    else if (!player_key(m, c, k))
        a->notice = T(PLAY_FAIL);
    return true;
}
/* No album to show, or the first look for them still runs. */
static void bare(const music_t *a, gfx_surface_t *s, bool waits)
{
    static const backdrop_t dusk = {
        {{{116, 42, 50}, {104, 40, 48}, {92, 38, 50}, {78, 34, 50}, {66, 30, 48}},
         {{104, 36, 46}, {92, 34, 46}, {80, 32, 46}, {66, 28, 44}, {54, 24, 42}},
         {{82, 28, 40}, {72, 26, 40}, {62, 24, 38}, {50, 21, 36}, {40, 18, 34}}}};
    bool said = a->looked && a->notice;
    bare_library(s, &dusk, 0xd8434f, 0xffdcdc, a->looked && a->no_card,
                 !a->looked   ? waits ? T(LOADING) : ""
                 : a->no_card ? T(NO_CARD)
                 : said       ? a->notice
                              : T(EMPTY),
                 !a->looked   ? ""
                 : a->no_card ? T(PUT_CARD)
                 : said       ? T(AGAIN)
                              : T(PUT));
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    music_t *a = app;
    player_t *m = &a->p;
    if (!a->scan && !m->albums && !a->notice && now >= a->since + LOOK)
        scan(a, false, now); /* Perhaps the card is in by now. */
    if (a->scan)
        advance_scan(a);
    bool waits = a->scan && now >= a->since + UNSAID;
    if (!m->albums || (a->scan && !a->tracks)) {
        bare(a, s, waits);
        return a->scan ? now : a->notice ? OS_NEVER : a->since + LOOK;
    }
    int64_t next = OS_NEVER;
    switch (m->screen) {
    case LIBRARY:
        library(m, s);
        break;
    case SONGS:
        album_view(m, s);
        break;
    case PLAYER:
        next = playing(m, s, now);
        break;
    case LYRICS:
        ground(m, s, 55);
        a->more = paragraph(s, m->buffer, 20, 5, a->scroll, RowB, WHITE, false);
        L(12, 123, m->tracks[m->selected].title, Small, 0xffdcdc);
        break;
    }
    if (waits)
        a->notice = T(LOADING);
    if (a->notice) {
        box(s, 4, 103, 232, 29, 9, 0x201c24);
        C(120, 123, a->notice, SmallB, WHITE);
    }
    if (waits)
        a->notice = NULL;
    return a->scan ? now : next;
}
const os_app_t app_music = {SUMIOS_API, sizeof(music_t), open_app, close_app, key, draw};
