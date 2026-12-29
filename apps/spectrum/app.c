/* A sound analyser: bars, the wave or a waterfall. It looks at the last 93 ms of sound, twice in
 * that time. The sound stays in the app's memory, which close() clears. */
#include "../common/ui.h"
#include "sound.h"

enum {
    BACK = 0x160b33,
    LIGHT = 0xfff6d6,
    SCALE = 0xb9a5d8,
    AXIS = 0x0e0622, /* Under the bars. */
    ZERO = 0x3e1466, /* The middle of the wave. */
    GAP = 0x0a0418,
    HOP = POINTS / 2, /* New samples a picture. */
    HOP_US = 46440,
    LOST = 1000000, /* No sound for so long: is the microphone still ours? */
    HEAD = 27,      /* Rows. A peak at the very top starts right below. */
    BARS = 48,
    BASE = 121,
    TALL = 91,
    KNOTS = GFX_W / 2 + 1, /* The wave has one every two pixels. */
    MIDDLE = 78,
    COLUMNS = 107,
    ROWS = 45,
    DARK = 5, /* Columns between the newest sound and the oldest. */
    GAIN_MAX = 4,
    VERSION = 1,
};
typedef enum { VIEW_BARS, VIEW_WAVE, VIEW_FALL, VIEWS } view_t;
typedef struct {
    uint8_t version, view;
    int8_t gain; /* In steps of 6 dB. */
} saved_t;

typedef struct {
    saved_t is;
    bool mic, still, full;
    /* A ring. The next sample goes to `at`, the picture shows what ended at `shown`. */
    int16_t samples[POINTS];
    int at, have, fresh, shown;
    int64_t heard;
    float sines[SINES], work[POINTS];
    float bar_at[2 * BARS + 1], row_at[2 * ROWS + 1]; /* Places in `work`, two a band. */
    float bars[BARS], peaks[BARS], level, hz;
    uint8_t fall[COLUMNS][(ROWS + 1) / 2]; /* 4 bits each, the lowest frequency first. */
    int column;                            /* The next one to write. */
    uint16_t fall_ink[16], bar_ink[TALL + 1];
    /* What is on the screen. */
    char tone[32], side[32];
    int tone_end, side_start;
    uint8_t bar_on[BARS], peak_on[BARS], knots_on[KNOTS];
    uint16_t wave_on;
    int column_on;
    bool still_on;
} spectrum_t;

static float larger(float a, float b)
{
    return a > b ? a : b;
}

static float smaller(float a, float b)
{
    return a < b ? a : b;
}

static float limit(float v)
{
    return larger(0, smaller(1, v));
}

/* From silence at 0 to the loudest at 1. */
static uint16_t heat(float t)
{
    static const uint8_t stops[][3] = {{0x16, 0x0b, 0x33}, {0x3e, 0x14, 0x66}, {0x8c, 0x1d, 0x7f},
                                       {0xe0, 0x35, 0x5f}, {0xff, 0x7a, 0x33}, {0xff, 0xc9, 0x4a},
                                       {0xff, 0xf6, 0xd6}};
    enum { LAST = sizeof stops / sizeof *stops - 1 };
    t = limit(t) * LAST;
    int i = (int)t < LAST ? (int)t : LAST - 1;
    uint8_t c[3];
    for (int k = 0; k < 3; k++)
        c[k] = (uint8_t)(stops[i][k] + (stops[i + 1][k] - stops[i][k]) * (t - i) + 0.5f);
    return gfx_rgb(c[0], c[1], c[2]);
}

static void open_app(void *app, int64_t now)
{
    spectrum_t *a = app;
    if (os_load("settings", &a->is, sizeof a->is) != sizeof a->is || a->is.version != VERSION ||
        a->is.view >= VIEWS || a->is.gain < -GAIN_MAX || a->is.gain > GAIN_MAX)
        a->is = (saved_t){VERSION, VIEW_BARS, 0};
    make_sines(a->sines);
    /* 90 to 5400 Hz, every octave as wide as the next. A bar starts at its frequency, a row of the
     * waterfall has it in the middle. */
    const float low = 90.0f * POINTS / OS_VOICE_RATE, last = BINS - 1.001f;
    for (int i = 0; i <= 2 * BARS; i++)
        a->bar_at[i] = smaller(low * powf(60, 0.5f * i / (BARS - 1)), last);
    for (int i = 0; i <= 2 * ROWS; i++)
        a->row_at[i] = smaller(low * powf(60, 0.5f * (i - 1) / (ROWS - 1)), last);
    for (int i = 0; i < 16; i++)
        a->fall_ink[i] = heat(i / 15.0f);
    for (int i = 0; i <= TALL; i++)
        a->bar_ink[i] = heat(0.22f + 0.78f * i / TALL);
    a->heard = now;
    a->full = true;
    a->mic = os_voice(OS_MICROPHONE);
}

static void close_app(void *app)
{
    spectrum_t *a = app;
    os_voice(OS_VOICE_OFF);
    os_save("settings", &a->is, sizeof a->is);
    erase(a, sizeof *a);
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    spectrum_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    if (k->code == OS_KEY_ESC)
        return false;
    if (!a->mic) {
        if (k->code == OS_KEY_ENTER) {
            a->mic = os_voice(OS_MICROPHONE);
            a->heard = now;
            a->full = true;
        }
        return true;
    }
    if (k->code == OS_KEY_UP && a->is.gain < GAIN_MAX)
        a->is.gain++;
    if (k->code == OS_KEY_DOWN && a->is.gain > -GAIN_MAX)
        a->is.gain--;
    if (k->kind == OS_REPEAT)
        return true;
    if (k->code == OS_KEY_ENTER) {
        a->still = !a->still;
        a->heard = now;
    }
    if (k->code == OS_KEY_TAB) {
        a->is.view = (uint8_t)step(a->is.view, 1, VIEWS);
        a->full = true;
    }
    return true;
}

/* The size at a place between two frequencies. */
static float between(const spectrum_t *a, float place)
{
    int i = (int)place;
    return a->work[i] + (a->work[i + 1] - a->work[i]) * (place - i);
}

/* The largest from one place up to another. High bands hold many frequencies, and a tone that is
 * only one of them must show as well. Low bands may hold none. */
static float largest(const spectrum_t *a, float from, float to)
{
    float most = 0;
    for (int i = (int)ceilf(from); i < to; i++)
        most = larger(most, a->work[i]);
    return most;
}

/* 0 at -66 dB, 1 at -4 dB. */
static float loud(const spectrum_t *a, float size)
{
    return limit((20 * log10f(size + 1e-6f) + 66 + 6 * a->is.gain) / 62);
}

/* All three views go on, whichever is on the screen. */
static void measure(spectrum_t *a, int hops)
{
    a->shown = a->at;
    transform(a->samples, a->at, a->sines, a->work);
    a->hz = loudest(a->work);
    int top = 0;
    for (int i = 0; i < POINTS; i++)
        if (abs(a->samples[i]) > top)
            top = abs(a->samples[i]);
    a->level = top / 32768.0f;
    for (int i = 0; i < BARS; i++) {
        const float *at = a->bar_at + 2 * i;
        float size = larger(larger(between(a, at[0]), between(a, at[1])), largest(a, at[0], at[2]));
        float v = loud(a, size);
        a->bars[i] = larger(v, a->bars[i] - 0.075f * hops);
        a->peaks[i] = larger(a->bars[i], a->peaks[i] - 0.012f * hops);
    }
    uint8_t *column = a->fall[a->column];
    memset(column, 0, sizeof a->fall[0]);
    for (int i = 0; i < ROWS; i++) {
        const float *at = a->row_at + 2 * i;
        float size = larger(between(a, at[1]), largest(a, at[0], at[2]));
        column[i / 2] |= (uint8_t)(lroundf(loud(a, size) * 15) << i % 2 * 4);
    }
    a->column = step(a->column, 1, COLUMNS);
    if (hops > 1) {
        memcpy(a->fall[a->column], column, sizeof a->fall[0]);
        a->column = step(a->column, 1, COLUMNS);
    }
}

/* Takes what the microphone has heard. Returns when there is enough for the next picture. */
static int64_t listen(spectrum_t *a, int64_t now)
{
    int taken = 0;
    while (taken < POINTS) {
        int most = POINTS - a->at < HOP ? POINTS - a->at : HOP;
        int n = (int)os_record(a->samples + a->at, (size_t)most);
        a->at = (a->at + n) % POINTS;
        taken += n;
        if (n < most)
            break;
    }
    if (taken)
        a->heard = now;
    else if (now - a->heard >= LOST) {
        a->mic = os_voice(OS_MICROPHONE);
        a->heard = now;
    }
    a->fresh += taken;
    a->have = a->have + taken < POINTS ? a->have + taken : POINTS;
    if (a->have == POINTS && a->fresh >= HOP) {
        /* After a late picture the peaks and the waterfall catch up. */
        measure(a, a->fresh < 2 * HOP ? 1 : 2);
        a->fresh %= HOP;
    }
    int missing = a->fresh < HOP ? HOP - a->fresh : HOP;
    int64_t wait = (int64_t)missing * HOP_US / HOP;
    return now + (wait < 5000 ? 5000 : wait);
}

static void faint(gfx_surface_t *s, int x, int y, const char *t, os_font_t f, unsigned alpha,
                  gfx_align_t align)
{
    const gfx_style_t style = {os_font(f), align, 0, {rgb(LIGHT), (uint8_t)alpha}};
    gfx_text(s, x, y, t, strlen(t), &style);
}

static void draw_tone(gfx_surface_t *s, spectrum_t *a)
{
    char note[16] = "", text[sizeof a->tone];
    int hz = (int)lroundf(a->hz);
    if (hz) {
        int n = (int)lroundf(69 + 12 * log2f(a->hz / 440));
        static const char names[][3] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A"};
        const char *name = n % 12 == 11 ? T(B) : n % 12 == 10 ? T(A_SHARP) : names[n % 12];
        snprintf(note, sizeof note, "%s%d", name, n / 12 - 1);
    }
    snprintf(text, sizeof text, "%s %d", note, hz);
    if (!strcmp(text, a->tone))
        return;
    strcpy(a->tone, text);
    fill(s, 0, 0, a->tone_end, HEAD, BACK);
    if (hz) {
        int x = 11 + label(s, 11, 21, note, Title, LIGHT, GFX_LEFT, 60) + 8;
        snprintf(text, sizeof text, "%d %s", hz, T(HZ));
        a->tone_end = x + label(s, x, 21, text, Small, LIGHT, GFX_LEFT, 70) + 2;
    } else {
        faint(s, 11, 21, T(QUIET), Title, 153, GFX_LEFT);
        a->tone_end = 11 + width(T(QUIET), Title) + 2;
    }
}

static void draw_side(gfx_surface_t *s, spectrum_t *a)
{
    char text[sizeof a->side];
    int gain = a->is.gain;
    if (a->still)
        copy_text(text, sizeof text, T(FROZEN));
    else if (gain)
        snprintf(text, sizeof text, T(GAIN), gain < 0 ? "−" : "+", abs(gain) * 6);
    else
        copy_text(text, sizeof text,
                  a->is.view == VIEW_BARS   ? T(BARS)
                  : a->is.view == VIEW_WAVE ? T(WAVE)
                                            : T(WATERFALL));
    if (!strcmp(text, a->side))
        return;
    strcpy(a->side, text);
    fill(s, a->side_start, 0, GFX_W - a->side_start, HEAD, BACK);
    faint(s, 229, 20, text, Caption, 191, GFX_RIGHT);
    a->side_start = 229 - width(text, Caption) - 2;
}

static void draw_scale(gfx_surface_t *s)
{
    static const struct {
        uint8_t x;
        char text[4];
    } scale[] = {{12, "100"}, {61, "250"}, {101, "500"}, {141, "1k"}, {182, "2k"}, {228, "5k"}};
    fill(s, 0, BASE, GFX_W, GFX_H - BASE, AXIS);
    for (size_t i = 0; i < sizeof scale / sizeof *scale; i++)
        label(s, scale[i].x, 132, scale[i].text, Caption, SCALE, GFX_CENTER, 30);
}

/* Without the microphone the bars lie low and glow, like what is left of a fire. */
static void draw_busy(gfx_surface_t *s, const spectrum_t *a)
{
    static const uint8_t bars[BARS] = {9,  14, 12, 20, 27, 22, 34, 41, 33, 46, 52, 44,
                                       38, 47, 36, 28, 33, 24, 18, 26, 31, 22, 27, 37,
                                       43, 35, 28, 34, 25, 19, 23, 15, 20, 28, 24, 16,
                                       12, 18, 22, 14, 10, 13, 8,  11, 7,  9,  5,  6};
    clear(s, BACK);
    draw_scale(s);
    for (int i = 0; i < BARS; i++)
        for (int row = 0; row < bars[i]; row++)
            gfx_rect(s, 5 * i, BASE - 1 - row, 4, 1,
                     (gfx_ink_t){a->bar_ink[2 + row / 2], (uint8_t)(230 - 2 * row)});
    label(s, 11, 21, T(ERROR), Title, LIGHT, GFX_LEFT, 218);
    faint(s, 11, 41, T(RETRY), Small, 191, GFX_LEFT);
}

/* Only the rows by which a bar grew or shrank, and its peak. */
static void draw_bars(gfx_surface_t *s, spectrum_t *a)
{
    if (a->full) {
        draw_scale(s);
        memset(a->bar_on, 0, sizeof a->bar_on);
        memset(a->peak_on, 0, sizeof a->peak_on);
    }
    for (int i = 0; i < BARS; i++) {
        int x = 5 * i, was = a->bar_on[i], high = (int)lroundf(a->bars[i] * TALL);
        int peak_was = a->peak_on[i], peak = (int)lroundf(a->peaks[i] * TALL);
        if (peak != peak_was && peak_was > 3)
            fill(s, x, BASE - peak_was - 3, 4, 2, BACK);
        for (int row = was; row < high; row++)
            gfx_rect(s, x, BASE - 1 - row, 4, 1, (gfx_ink_t){a->bar_ink[row + 1], 255});
        if (high < was)
            fill(s, x, BASE - was, 4, was - high, BACK);
        if (peak > 3 && (peak != peak_was || high != was))
            gfx_rect(s, x, BASE - peak - 3, 4, 2, (gfx_ink_t){a->bar_ink[peak], 255});
        a->bar_on[i] = (uint8_t)high;
        a->peak_on[i] = (uint8_t)peak;
    }
}

/* From the newer half of the ring: new samples that wait for the next picture replace the older. */
static int sample(const spectrum_t *a, int i)
{
    return a->samples[(a->shown + POINTS / 2 + i) % POINTS];
}

static void draw_wave(gfx_surface_t *s, spectrum_t *a)
{
    enum { STRIP = 4, SHOWN = GFX_W * 3 / 4 + 2 };
    uint8_t y[KNOTS];
    /* The picture starts where the sound rises through zero, so that a tone stands still. */
    int start = 0;
    for (int i = 1; i < POINTS / 2 - SHOWN && !start; i++)
        if (sample(a, i - 1) < 0 && sample(a, i) >= 0)
            start = i;
    float tall = 72 / 32768.0f * powf(10, 0.3f * a->is.gain);
    for (int i = 0; i < KNOTS; i++) {
        int at = start + i * 3 / 2;
        float v = i % 2 ? (sample(a, at) + sample(a, at + 1)) / 2.0f : sample(a, at);
        y[i] = (uint8_t)lroundf(larger(30, smaller(130, MIDDLE - v * tall)));
    }
    uint16_t colour = heat(0.35f + 1.1f * a->level);
    if (a->full)
        fill(s, 0, MIDDLE, GFX_W, 1, ZERO);
    else if (colour == a->wave_on && !memcmp(y, a->knots_on, sizeof y))
        return;
    else
        for (int i = 0; i < KNOTS - 1; i++) {
            int top = GFX_H, bottom = 0;
            for (int k = i ? i - 1 : 0; k <= i + 2 && k < KNOTS; k++) {
                top = a->knots_on[k] < top ? a->knots_on[k] : top;
                bottom = a->knots_on[k] > bottom ? a->knots_on[k] : bottom;
            }
            fill(s, 2 * i, top - 2, 2, bottom - top + 4, BACK);
            if (top - 2 <= MIDDLE && MIDDLE < bottom + 2)
                fill(s, 2 * i, MIDDLE, 2, 1, ZERO);
        }
    /* In strips of 8 pixels: a line over the whole width is worked out again for every two rows. */
    for (int i = 0; i < KNOTS - 1; i += STRIP) {
        gfx_point_t p[STRIP + 3];
        int n = 0;
        for (int k = i ? i - 1 : 0; k <= i + STRIP + 1 && k < KNOTS; k++)
            p[n++] = (gfx_point_t){GFX_FX(2 * k), GFX_FX(y[k])};
        gfx_surface_clip(s, &(gfx_rect_t){(int16_t)(2 * i), 0, 2 * STRIP, GFX_H});
        gfx_polyline(s, p, n, GFX_FX(3.4), (gfx_ink_t){colour, 255});
    }
    gfx_surface_clip(s, NULL);
    memcpy(a->knots_on, y, sizeof y);
    a->wave_on = colour;
}

static int row_bottom(int row)
{
    int y = 138 - (14 * (row + 1) + 3) / 6; /* 105 pixels for ROWS rows. */
    return y < GFX_H ? y : GFX_H;
}

static void draw_column(gfx_surface_t *s, const spectrum_t *a, int column)
{
    column %= COLUMNS;
    if (!a->still && step(column, -a->column, COLUMNS) < DARK) {
        fill(s, 2 * column, 30, 2, GFX_H - 30, GAP);
        return;
    }
    const uint8_t *levels = a->fall[column];
    for (int row = 0, end; row < ROWS; row = end) {
        int level = levels[row / 2] >> row % 2 * 4 & 15;
        for (end = row + 1; end < ROWS && (levels[end / 2] >> end % 2 * 4 & 15) == level; end++) {}
        int top = end < ROWS ? row_bottom(end) : 30;
        gfx_ink_t colour = {a->fall_ink[level], 255};
        gfx_rect(s, 2 * column, top, 2, row_bottom(row) - top, colour);
    }
}

static void draw_fall(gfx_surface_t *s, spectrum_t *a)
{
    int newer = step(a->column, -a->column_on, COLUMNS);
    if (a->full) {
        for (int i = 0; i < COLUMNS; i++)
            draw_column(s, a, i);
        label(s, 217, 114, "250", Caption, SCALE, GFX_LEFT, 23);
        label(s, 217, 77, "1k", Caption, SCALE, GFX_LEFT, 23);
        label(s, 217, 42, "4k", Caption, SCALE, GFX_LEFT, 23);
    } else {
        for (int i = 0; i < newer; i++) {
            draw_column(s, a, a->column_on + i);
            draw_column(s, a, a->column_on + DARK + i);
        }
        if (a->still != a->still_on)
            for (int i = 0; i < DARK; i++)
                draw_column(s, a, a->column + i);
    }
    a->column_on = a->column;
    a->still_on = a->still;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    spectrum_t *a = app;
    int64_t next = OS_NEVER;
    if (a->mic && !a->still)
        next = listen(a, now);
    if (!a->mic) {
        draw_busy(s, a);
        return OS_NEVER;
    }
    if (a->full) {
        clear(s, BACK);
        a->tone[0] = a->side[0] = 0;
        a->tone_end = 0;
        a->side_start = GFX_W;
    }
    draw_tone(s, a);
    draw_side(s, a);
    if (a->is.view == VIEW_BARS)
        draw_bars(s, a);
    else if (a->is.view == VIEW_WAVE)
        draw_wave(s, a);
    else
        draw_fall(s, a);
    a->full = false;
    return next;
}

const os_app_t app_spectrum = {SUMIOS_API, sizeof(spectrum_t), open_app, close_app, key, draw};
