/* A metronome. A dark column jumps through one field per beat of the bar, and a click sounds with
 * it, higher on one. Tab opens the settings with the bar and the accent. */
#include <stdio.h>
#include <string.h>

#include "cardos.h"
#include "text.h"

enum {
    SLOWEST = 20,
    FASTEST = 300,
    MINUTE = 60000000, /* Microseconds. */
    TAPS = 5,          /* The tempo is the average of the last four gaps. */
    TAP_GAP = 2000000, /* A longer gap starts over. */
    TYPED_WAIT = 2000000,
    HIGH = 1760,
    LOW = 880,
    CLICK_MS = 30,
    VERSION = 1,
};

/* The beats of each bar and what the settings show for it. */
static const uint8_t beats_of[] = {2, 3, 4, 6};
static const char *const bar_names[] = {"2/4", "3/4", "4/4", "6/8"};
enum { BARS = sizeof beats_of };

typedef struct {
    uint8_t version, bar, accent, settings;
    uint16_t bpm;
} saved_t;

typedef struct {
    saved_t is;
    bool playing, full;
    /* Beat `first` sounded at `origin`. The others follow from them and the tempo. */
    int64_t origin;
    int32_t first, beat; /* The beat on the screen, or -1. */
    int64_t taps[TAPS];
    uint8_t tapped, repeats;
    char typed[4];
    int64_t typed_at;
} metronome_t;

/* The usual Italian markings, by the lowest tempo each one starts at. */
static const struct {
    uint16_t from;
    const char *name;
} markings[] = {
    {200, "Prestissimo"}, {176, "Presto"}, {156, "Vivace"},    {120, "Allegro"},
    {108, "Moderato"},    {76, "Andante"}, {66, "Adagio"},     {60, "Larghetto"},
    {40, "Largo"},        {25, "Grave"},   {0, "Larghissimo"},
};

static const char *marking(int bpm)
{
    size_t i = 0;
    while (bpm < markings[i].from)
        i++;
    return markings[i].name;
}

static int clamp(int bpm)
{
    return bpm < SLOWEST ? SLOWEST : bpm > FASTEST ? FASTEST : bpm;
}

/* Rounded up, so that a beat is due exactly when beat_at() reaches it. */
static int64_t beat_time(const metronome_t *m, int32_t n)
{
    return m->origin + ((int64_t)(n - m->first) * MINUTE + m->is.bpm - 1) / m->is.bpm;
}

static int32_t beat_at(const metronome_t *m, int64_t now)
{
    return m->first + (int32_t)((now - m->origin) * m->is.bpm / MINUTE);
}

/* While playing, the beat that sounded last keeps its time and the next one follows at the new
 * tempo, or at once when that is already past. `now` can be a little before the last picture, which
 * was drawn for the moment it would be seen. */
static void set_tempo(metronome_t *m, int bpm, int64_t now)
{
    bpm = clamp(bpm);
    if (m->playing) {
        int32_t n = beat_at(m, now);
        if (n < m->beat)
            n = m->beat;
        int64_t last = beat_time(m, n), gap = MINUTE / bpm;
        m->origin = last > now - gap ? last : now - gap;
        m->first = n;
    }
    m->is.bpm = (uint16_t)bpm;
    m->full = true;
}

static void tap(metronome_t *m, int64_t now)
{
    /* Two keys at the same moment are one tap. */
    if (m->tapped && now <= m->taps[m->tapped - 1])
        return;
    if (m->tapped && now - m->taps[m->tapped - 1] > TAP_GAP)
        m->tapped = 0;
    if (m->tapped == TAPS) {
        memmove(m->taps, m->taps + 1, sizeof m->taps - sizeof *m->taps);
        m->tapped--;
    }
    m->taps[m->tapped++] = now;
    if (m->tapped > 1) {
        int64_t span = now - m->taps[0];
        set_tempo(m, (int)(((int64_t)MINUTE * (m->tapped - 1) + span / 2) / span), now);
    }
}

static int typed_value(const metronome_t *m)
{
    int v = 0;
    for (const char *c = m->typed; *c; c++)
        v = v * 10 + (*c - '0');
    return v;
}

static void finish_typing(metronome_t *m, int64_t now)
{
    if (m->typed[0])
        set_tempo(m, typed_value(m), now);
    m->typed[0] = 0;
    m->full = true;
}

static void type_digit(metronome_t *m, char digit, int64_t now)
{
    size_t n = strlen(m->typed);
    m->typed[n] = digit;
    m->typed[n + 1] = 0;
    m->typed_at = now;
    m->full = true;
    /* Done when no further digit can make a tempo. */
    if (n + 1 == sizeof m->typed - 1 || typed_value(m) * 10 > FASTEST)
        finish_typing(m, now);
}

static void start_stop(metronome_t *m, int64_t now)
{
    m->playing = !m->playing;
    m->origin = now;
    m->first = 0;
    m->beat = -1;
    m->full = true;
}

/* Up and Down by one, faster while held. Left and Right by five. */
static bool change_tempo(metronome_t *m, const os_key_t *key, int64_t now)
{
    int bpm = m->is.bpm;
    m->repeats = key->kind == OS_PRESS ? 0 : m->repeats + (m->repeats < UINT8_MAX);
    int step = m->repeats < 10 ? 1 : 5;
    switch (key->code) {
    case OS_KEY_UP:
        set_tempo(m, bpm + step, now);
        return true;
    case OS_KEY_DOWN:
        set_tempo(m, bpm - step, now);
        return true;
    case OS_KEY_RIGHT:
        set_tempo(m, bpm + 5, now);
        return true;
    case OS_KEY_LEFT:
        set_tempo(m, bpm - 5, now);
        return true;
    }
    return false;
}

static bool typing_key(metronome_t *m, unsigned code, int64_t now)
{
    if (code == OS_KEY_ENTER) {
        finish_typing(m, now);
    } else if (code == OS_KEY_ESC) {
        m->typed[0] = 0;
    } else if (code == OS_KEY_BACKSPACE) {
        m->typed[strlen(m->typed) - 1] = 0;
    } else if (code >= '0' && code <= '9') {
        type_digit(m, (char)code, now);
    } else {
        finish_typing(m, now);
        return false;
    }
    m->full = true;
    return true;
}

static bool main_key(metronome_t *m, const os_key_t *key, int64_t now)
{
    unsigned code = key->code;
    if (m->typed[0] && typing_key(m, code, now))
        return true;
    if (code == ' ' || code == OS_KEY_ENTER)
        start_stop(m, now);
    else if (code >= '1' && code <= '9')
        type_digit(m, (char)code, now);
    else
        return code != OS_KEY_ESC && code != OS_KEY_BACKSPACE && change_tempo(m, key, now);
    return true;
}

static bool settings_key(metronome_t *m, const os_key_t *key, int64_t now)
{
    unsigned code = key->code;
    if (code == ' ') {
        tap(m, now);
    } else if (code == OS_KEY_ENTER) {
        m->is.accent = !m->is.accent;
    } else if (code == OS_KEY_LEFT && m->is.bar > 0) {
        m->is.bar--;
    } else if (code == OS_KEY_RIGHT && m->is.bar < BARS - 1) {
        m->is.bar++;
    } else if (code == OS_KEY_ESC) {
        m->is.settings = false;
    } else {
        return code != OS_KEY_LEFT && code != OS_KEY_RIGHT && change_tempo(m, key, now);
    }
    m->full = true;
    return true;
}

static void open(void *app, int64_t now)
{
    metronome_t *m = app;
    (void)now;
    saved_t s;
    if (os_load("settings", &s, sizeof s) == sizeof s && s.version == VERSION && s.bar < BARS &&
        s.accent <= 1 && s.settings <= 1 && s.bpm >= SLOWEST && s.bpm <= FASTEST)
        m->is = s;
    else
        m->is = (saved_t){VERSION, 2, 1, 0, 96};
    m->beat = -1;
    m->full = true;
}

static void close(void *app)
{
    metronome_t *m = app;
    os_save("settings", &m->is, sizeof m->is);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    metronome_t *m = app;
    if (key->kind == OS_RELEASE)
        return true;
    /* Only the arrows repeat. A held Space must not start and stop. */
    if (key->kind == OS_REPEAT && key->code < OS_KEY_UP)
        return true;
    if (key->code == OS_KEY_TAB) {
        finish_typing(m, now);
        m->is.settings = !m->is.settings;
        m->full = true;
        return true;
    }
    if (key->code == 't' || key->code == 'T') {
        m->typed[0] = 0;
        m->full = true;
        tap(m, now);
        return true;
    }
    return m->is.settings ? settings_key(m, key, now) : main_key(m, key, now);
}

static void label(gfx_surface_t *s, int x, int y, const char *text, int width, os_font_t font,
                  gfx_align_t align, uint16_t colour)
{
    gfx_style_t style = {os_font(font), align, 0, {colour, 255}};
    gfx_text_ellipsis(s, x, y, text, strlen(text), width, &style);
}

static int text_width(const char *text, os_font_t font)
{
    return gfx_text_width(os_font(font), text, strlen(text), 0);
}

static void face(gfx_surface_t *s, const metronome_t *m, uint16_t back, uint16_t ink)
{
    const char *language = os_language();
    char number[8];
    if (m->typed[0])
        memcpy(number, m->typed, sizeof m->typed);
    else
        snprintf(number, sizeof number, "%d", m->is.bpm);
    const char *bar = bar_names[m->is.bar];
    text_t foot = m->typed[0] ? TEXT_ENTER_SETS : m->playing ? TEXT_SPACE_STOPS : TEXT_SPACE_STARTS;

    gfx_clear(s, back);
    /* While typing, the name of the tempo Enter would set. */
    int bpm = m->typed[0] ? clamp(typed_value(m)) : m->is.bpm;
    label(s, 12, 25, marking(bpm), 160, OS_FONT_15_BOLD, GFX_LEFT, ink);
    label(s, 228, 25, bar, 48, OS_FONT_15_BOLD, GFX_RIGHT, ink);
    gfx_number_style_t style = {GFX_FX(92), GFX_CENTER, true, {ink, 255}};
    gfx_number(s, GFX_FX(120), GFX_FX(97), number, &style);
    label(s, 12, 125, text_in(language, foot), 216, OS_FONT_12, GFX_LEFT, ink);
}

/* One field of the bar, with or without the column. */
static void field(gfx_surface_t *s, const metronome_t *m, int beat, bool column)
{
    const uint16_t lilac = gfx_rgb(0xCD, 0xB6, 0xFF), ink = gfx_rgb(0x1F, 0x10, 0x38);
    const uint16_t violet = gfx_rgb(0x5A, 0x2B, 0xC8), white = 0xFFFF;
    int beats = beats_of[m->is.bar], x = GFX_W * beat / beats;
    gfx_surface_clip(
        s, &(gfx_rect_t){(int16_t)x, 0, (int16_t)(GFX_W * (beat + 1) / beats - x), GFX_ROWS});
    bool one = beat == 0 && m->is.accent;
    if (!column)
        face(s, m, lilac, ink);
    else
        face(s, m, one ? ink : violet, one ? lilac : white);
    gfx_surface_clip(s, NULL);
}

static void draw_main(gfx_surface_t *s, const metronome_t *m, int32_t was)
{
    const uint16_t lilac = gfx_rgb(0xCD, 0xB6, 0xFF), ink = gfx_rgb(0x1F, 0x10, 0x38);
    int beats = beats_of[m->is.bar];
    if (m->full)
        face(s, m, lilac, ink);
    else if (was >= 0)
        field(s, m, was % beats, false);
    if (m->playing && m->beat >= 0)
        field(s, m, m->beat % beats, true);
}

static void draw_settings(gfx_surface_t *s, const metronome_t *m)
{
    const uint16_t lilac = gfx_rgb(0xCD, 0xB6, 0xFF), ink = gfx_rgb(0x1F, 0x10, 0x38);
    const uint16_t tile = gfx_rgb(0xB6, 0xA0, 0xE5);
    const char *language = os_language();
    char tempo[48];
    text_per_minute(language, tempo, sizeof tempo, m->is.bpm);
    int right = text_width(tempo, OS_FONT_14);

    gfx_clear(s, lilac);
    label(s, 12, 25, marking(m->is.bpm), 208 - right, OS_FONT_15_BOLD, GFX_LEFT, ink);
    label(s, 228, 25, tempo, 216, OS_FONT_14, GFX_RIGHT, ink);
    for (int i = 0; i < BARS; i++) {
        int x = 12 + 55 * i;
        bool on = i == m->is.bar;
        gfx_round(s, &(gfx_round_t){GFX_FX(x), GFX_FX(40), GFX_FX(51), GFX_FX(40), GFX_FX(10)},
                  (gfx_ink_t){on ? ink : tile, 255});
        label(s, x + 25, 66, bar_names[i], 51, OS_FONT_19_BOLD, GFX_CENTER, on ? lilac : ink);
    }
    label(s, 12, 104, text_in(language, TEXT_ACCENT), 174, OS_FONT_15_BOLD, GFX_LEFT, ink);
    bool on = m->is.accent;
    gfx_round(s, &(gfx_round_t){GFX_FX(194), GFX_FX(90), GFX_FX(34), GFX_FX(20), GFX_FX(10)},
              (gfx_ink_t){on ? ink : tile, 255});
    gfx_circle(s, GFX_FX(on ? 218 : 204), GFX_FX(100), GFX_FX(7),
               (gfx_ink_t){on ? lilac : ink, 255});
    label(s, 12, 125, text_in(language, TEXT_TAP), 216, OS_FONT_12, GFX_LEFT, ink);
}

/* The click starts when draw() runs, which can be up to a frame after the beat. */
static void click(const metronome_t *m, int32_t beat)
{
    bool one = beat % beats_of[m->is.bar] == 0 && m->is.accent;
    os_tone(one ? HIGH : LOW, CLICK_MS);
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    metronome_t *m = app;
    if (m->typed[0] && now >= m->typed_at + TYPED_WAIT)
        finish_typing(m, now);
    int32_t was = m->beat;
    int64_t next = OS_NEVER;
    if (m->playing) {
        int32_t beat = beat_at(m, now);
        if (beat != m->beat) {
            m->beat = beat;
            click(m, beat);
        }
        next = beat_time(m, beat + 1);
    }
    if (m->is.settings) {
        if (m->full)
            draw_settings(s, m);
    } else if (m->full || was != m->beat) {
        draw_main(s, m, was);
    }
    m->full = false;
    if (m->typed[0] && m->typed_at + TYPED_WAIT < next)
        next = m->typed_at + TYPED_WAIT;
    return next;
}

const os_app_t app_metronome = {CARDOS_API, sizeof(metronome_t), open, close, key, draw};
