#include "../common/picker.h"

enum { ACCENT = 0xff9777, FPS = 15, AUDIO = OS_VOICE_RATE / FPS, W = 120, H = 68 };
typedef struct {
    uint16_t pixels[H][W];
    int16_t pcm[AUDIO];
} frame_t;
_Static_assert(sizeof(frame_t) == 17790, "SVI frame");
typedef struct {
    picker_t list;
    os_file_t *file;
    frame_t frame;
    int index, frames, sent;
    int64_t due, overlay;
    bool paused, muted, speaker, loaded;
} movie_t;

static void start(void *app, int64_t now)
{
    (void)now;
    movie_t *a = app;
    browse(&a->list, "/video", ".svi", NULL);
}
static void sound(movie_t *a, bool on)
{
    if (a->speaker)
        os_voice(OS_VOICE_OFF);
    a->speaker = on && !a->muted && os_voice(OS_SPEAKER);
}
static void finish(void *app)
{
    movie_t *a = app;
    stop_scan(&a->list);
    sound(a, false);
    if (a->file)
        os_close(a->file);
    a->file = NULL;
}
static void stop(movie_t *a, bool error)
{
    finish(a);
    a->list.failed = error;
}

static void play(movie_t *a, int64_t now)
{
    uint32_t size;
    char tag[4];
    a->file = pick_file(&a->list, &size);
    if (!a->file || size < 4 + sizeof(frame_t) || (size - 4) % sizeof(frame_t) ||
        os_read(a->file, tag, 4) != 4 || memcmp(tag, "SVI1", 4)) {
        stop(a, true);
        return;
    }
    a->frames = (size - 4) / sizeof(frame_t);
    a->index = 0;
    a->loaded = a->paused = false;
    a->due = now;
    a->overlay = now + 1200000;
    sound(a, true);
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    movie_t *a = app;
    if (!a->file) {
        if (pick_key(&a->list, k))
            return true;
        if (k->code != OS_KEY_ENTER)
            return false;
        if (a->list.count)
            play(a, now);
        return true;
    }
    if (k->kind == OS_RELEASE)
        return true;
    if (k->code == OS_KEY_ESC) {
        stop(a, false);
        return true;
    }
    if (arrow(k->code)) {
        int dest = a->index + arrow(k->code) * 5 * FPS;
        a->index = dest < 0 ? 0 : dest >= a->frames ? a->frames - 1 : dest;
        if (!os_seek(a->file, 4 + a->index * sizeof(frame_t))) {
            stop(a, true);
            return true;
        }
        a->loaded = false;
    } else if (k->kind == OS_PRESS && lower(k->code) == 'm')
        a->muted = !a->muted;
    else if (k->kind == OS_PRESS && (k->code == ' ' || k->code == OS_KEY_ENTER))
        a->paused = !a->paused;
    else
        return true;
    sound(a, !a->paused);
    a->sent = 0;
    a->due = now;
    a->overlay = now + 1200000;
    return true;
}

static void paint(movie_t *a, gfx_surface_t *s, int64_t now)
{
    uint16_t *dst = s->pixels;
    for (int y = 0; y < GFX_H; y++)
        for (int x = 0; x < W; x++) {
            uint16_t color = a->frame.pixels[y / 2][x];
            *dst++ = color;
            *dst++ = color;
        }
    gfx_surface_dirty(s, 0, GFX_W);
    if (!a->paused && now >= a->overlay)
        return;
    int pos = a->index / FPS, total = (a->frames + FPS - 1) / FPS;
    char time[40];
    snprintf(time, sizeof time, "%d:%02d / %d:%02d", pos / 60, pos % 60, total / 60, total % 60);
    fill(s, 0, 90, 240, 45, NIGHT);
    fill(s, 0, 90, 240 * (a->index + 1) / a->frames, 3, ACCENT);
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

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    movie_t *a = app;
    if (a->file) {
        if (a->loaded && !a->paused && now >= a->due && (a->sent == AUDIO || !a->speaker)) {
            a->loaded = false;
            if (++a->index == a->frames)
                stop(a, false);
        }
        if (a->file && !a->loaded) {
            if (os_read(a->file, &a->frame, sizeof a->frame) != sizeof a->frame)
                stop(a, true);
            else {
                a->loaded = true;
                a->sent = 0;
            }
        }
    }
    if (!a->file)
        return pick_draw(&a->list, s, now, T(TITLE), ACCENT, screen);
    paint(a, s, now);
    if (a->paused)
        return OS_NEVER;
    while (a->speaker && a->sent < AUDIO) {
        int n = AUDIO - a->sent;
        if (n > 512)
            n = 512;
        if (!os_replay(a->frame.pcm + a->sent, n))
            return now + 3000;
        a->sent += n;
    }
    if (a->due <= now) {
        a->due += 1000000 / FPS;
        if (a->due < now)
            a->due = now;
    }
    return a->due;
}
const os_app_t app_video = {SUMIOS_API, sizeof(movie_t), start, finish, key, draw};
