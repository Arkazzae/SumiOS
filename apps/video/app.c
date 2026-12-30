#include "../common/opened.h"
#include "jpeg.h"

enum { ACCENT = 0xff9777, SAMPLES = OS_VOICE_RATE / 15, SUB = 256, ROWS = 3 };
typedef struct {
    uint16_t pixels[68][120];
    int16_t pcm[SAMPLES];
} legacy_t;
_Static_assert(sizeof(legacy_t) == 17790, "SVI1 frame");

typedef struct {
    int fps, frames, index;
    uint32_t size, table, at;
    bool legacy;
} clip_t;

typedef struct {
    uint16_t pixels[THUMB_W * THUMB_H];
    int seconds, row;
    bool valid;
} preview_t;

typedef struct {
    picker_t list;
    char opened[OS_PATH_MAX + 1];
    preview_t preview[ROWS];
    os_file_t *file;
    clip_t clip;
    jpeg_t decoder;
    union {
        legacy_t old;
        struct {
            int16_t pcm[SAMPLES];
            uint8_t rest[JPEG_MAX + SUB];
        } packet;
    } frame;
    int samples, sent, bytes, captions;
    int64_t due, overlay, started, window;
    int shown, recent, tenths;
    bool paused, muted, speaker, loaded, repaint, stats, bench, result, hide_text;
} movie_t;
_Static_assert(sizeof(movie_t) <= OS_MEMORY_MAX, "ordinary Video app");

static void sound(movie_t *a, bool on)
{
    if (a->speaker)
        os_voice(OS_VOICE_OFF);
    a->speaker = on && !a->muted && !a->bench && os_voice(OS_SPEAKER);
}

typedef struct {
    char name[OS_NAME_MAX + 1];
    uint32_t size;
    int frame;
} resume_t;

/* Keep the old bookmark in /video. Elsewhere the full path distinguishes
 * clips with the same name, even when both files have the same size. */
typedef struct {
    char path[OS_PATH_MAX + 1];
    uint32_t size;
    int frame;
} outside_t;

static bool outside(const movie_t *a)
{
    return *a->opened && (strncmp(a->opened, "/video/", 7) || strchr(a->opened + 7, '/'));
}

static int last_frame(const movie_t *a)
{
    if (outside(a)) {
        outside_t last;
        if (os_load("outside", &last, sizeof last) == sizeof last && last.size == a->clip.size &&
            !last.path[OS_PATH_MAX] && !strcmp(last.path, a->opened))
            return last.frame;
    } else {
        resume_t last;
        if (os_load("position", &last, sizeof last) == sizeof last && last.size == a->clip.size &&
            !last.name[OS_NAME_MAX] && !strcmp(last.name, a->list.names[a->list.selected]))
            return last.frame;
    }
    return 0;
}

static void bookmark(movie_t *a, bool done)
{
    if (!a->file || a->bench)
        return;
    clip_t *c = &a->clip;
    if (outside(a)) {
        outside_t save = {.size = c->size, .frame = done ? 0 : c->index};
        copy_text(save.path, sizeof save.path, a->opened);
        os_save("outside", &save, sizeof save);
        return;
    }
    resume_t save = {.size = c->size, .frame = done ? 0 : c->index};
    copy_text(save.name, sizeof save.name, a->list.names[a->list.selected]);
    os_save("position", &save, sizeof save);
}

static void stop(movie_t *a, bool error)
{
    /* Closing the file replaces the error from the last read or seek. */
    if (error)
        a->list.no_card = os_error() == OS_NO_CARD;
    sound(a, false);
    if (a->file)
        os_close(a->file);
    a->file = NULL;
    a->list.failed = error;
    a->bench = a->result = false;
}

static void finish(void *app)
{
    movie_t *a = app;
    stop_scan(&a->list);
    bookmark(a, false);
    stop(a, false);
}

static bool header(os_file_t *f, clip_t *c, uint32_t size)
{
    char tag[4];
    *c = (clip_t){.size = size};
    if (!f || os_read(f, tag, 4) != 4)
        return false;
    if (!memcmp(tag, "SVI1", 4)) {
        if (size <= 4 || (size - 4) % sizeof(legacy_t))
            return false;
        c->legacy = true;
        c->fps = 15;
        c->frames = (size - 4) / sizeof(legacy_t);
        return true;
    }
    uint32_t h[3];
    if (memcmp(tag, "SVI2", 4) || os_read(f, h, sizeof h) != sizeof h || h[0] < 15 || h[0] > 60 ||
        !h[1] || h[2] < 16 || h[2] >= size || (size - h[2]) % 4 || h[1] != (size - h[2]) / 4 ||
        h[1] > (h[2] - 16) / (4 + 2 * (OS_VOICE_RATE / h[0])))
        return false;
    c->fps = h[0];
    c->frames = h[1];
    c->at = 16;
    c->table = h[2];
    return true;
}

static bool seek(os_file_t *f, clip_t *c, int index)
{
    c->index = index;
    if (c->legacy)
        return os_seek(f, 4 + index * sizeof(legacy_t));
    if (!os_seek(f, c->table + 4 * index) || os_read(f, &c->at, 4) != 4 || c->at < 16 ||
        c->at >= c->table)
        return false;
    return os_seek(f, c->at);
}

static bool read_frame(movie_t *a, os_file_t *f, clip_t *c)
{
    if (c->legacy) {
        a->samples = SAMPLES;
        a->captions = 0;
        return os_read(f, &a->frame.old, sizeof(legacy_t)) == sizeof(legacy_t);
    }
    uint16_t h[2];
    if (c->table - c->at < 4 || os_read(f, h, 4) != 4 || !h[0] || h[0] > JPEG_MAX || h[1] > SUB)
        return false;
    int part = c->index % c->fps;
    a->samples = (part + 1) * OS_VOICE_RATE / c->fps - part * OS_VOICE_RATE / c->fps;
    a->bytes = h[0];
    a->captions = h[1];
    size_t n = a->samples * 2 + h[0] + h[1];
    if (n > c->table - c->at - 4 || os_read(f, &a->frame.packet, n) != n)
        return false;
    c->at += 4 + n;
    return (c->index == c->frames - 1) == (c->at == c->table);
}

static const uint8_t *caption(const movie_t *a)
{
    return (const uint8_t *)&a->frame.packet + a->samples * 2;
}

static bool render(movie_t *a, const clip_t *c, uint16_t *out, bool thumb)
{
    if (!c->legacy)
        return video_jpeg(&a->decoder, caption(a) + a->captions, a->bytes, out, thumb);
    for (int y = 0; y < (thumb ? THUMB_H : HEIGHT); y++)
        for (int x = 0; x < (thumb ? THUMB_W : WIDTH); x++)
            *out++ = a->frame.old.pixels[thumb ? y * 3 : y / 2][thumb ? x * 3 : x / 2];
    return true;
}

static void reset_clock(movie_t *a, int64_t now)
{
    a->sent = a->shown = a->recent = a->tenths = 0;
    a->due = a->started = a->window = now;
    a->overlay = now + 1200000;
    a->repaint = true;
    sound(a, !a->paused);
}

static void play(movie_t *a, int64_t now, bool bench)
{
    uint32_t size = 0;
    a->list.failed = false;
    a->file = pick_source(&a->list, a->opened, &size);
    clip_t *c = &a->clip;
    if (!header(a->file, c, size)) {
        stop(a, true);
        return;
    }
    int frame = bench ? 0 : last_frame(a);
    if (frame > 0 && frame < c->frames && !seek(a->file, c, frame)) {
        stop(a, true);
        return;
    }
    a->loaded = a->paused = false;
    a->bench = bench;
    reset_clock(a, now);
}

static void start(void *app, int64_t now)
{
    movie_t *a = app;
    if (pick_opened(&a->list, a->opened))
        play(a, now, false);
    else
        browse(&a->list, "/video", ".svi", NULL);
}

static int rate(int frames, int64_t us)
{
    return us > 0 ? (int)((10000000LL * frames + us / 2) / us) : 0;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    movie_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    unsigned code = lower(k->code);
    if (*a->opened && code == OS_KEY_ESC)
        return false;
    if (!a->file) {
        if (code == 'r')
            memset(a->preview, 0, sizeof a->preview);
        if (*a->opened) {
            if (k->kind == OS_PRESS && (code == OS_KEY_ENTER || code == 'r' || code == 'b'))
                play(a, now, code == 'b');
            return true;
        }
        if (pick_key(&a->list, k))
            return true;
        if (k->code != OS_KEY_ENTER && code != 'b')
            return false;
        if (a->list.count && !a->list.failed && k->kind == OS_PRESS)
            play(a, now, code == 'b');
        return true;
    }
    if (k->code == OS_KEY_ESC || (a->result && k->code == OS_KEY_ENTER)) {
        bookmark(a, false);
        stop(a, false);
        return true;
    }
    if (a->bench) {
        if (code == 'b' && k->kind == OS_PRESS && a->shown && !a->result) {
            a->result = true;
            a->tenths = rate(a->shown, now - a->started);
            a->repaint = true;
        }
        return true;
    }
    clip_t *c = &a->clip;
    if (arrow(k->code) || code == '0') {
        int dest = code == '0' ? 0 : c->index + arrow(k->code) * 5 * c->fps;
        if (!seek(a->file, c, dest < 0 ? 0 : dest >= c->frames ? c->frames - 1 : dest)) {
            stop(a, true);
            return true;
        }
        a->loaded = false;
    } else if (k->kind == OS_PRESS && (code == 'f' || code == 's')) {
        if (code == 'f')
            a->stats = !a->stats;
        else
            a->hide_text = !a->hide_text;
        a->repaint = true;
        return true;
    } else if (k->kind == OS_PRESS && code == 'm')
        a->muted = !a->muted;
    else if (k->kind == OS_PRESS && (code == ' ' || k->code == OS_KEY_ENTER))
        a->paused = !a->paused;
    else
        return true;
    reset_clock(a, now);
    return true;
}

static void subtitles(movie_t *a, gfx_surface_t *s)
{
    char text[SUB + 1];
    memcpy(text, caption(a), a->captions);
    text[a->captions] = 0;
    char *other = strchr(text, '\n');
    if (other)
        *other++ = 0;
    int y = other ? 113 : 128;
    for (char *line = text; line; line = other, other = NULL) {
        int w = width(line, CaptionB);
        if (w > 216)
            w = 216;
        fill(s, (WIDTH - w) / 2 - 4, y - 11, w + 8, 15, NIGHT);
        C(120, y, line, CaptionB, WHITE);
        y += 15;
    }
}

static void overlay(movie_t *a, gfx_surface_t *s, int64_t now)
{
    clip_t *c = &a->clip;
    if (a->bench || a->stats) {
        char line[32];
        snprintf(line, sizeof line, "%d.%d FPS", a->tenths / 10, a->tenths % 10);
        if (a->result) {
            /* Restore the image behind the live counter. Timing has stopped. */
            render(a, c, s->pixels, false);
            gfx_surface_dirty(s, 0, GFX_W);
            box(s, 36, 31, 168, 73, 9, NIGHT);
            C(120, 50, c->legacy ? "120 x 68" : "240 x 135", CaptionB, SOFT);
            C(120, 73, line, Title, ACCENT);
            C(120, 93, T(RETURN), Caption, WHITE);
            return;
        }
        fill(s, 4, 4, 86, 18, NIGHT);
        L(9, 17, a->tenths ? line : "--.- FPS", Mono, ACCENT);
    }
    if (a->bench)
        return;
    if (!a->paused && a->captions && !a->hide_text) {
        subtitles(a, s);
        return;
    }
    if (!a->paused && now >= a->overlay)
        return;
    int pos = c->index / c->fps, total = (c->frames + c->fps - 1) / c->fps;
    char time[40];
    snprintf(time, sizeof time, "%d:%02d / %d:%02d", pos / 60, pos % 60, total / 60, total % 60);
    fill(s, 0, 90, 240, 45, NIGHT);
    fill(s, 0, 90, (uint32_t)(c->index + 1) * 240u / (unsigned)c->frames, 3, ACCENT);
    L(12, 110, time, Mono, WHITE);
    R(228, 110,
      a->muted || (!a->speaker && !a->paused) ? T(MUTE)
      : a->paused                             ? T(PAUSED)
                                              : "",
      CaptionB, ACCENT);
    C(120, 128, T(HINT), Caption, SOFT);
}

/* A screen with a test card, or with nothing but noise. */
static void screen(gfx_surface_t *s, bool broken)
{
    enum { X = 154, Y = 38, HIGH = 66, STRIPE = 15, CUT = 50 };
    static const unsigned bars[] = {0xfff1e4, 0xffd27a, ACCENT, 0xf0607a, 0xb8478f, 0x6148a8};
    static const unsigned strip[] = {0x6148a8, 0x35256b, 0xf0607a, 0x35256b, 0xffd27a, 0x35256b};
    box(s, X - 4, Y - 4, 120, HIGH + 8, 11, 0x34425f);
    if (broken) {
        box(s, X, Y, 110, HIGH, 7, 0x080b12);
        unsigned r = 7;
        for (int i = 0; i < 9; i++) {
            int y = Y + 9 + i * 6 + (i > 3) * 3;
            for (int x = X + 3; x < GFX_W;) {
                r = r * 1103515245u + 12345u;
                int w = 2 + (int)(r >> 16) % 11;
                if ((r >> 24) % 3)
                    fill(s, x, y, w, 2, (r >> 20) % 5 ? 0x55617a : ACCENT);
                x += w + 2;
            }
        }
        return;
    }
    box(s, X, Y, 110, HIGH, 7, strip[0]);
    box(s, X, Y, 110, CUT, 7, bars[0]);
    fill(s, X, Y + 20, STRIPE, CUT - 20, bars[0]);
    for (int i = 1; i < 6; i++) {
        fill(s, X + i * STRIPE, Y, STRIPE, CUT, bars[i]);
        fill(s, X + i * STRIPE, Y + CUT, STRIPE, HIGH - CUT, strip[i]);
    }
}

/* One SD preview per draw. The slots follow the rows as the list scrolls. */
static void thumbnail(movie_t *a, int index, preview_t *p)
{
    char path[OS_PATH_MAX + 1];
    if (*a->opened)
        copy_text(path, sizeof path, a->opened);
    else
        snprintf(path, sizeof path, "/video/%s", a->list.names[index]);
    p->row = index + 1;
    p->valid = false;
    os_entry_t e;
    if (!os_look(path, &e))
        return;
    os_file_t *f = os_open(path, OS_READ);
    if (!f)
        return;
    clip_t clip;
    if (header(f, &clip, e.size) && read_frame(a, f, &clip) && render(a, &clip, p->pixels, true)) {
        p->seconds = (clip.frames + clip.fps - 1) / clip.fps;
        p->valid = true;
    }
    os_close(f);
}

static int64_t library(movie_t *a, gfx_surface_t *s, int64_t now)
{
    picker_t *list = &a->list;
    if (list->scan || !list->count || list->failed || list->no_card) {
        int64_t next = pick_draw(list, s, now, T(TITLE), ACCENT, screen);
        if (!list->count || list->failed || list->no_card || list->scan)
            return next;
    }
    clear(s, NIGHT);
    L(12, 21, T(TITLE), Medium, WHITE);
    R(228, 20, T(BENCH), CaptionB, ACCENT);
    int first = first_row(list->selected, list->count, ROWS);
    bool read = false, waiting = false;
    for (int i = 0; i < ROWS && first + i < list->count; i++) {
        int index = first + i, y = 30 + i * 27;
        preview_t *p = &a->preview[index % ROWS];
        bool on = index == list->selected;
        if (p->row != index + 1) {
            if (!read) {
                thumbnail(a, index, p);
                read = true;
            } else
                waiting = true;
        }
        if (on)
            box(s, 7, y, 226, 26, 6, ACCENT);
        unsigned fg = on ? NIGHT : WHITE;
        if (p->row == index + 1 && p->valid) {
            for (int j = 0; j < THUMB_H; j++)
                memcpy((uint16_t *)s->pixels + (y + 1 + j) * WIDTH + 11, p->pixels + j * THUMB_W,
                       THUMB_W * 2);
            char length[24];
            snprintf(length, sizeof length, "%d:%02d", p->seconds / 60, p->seconds % 60);
            R(225, y + 18, length, CaptionB, on ? NIGHT : SOFT);
        } else {
            box(s, 11, y + 2, 40, 22, 3, 0x34425f);
            L(28, y + 17, p->row == index + 1 ? "!" : "...", CaptionB, WHITE);
        }
        fit(58, y + 18, list->names[index], SmallB, fg, 116);
    }
    L(12, 127, T(STATS), CaptionB, SOFT);
    R(228, 127, list->more ? T(MORE) : T(REFRESH), CaptionB, SOFT);
    return waiting ? now : OS_NEVER;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    movie_t *a = app;
    clip_t *c = &a->clip;
    if (!a->file)
        return library(a, s, now);
    if (a->result) {
        if (a->repaint) {
            overlay(a, s, now);
            a->repaint = false;
        }
        return OS_NEVER;
    }
    if (a->loaded && !a->paused && now >= a->due && (a->sent == a->samples || !a->speaker)) {
        if (c->index == c->frames - 1) {
            if (a->bench) {
                a->result = true;
                a->tenths = rate(a->shown, now - a->started);
                overlay(a, s, now);
                return OS_NEVER;
            }
            bookmark(a, true);
            stop(a, false);
            return library(a, s, now);
        }
        c->index++;
        a->loaded = false;
    }
    if (!a->loaded) {
        if (!read_frame(a, a->file, c))
            goto broken;
        a->loaded = a->repaint = true;
        a->sent = 0;
        if (now - a->window >= 1000000) {
            a->tenths = rate(a->recent, now - a->window);
            a->recent = 0;
            a->window = now;
        }
        a->shown++;
        a->recent++;
    }
    if (a->repaint) {
        if (a->captions && !valid_utf8((const char *)caption(a), a->captions))
            goto broken;
        if (!render(a, c, s->pixels, false))
            goto broken;
        gfx_surface_dirty(s, 0, GFX_W);
        overlay(a, s, now);
        a->repaint = false;
    }
    if (a->paused)
        return OS_NEVER;
    if (a->bench)
        return now;
    const int16_t *pcm = c->legacy ? a->frame.old.pcm : a->frame.packet.pcm;
    while (a->speaker && a->sent < a->samples) {
        int n = a->samples - a->sent;
        if (n > 512)
            n = 512;
        if (!os_replay(pcm + a->sent, n))
            return now + 3000;
        a->sent += n;
    }
    if (a->due <= now) {
        int phase = c->index % c->fps;
        a->due += (phase + 1) * 1000000 / c->fps - phase * 1000000 / c->fps;
        if (a->due < now)
            a->due = now;
    }
    return a->due;
broken:
    stop(a, true);
    return library(a, s, now);
}

const os_app_t app_video = {SUMIOS_API, sizeof(movie_t), start, finish, key, draw};
