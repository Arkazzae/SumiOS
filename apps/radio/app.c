/* Radio: a dial of station covers. Left and right turn it, Enter plays the station under it, and
 * the system plays on after the app is closed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sumios.h"
#include "radio.h"
#include "text.h"

enum {
    MOVE_US = 260000,  /* The dial comes to rest in this time. */
    TUNE_US = 1000000, /* While a station plays, the one under the dial plays after this rest. */
    LOOK_US = 250000,  /* How often to ask what plays. */
    CHUNK = 1024,      /* Bytes of the file read at once, */
    CHUNKS = 4,        /* and so many in one picture. */
    NEAR = 74,         /* From the middle to the next cover, and from that to the one after. */
    FAR = 53,
    DIAL_Y = 50,
    NAME_Y = 108,
    LINE_Y = 126,
    TEXT_W = 216,
    TEXT_TOP = 92,   /* Below the covers. */
    DIM_BACK = 29,   /* A station that waits or is paused, in 1/64: 45% of the background, */
    DIM_COVER = 27,  /* and 42% of its cover. */
    SECONDARY = 187, /* #BBBBBB as white over the background. */
    VERSION = 1,
};

_Static_assert((int)BIG == OS_ALBUM_SIZE, "the middle cover fits the album");

typedef enum { MARK_NONE, MARK_PLAY, MARK_WIFI } mark_t;

typedef enum { NOTICE_NONE, NOTICE_NO_CARD, NOTICE_NOT_SAVED, NOTICE_FIRST } notice_t;

/* Packed from brand/icons/play.svg and wifi.svg, as gfx/path.h describes. */
static const uint8_t play_icon[] = {65,  56,  48,  193, 56, 32,  70,  40, 129, 210, 120, 193, 224,
                                    128, 210, 136, 129, 70, 216, 193, 56, 224, 56,  208, 0};
static const uint8_t wifi_icon[] = {65,  128, 214, 129, 94,  180, 194, 108, 166, 128, 166, 148, 166,
                                    162, 180, 65,  57,  143, 194, 86,  114, 128, 114, 170, 114, 199,
                                    143, 129, 179, 163, 194, 158, 142, 128, 142, 98,  142, 77,  163,
                                    65,  18,  105, 194, 64,  59,  128, 59,  192, 59,  238, 105, 129,
                                    217, 125, 194, 180, 88,  128, 88,  76,  88,  39,  125, 0};

static const char *title_of(const radio_t *r, int i)
{
    return r->list.text + r->list.stations[i].title;
}

/* --- The background, as the system draws it: a quadratic B-spline through 5 x 3 colours,
 * dithered by a 4 x 4 pattern. Colours are steps of the panel with 24 bits of fraction. --- */

enum { FRACTION = 24 };

#define SCALE(a, num, den) ((int32_t)(((int64_t)(a) * (((int64_t)(num) << 32) / (den))) >> 32))

typedef struct {
    int32_t value, step, bend;
} curve_t;

static void across(const backdrop_t *b, int x, int dim, int32_t control[3][3])
{
    int g = 2 * x + 61, k = g / 120;
    g -= k * 120;
    int w0 = (120 - g) * (120 - g), w2 = g * g, w1 = 28800 - w0 - w2;
    int left = k ? k - 1 : 0, right = k < 4 ? k + 1 : 4;
    for (int row = 0; row < 3; row++) {
        const uint8_t(*c)[3] = b->rgb[row];
        for (int i = 0; i < 3; i++) {
            int64_t sum = c[left][i] * w0 + c[k][i] * w1 + c[right][i] * w2;
            int64_t scale = ((int64_t)(i == 1 ? 63 : 31) << (FRACTION + 16)) / (28800 * 255);
            control[row][i] = (int32_t)((sum * scale >> 16) * dim >> 6);
        }
    }
}

/* At g, where a step of one pixel down is 4. */
static curve_t curve(int32_t a, int32_t b, int32_t c, int g)
{
    int32_t slope = b - a, bend = a - 2 * b + c, bend_step = SCALE(bend, 16, 145800);
    return (curve_t){
        .value = (a + b) / 2 + SCALE(slope, 1, 270) * g +
                 (int32_t)((int64_t)SCALE(bend, 256, 145800) * (g * g) >> 8),
        .step = SCALE(slope, 4, 270) + (int32_t)((int64_t)SCALE(bend, 256 * 8, 145800) * g >> 8) +
                bend_step,
        .bend = 2 * bend_step,
    };
}

/* Start partway down the same rounded curve as a full redraw. */
static curve_t advance(curve_t c, int rows)
{
    c.value += rows * c.step + rows * (rows - 1) / 2 * c.bend;
    c.step += rows * c.bend;
    return c;
}

static void column(int32_t control[3][3], const uint32_t threshold[4], uint16_t *out, int y0,
                   int y1)
{
    static const struct {
        uint8_t y0, y1, g, a, b, c;
    } parts[3] = {{0, 34, 137, 0, 0, 1}, {34, 101, 3, 0, 1, 2}, {101, GFX_ROWS, 1, 1, 2, 2}};
    for (int s = 0; s < 3; s++) {
        int from = y0 > parts[s].y0 ? y0 : parts[s].y0, to = y1 < parts[s].y1 ? y1 : parts[s].y1;
        if (from >= to)
            continue;
        const int32_t *a = control[parts[s].a], *b = control[parts[s].b], *c = control[parts[s].c];
        int g = parts[s].g, skip = from - parts[s].y0;
        curve_t red = advance(curve(a[0], b[0], c[0], g), skip);
        curve_t green = advance(curve(a[1], b[1], c[1], g), skip);
        curve_t blue = advance(curve(a[2], b[2], c[2], g), skip);
        for (int y = from; y < to; y++) {
            uint32_t t = threshold[y & 3];
            out[y * GFX_W] = (uint16_t)(((uint32_t)red.value + t) >> (FRACTION - 11) & 0xf800) |
                             (uint16_t)(((uint32_t)green.value + t) >> (FRACTION - 5) & 0x07e0) |
                             (uint16_t)(((uint32_t)blue.value + t) >> FRACTION);
            red.value += red.step;
            red.step += red.bend;
            green.value += green.step;
            green.step += green.bend;
            blue.value += blue.step;
            blue.step += blue.bend;
        }
    }
}

/* Rows y0 to y1 of the whole width. */
static void backdrop(gfx_surface_t *s, const backdrop_t *b, bool dim, int y0, int y1)
{
    static const uint8_t order[4][4] = {
        {0, 12, 3, 15}, {8, 4, 11, 7}, {2, 14, 1, 13}, {10, 6, 9, 5}};
    for (int x = 0; x < GFX_W; x++) {
        int32_t control[3][3];
        uint32_t threshold[4];
        across(b, x, dim ? DIM_BACK : 64, control);
        for (int y = 0; y < 4; y++)
            threshold[y] = (uint32_t)(2 * order[x & 3][y] + 1) << (FRACTION - 5);
        column(control, threshold, (uint16_t *)s->pixels + x, y0, y1);
    }
    gfx_surface_dirty(s, 0, GFX_W);
}

/* --- Covers --- */

/* A cover of the dial into RGB565, with its colours dimmed by `dim` / 64. */
static void unpack(const uint16_t colours[16], const uint8_t *pixels, int z, int dim, uint16_t *out)
{
    uint16_t c[16];
    for (int i = 0; i < 16; i++)
        c[i] = gfx_scale565(colours[i], (unsigned)dim);
    for (int i = 0; i < z * z / 2; i++) {
        out[2 * i] = c[pixels[i] & 15];
        out[2 * i + 1] = c[pixels[i] >> 4];
    }
}

/* A station without a drawn cover: its first letter on its colour. */
static void letter(const char *title, uint16_t colour, int z, int dim, uint16_t *out)
{
    gfx_surface_t s;
    gfx_surface_init(&s, out, z, z, GFX_RGB565);
    gfx_clear(&s, gfx_scale565(colour, (unsigned)dim));
    const char *end = title + strlen(title), *at = title;
    gfx_utf8(&at, end);
    os_font_t font = z == BIG ? OS_FONT_19_BOLD : z == MID ? OS_FONT_17_BOLD : OS_FONT_14_BOLD;
    gfx_style_t style = {os_font(font), GFX_CENTER, 0, {gfx_scale565(0xffff, (unsigned)dim), 255}};
    gfx_text(&s, z / 2, z / 2 + (z == SMALL ? 5 : 7), title, (size_t)(at - title), &style);
}

/* The cover of station `i` at `at` from the middle of the dial, in 1/256 of a station. */
static void cover(radio_t *r, gfx_surface_t *s, int i, int32_t at, bool dim)
{
    int32_t n = abs(at);
    int z = n < 128 ? BIG : n < 410 ? MID : SMALL;
    int32_t dx = n < 256 ? n * NEAR : NEAR * 256 + (n - 256) * FAR;
    int x = (GFX_W / 2 * 256 + (at < 0 ? -dx : dx) - z * 128 + 128) >> 8;
    if (x >= GFX_W || x + z <= 0)
        return;
    /* The caption is painted last. All covers end above its first row, so even
     * moving covers can use this part of the RGB565 layer as their scratch space. */
    _Static_assert(DIAL_Y + BIG / 2 <= TEXT_TOP, "no overlap with the dial");
    _Static_assert(BIG * BIG <= (GFX_ROWS - TEXT_TOP) * GFX_W, "room below the dial");
    uint16_t *pixels = (uint16_t *)s->pixels + TEXT_TOP * GFX_W;
    uint8_t look = r->list.stations[i].look;
    int light = dim ? DIM_COVER : 64;
    bool album = z == BIG && i == r->sel && r->album && os_play_album(&r->seen, pixels);
    if (!album && look >= COVERS)
        letter(title_of(r, i), radio_letters[look - COVERS], z, light, pixels);
    else if (!album && z == BIG)
        unpack(radio_big[look].colours, radio_big[look].pixels, z, light, pixels);
    else if (z == MID)
        unpack(radio_mid[look].colours, radio_mid[look].pixels, z, light, pixels);
    else if (z == SMALL)
        unpack(radio_small[look].colours, radio_small[look].pixels, z, light, pixels);
    gfx_image_t im = {pixels, (int16_t)z, (int16_t)z, (int16_t)z};
    gfx_image(s, &im, x, DIAL_Y - z / 2, GFX_FX(z) * 14 / 100);
}

/* --- What plays --- */

static bool here(const radio_t *r)
{
    return r->mine && r->seen.track == r->sel && !r->tune_at;
}

/* The line under the name, and the sign on the cover. */
static const char *status(const radio_t *r, char *out, size_t size, mark_t *mark)
{
    const char *lang = os_language();
    *mark = MARK_PLAY;
    if (r->failed && r->failed_at == r->sel)
        return text_in(lang, TEXT_NO_MEMORY);
    if (here(r)) {
        switch (r->seen.state) {
        case OS_STARTING:
            *mark = MARK_WIFI;
            return text_in(lang, TEXT_CONNECTING);
        case OS_PLAYING:
            *mark = MARK_NONE;
            return *r->seen.says ? r->seen.says : text_in(lang, TEXT_ON_AIR);
        case OS_PAUSED:
            return text_in(lang, TEXT_PAUSED);
        case OS_WAITING:
            *mark = MARK_WIFI;
            return text_in(lang, r->saved.heard ? TEXT_LOST : TEXT_NO_WIFI);
        case OS_BROKEN:
            if (r->seen.why == OS_PLAY_NO_NETWORK)
                return text_in(lang, r->saved.heard ? TEXT_NO_CONNECTION : TEXT_NO_WIFI);
            return text_in(lang, r->seen.why == OS_PLAY_NOT_MP3     ? TEXT_NOT_MP3
                                 : r->seen.why == OS_PLAY_NO_MEMORY ? TEXT_NO_MEMORY
                                                                    : TEXT_REFUSED);
        default:
            break;
        }
    }
    *mark = MARK_NONE;
    if (r->notice == NOTICE_NO_CARD)
        return text_in(lang, TEXT_NO_CARD);
    if (r->notice == NOTICE_NOT_SAVED)
        return text_in(lang, TEXT_NOT_SAVED);
    if (r->notice == NOTICE_FIRST)
        return text_first(lang, out, size, r->list.count);
    return text_position(lang, out, size, r->sel + 1, r->list.count);
}

static void save(radio_t *r)
{
    r->saved.station = (uint8_t)r->sel;
    os_save("dial", &r->saved, sizeof r->saved);
}

static void play(radio_t *r)
{
    os_track_t tracks[OS_TRACKS_MAX];
    for (int i = 0; i < r->list.count; i++) {
        const station_t *st = &r->list.stations[i];
        tracks[i] = (os_track_t){r->list.text + st->source, r->list.text + st->title, NULL,
                                 st->look < COVERS ? &radio_covers[st->look] : NULL,
                                 st->look < COVERS ? 0 : radio_letters[st->look - COVERS]};
    }
    r->tune_at = 0;
    r->failed = !(r->covers ? os_play_compact(tracks, r->list.count, r->sel)
                            : os_play(tracks, r->list.count, r->sel));
    r->failed_at = (uint8_t)r->sel;
    if (!r->failed) {
        r->saved.played = r->hash;
        r->saved.heard = 0;
        save(r);
    }
    r->look_at = 0;
}

/* Asks what plays. */
static void look(radio_t *r)
{
    r->mine = os_playing(&r->seen) && r->saved.played == r->hash;
    r->saved.heard |= r->mine && r->seen.state == OS_PLAYING;
}

/* --- The list --- */

static void use_starting(radio_t *r, notice_t notice)
{
    list_feed(&r->list, radio_starting, strlen(radio_starting));
    list_end(&r->list);
    r->list.state = LIST_READY;
    r->notice = notice;
}

/* Writes the starting list next to its place and moves it there, so that the file is never half
 * written. A move that was cut short is done again. */
static bool write_starting(void)
{
    static const char part[] = RADIO_FILE ".new";
    os_make_folder("/radio");
    os_file_t *f = os_open(part, OS_WRITE);
    if (!f)
        return false;
    bool written = os_write(f, radio_starting, strlen(radio_starting));
    if (os_close(f) && written && os_rename(part, RADIO_FILE))
        return true;
    os_remove(part);
    return false;
}

static void start_reading(radio_t *r)
{
    os_entry_t entry;
    if (os_look(RADIO_FILE, &entry)) {
        r->size = entry.size < FILE_MAX ? entry.size : FILE_MAX;
        r->list.more = entry.size > FILE_MAX;
        r->file = os_open(RADIO_FILE, OS_READ);
        r->list.state = r->file ? LIST_READING : LIST_FAILED;
    } else if (os_error() == OS_NOT_FOUND) {
        use_starting(r, write_starting() ? NOTICE_NONE : NOTICE_NOT_SAVED);
    } else if (os_error() == OS_NO_CARD) {
        use_starting(r, NOTICE_NO_CARD);
    } else {
        r->list.state = LIST_FAILED;
    }
}

static void read_some(radio_t *r)
{
    char chunk[CHUNK];
    bool going = true, broken = false;
    for (int i = 0; i < CHUNKS && going && r->list.read < r->size; i++) {
        uint32_t want = r->size - r->list.read < CHUNK ? r->size - r->list.read : CHUNK;
        size_t got = os_read(r->file, chunk, want);
        broken = got < want;
        going = list_feed(&r->list, chunk, got) && !broken;
    }
    if (going && r->list.read < r->size)
        return;
    os_close(r->file);
    r->file = NULL;
    list_end(&r->list);
    if (broken) /* Half a list would look like the whole of it. */
        r->list.count = 0;
    r->list.state = r->list.count ? LIST_READY : broken ? LIST_FAILED : LIST_EMPTY;
    r->notice = r->list.more ? NOTICE_FIRST : NOTICE_NONE;
}

/* The list is ready: where the dial stands and what plays. */
static void ready(radio_t *r)
{
    r->hash = list_hash(&r->list);
    r->sel = r->saved.station < r->list.count ? r->saved.station : 0;
    look(r);
    if (r->mine)
        r->sel = r->seen.track < r->list.count ? r->seen.track : r->sel;
    r->look_at = 0;
    r->full = true;
}

/* --- The app --- */

static void open(void *app, int64_t now)
{
    radio_t *r = app;
    (void)now;
    saved_t saved;
    if (os_load("dial", &saved, sizeof saved) == sizeof saved && saved.version == VERSION &&
        saved.heard <= 1)
        r->saved = saved;
    r->saved.version = VERSION;
    uint8_t enabled;
    r->covers = os_load("covers", &enabled, 1) == 1 && enabled == 1;
    start_reading(r);
    if (r->list.state != LIST_READING)
        ready(r);
}

static void close(void *app)
{
    radio_t *r = app;
    if (r->covers)
        os_play_album(NULL, NULL);
    if (r->file)
        os_close(r->file);
    if (r->list.count)
        save(r);
}

/* Where the dial is on its way to rest, in 1/256 of a station: it slows down as (1 - t)³. */
static int32_t offset(const radio_t *r, int64_t now)
{
    if (now - r->moved >= MOVE_US)
        return 0;
    int32_t left = (int32_t)(256 - (now - r->moved) * 256 / MOVE_US);
    return (int32_t)((int64_t)r->from * left * left * left >> 24);
}

static void turn(radio_t *r, int by, int64_t now)
{
    int n = r->list.count, to = r->sel + by;
    if (n < 5 && (to < 0 || to >= n))
        return;
    r->album = false;
    r->look_at = 0;
    r->sel = (to + n) % n;
    int32_t at = offset(r, now) + by * 256;
    r->from = at > 3 * 256 ? 3 * 256 : at < -3 * 256 ? -3 * 256 : at;
    r->moved = now;
    r->notice = NOTICE_NONE;
    bool sounds = r->mine && r->seen.state != OS_PAUSED && r->seen.state != OS_SILENT &&
                  r->seen.state != OS_BROKEN;
    r->tune_at = sounds && r->seen.track != r->sel ? now + TUNE_US : 0;
    r->full = true;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    radio_t *r = app;
    if (r->prompt || key->code == 'c' || key->code == 'C') {
        if (key->kind != OS_PRESS || r->list.state != LIST_READY)
            return true;
        if (r->prompt && key->code == OS_KEY_ENTER) {
            uint8_t enabled = !r->covers;
            r->save_failed = enabled && !os_save("covers", &enabled, 1);
            if (!r->save_failed)
                r->covers = enabled;
            if (!enabled) {
                os_forget("covers");
                os_play_album(NULL, NULL);
            }
            r->prompt = r->save_failed;
        } else if (key->code == OS_KEY_ESC || key->code == 'c' || key->code == 'C') {
            r->prompt = !r->prompt;
            r->save_failed = false;
        }
        r->look_at = 0;
        r->full = true;
        return true;
    }
    bool turns = key->code == OS_KEY_LEFT || key->code == OS_KEY_RIGHT;
    bool enter = key->code == OS_KEY_ENTER || key->code == ' ';
    if (!turns && !enter)
        return false;
    if (key->kind == OS_RELEASE || r->list.state != LIST_READY)
        return true;
    if (turns) {
        turn(r, key->code == OS_KEY_LEFT ? -1 : 1, now);
        return true;
    }
    if (key->kind != OS_PRESS)
        return true;
    look(r);
    int state = here(r) ? r->seen.state : OS_SILENT;
    if (state == OS_PAUSED)
        os_pause(false);
    else if (state == OS_STARTING || state == OS_PLAYING || state == OS_WAITING)
        os_pause(true);
    else
        play(r);
    r->notice = NOTICE_NONE;
    r->look_at = 0;
    return true;
}

static void label(gfx_surface_t *s, int y, const char *text, os_font_t font, uint8_t alpha)
{
    gfx_style_t style = {os_font(font), GFX_CENTER, 0, {0xffff, alpha}};
    gfx_text_ellipsis(s, GFX_W / 2, y, text, strlen(text), TEXT_W, &style);
}

/* No stations to show: what is wrong and where. */
static void message(radio_t *r, gfx_surface_t *s)
{
    const char *lang = os_language();
    bool empty = r->list.state == LIST_EMPTY;
    backdrop(s, &radio_grey, false, 0, GFX_ROWS);
    label(s, empty ? 52 : 62, text_in(lang, empty ? TEXT_NO_STATIONS : TEXT_UNREADABLE),
          OS_FONT_17_BOLD, 255);
    if (empty)
        label(s, 76, text_in(lang, TEXT_ADD_THEM), OS_FONT_14, SECONDARY);
    label(s, empty ? 94 : 82, RADIO_FILE, OS_FONT_14, SECONDARY);
}

static uint32_t sign(const char *line)
{
    uint32_t h = 0;
    while (*line)
        h = h * 31 + (uint8_t)*line++;
    return h;
}

static void dial(radio_t *r, gfx_surface_t *s, int32_t at, mark_t mark)
{
    int n = r->list.count;
    for (int d = 3; d >= 0; d--) {
        for (int side = d ? -1 : 1; side <= 1; side += 2) {
            int i = r->sel + side * d;
            if (n >= 5 || (i >= 0 && i < n))
                cover(r, s, (i % n + n) % n, side * d * 256 + at, !d && mark != MARK_NONE);
        }
    }
    if (mark != MARK_NONE) {
        gfx_icon_t icon = {mark == MARK_PLAY ? play_icon : wifi_icon};
        gfx_icon(s, &icon, GFX_FX(mark == MARK_PLAY ? 121 : 120), GFX_FX(DIAL_Y), GFX_FX(30),
                 (gfx_ink_t){0xffff, 255});
    }
}

/* When something under the dial can change by itself. */
static int64_t next(const radio_t *r)
{
    int64_t at = r->mine ? r->look_at : OS_NEVER;
    return r->tune_at && r->tune_at < at ? r->tune_at : at;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    radio_t *r = app;
    if (r->list.state == LIST_READING) {
        read_some(r);
        if (r->list.state == LIST_READING)
            return now;
        ready(r);
    }
    if (r->list.state != LIST_READY) {
        if (r->full)
            message(r, s);
        r->full = false;
        return OS_NEVER;
    }
    if (r->prompt) {
        const char *lang = os_language();
        backdrop(s, &radio_grey, false, 0, GFX_ROWS);
        label(s, 29, text_in(lang, TEXT_COVERS), OS_FONT_17_BOLD, 255);
        label(s, 57, text_in(lang, TEXT_ARTIST), OS_FONT_14, 255);
        label(s, 75, text_in(lang, TEXT_PROVIDER), OS_FONT_14, 255);
        text_t action = r->covers ? TEXT_DISABLE : TEXT_ENABLE;
        label(s, 111, text_in(lang, r->save_failed ? TEXT_SAVE_FAILED : action), OS_FONT_14,
              SECONDARY);
        return OS_NEVER;
    }
    if (r->tune_at && now >= r->tune_at)
        play(r);
    if (now >= r->look_at) {
        look(r);
        bool ready = r->covers && here(r) && r->seen.state == OS_PLAYING && r->seen.live &&
                     *r->seen.says && os_play_album(&r->seen, NULL);
        r->full |= ready != r->album;
        r->album = ready;
        r->look_at = now + LOOK_US;
    }

    char text[OS_SAYS_MAX + 1];
    mark_t mark;
    const char *line = status(r, text, sizeof text, &mark);
    uint32_t shown = sign(line);
    bool still = mark != MARK_NONE;
    int32_t at = offset(r, now);
    const backdrop_t *back = &radio_backdrops[r->list.stations[r->sel].look];
    bool whole = r->full || mark != r->mark, moves = at || r->moving;
    if (!whole && !moves && shown == r->shown)
        return next(r);
    if (whole)
        backdrop(s, back, still, 0, TEXT_TOP);
    else if (moves)
        backdrop(s, back, still, DIAL_Y - BIG / 2, DIAL_Y + BIG / 2);
    if (whole || moves)
        dial(r, s, at, mark);
    backdrop(s, back, still, TEXT_TOP, GFX_ROWS);
    label(s, NAME_Y, title_of(r, r->sel), OS_FONT_17_BOLD, 255);
    label(s, LINE_Y, line, OS_FONT_14, SECONDARY);
    r->shown = shown;
    r->mark = (uint8_t)mark;
    r->full = false;
    r->moving = at != 0;
    return at ? now : next(r);
}

const os_app_t app_radio = {SUMIOS_API, sizeof(radio_t), open, close, key, draw};
