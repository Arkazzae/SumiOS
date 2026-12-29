/* Two octaves on the keyboard of the Cardputer. os_notes plays them, and the picture has the hue of
 * each note, the name of the chord and the wave.
 *
 * A key first tells the system which notes are down. The picture comes after that and paints only
 * what differs from the last one: the keys, and the columns of the field whose colour is new. */
#include "../common/ui.h"
#include <math.h>

enum {
    KEYS = 24,
    LOWEST = 2, /* Octaves. */
    HIGHEST = 6,
    DARK = 0x1b1020,
    FIELD = 72,        /* The keyboard starts two rows below. */
    FADE = 380000,     /* The glow of a key that is up again, in microseconds. */
    PICTURE = 33333,   /* Between pictures. The device waits for each, so a key may wait for one. */
    WAVE_X = 126,      /* All that the wave may touch. */
    WAVE_Y = 19,
    WAVE_W = 106,
    WAVE_H = 42,
    LETTER_X = 12,     /* And the large letter. */
    LETTER_W = 45,
    VERSION = 1,
};

/* The keys in the order of the notes, from C. */
static const char letters[KEYS + 1] = "zsxdcvgbhnjmq2w3er5t6y7u";
static const unsigned hues[12] = {0xff6b5e, 0xff8551, 0xffa63d, 0xffc93a, 0xd9db3f, 0x93db57,
                                  0x4fd892, 0x33d3c9, 0x4cc2f5, 0x7fa9ff, 0xb596ff, 0xf184dc};
/* The place of a key among the seven white ones, or the white key a black one follows. */
static const uint8_t place[12] = {0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6};
enum { BLACK = 1 << 1 | 1 << 3 | 1 << 6 | 1 << 8 | 1 << 10 };

typedef struct {
    uint8_t version, octave, wave, hold;
} saved_t;

/* A note that sounds. It belongs to the key that started it, whatever the octave is now. */
typedef struct {
    uint8_t note, key;
    bool down;
} held_t;

/* All that the picture depends on. */
typedef struct {
    uint8_t glow[KEYS];     /* 255 for a key whose note sounds. */
    uint32_t keys;          /* A bit for each of those. */
    uint32_t moment;        /* Pictures since the first note, for the wave. */
    uint8_t root, chord;    /* CHORDS when the notes are no chord it knows. */
    uint16_t others;        /* And then the other notes, a bit for each of the twelve. */
    uint8_t base, wave, octave, hold;
    bool busy; /* The notes cannot play. */
} view_t;

typedef struct {
    saved_t is;
    bool ready, drawn;
    uint8_t count, base;    /* The base is the last root, the colour of the field at rest. */
    held_t held[OS_NOTES_MAX]; /* The oldest first. */
    int64_t since;          /* When the first of them began. */
    int64_t gone[KEYS];     /* When a note ended, 0 when its glow has faded. */
    view_t shown;
} synth_t;

/* --- Notes --- */

static int key_of(unsigned code)
{
    static const char shifted[] = "@#%^&", digits[] = "23567";
    if (code >= 'A' && code <= 'Z')
        code += 32;
    if (!code || code > 'z')
        return -1;
    const char *p = strchr(shifted, (int)code);
    p = strchr(letters, p ? digits[p - shifted] : (int)code);
    return p ? (int)(p - letters) : -1;
}

static uint32_t sounding(const synth_t *a)
{
    uint32_t keys = 0;
    for (int i = 0; i < a->count; i++)
        keys |= 1u << a->held[i].key;
    return keys;
}

static void drop(synth_t *a, int i)
{
    memmove(a->held + i, a->held + i + 1, (size_t)(--a->count - i) * sizeof *a->held);
}

static void play(synth_t *a)
{
    uint8_t notes[OS_NOTES_MAX];
    for (int i = 0; i < a->count; i++)
        notes[i] = a->held[i].note;
    a->ready = os_notes(notes, a->count, (os_wave_t)a->is.wave);
}

/* A note that is there already goes to the key that asks for it now. */
static void press(synth_t *a, int key)
{
    held_t h = {(uint8_t)(12 * (a->is.octave + 1) + key), (uint8_t)key, true};
    for (int i = 0; i < a->count; i++)
        if (a->held[i].note == h.note)
            drop(a, i--);
    if (a->count == OS_NOTES_MAX)
        drop(a, 0);
    a->held[a->count++] = h;
}

/* The key is up. Its note ends, or stays when notes are held. */
static bool release(synth_t *a, int key)
{
    bool ended = false;
    for (int i = 0; i < a->count; i++)
        if (a->held[i].key == key && a->held[i].down) {
            a->held[i].down = false;
            if (!a->is.hold) {
                drop(a, i--);
                ended = true;
            }
        }
    return ended;
}

static void let_go(synth_t *a)
{
    for (int i = 0; i < a->count; i++)
        if (!a->held[i].down)
            drop(a, i--);
}

/* --- Chords --- */

/* The steps above the root, a bit for each, in the order of the texts. */
static const uint16_t steps[] = {
    1 | 1 << 4 | 1 << 7,           1 | 1 << 3 | 1 << 7,           1 | 1 << 4 | 1 << 7 | 1 << 10,
    1 | 1 << 3 | 1 << 7 | 1 << 10, 1 | 1 << 4 | 1 << 7 | 1 << 11, 1 | 1 << 3 | 1 << 6,
    1 | 1 << 4 | 1 << 8,           1 | 1 << 5 | 1 << 7,           1 | 1 << 2 | 1 << 7,
    1 | 1 << 7,
};
static const text_t chord_texts[] = {TEXT_MAJOR, TEXT_MINOR, TEXT_SEVENTH, TEXT_MINOR_SEVENTH,
                                     TEXT_MAJOR_SEVENTH, TEXT_DIMINISHED, TEXT_AUGMENTED,
                                     TEXT_SUS4, TEXT_SUS2, TEXT_FIFTH};
enum { CHORDS = sizeof steps / sizeof *steps };

/* A chord is known from any of its notes. The lowest is the root if that gives one, or else the
 * next one up that does. */
static void name_chord(const synth_t *a, view_t *v)
{
    unsigned set = 0;
    v->chord = CHORDS;
    v->root = v->others = 0;
    for (int i = 0; i < a->count; i++)
        set |= 1u << a->held[i].note % 12;
    int low = 128;
    for (int last = -1, tries = 0; tries < a->count; tries++) {
        int note = 128;
        for (int i = 0; i < a->count; i++)
            if (a->held[i].note > last && a->held[i].note < note)
                note = a->held[i].note;
        last = note;
        if (note < low)
            low = note;
        int root = note % 12;
        unsigned above = (set >> root | set << (12 - root)) & 0xfff;
        for (int i = 0; i < CHORDS; i++)
            if (above == steps[i]) {
                v->root = (uint8_t)root;
                v->chord = (uint8_t)i;
                return;
            }
    }
    if (a->count) {
        v->root = (uint8_t)(low % 12);
        v->others = (uint16_t)(set & ~(1u << low % 12));
    }
}

/* --- The app --- */

static void open_app(void *app, int64_t now)
{
    (void)now;
    synth_t *a = app;
    saved_t s;
    a->is = (saved_t){VERSION, 4, OS_TRIANGLE, false};
    if (os_load("synth", &s, sizeof s) == sizeof s && s.version == VERSION && s.octave >= LOWEST &&
        s.octave <= HIGHEST && s.wave <= OS_SAW && s.hold <= 1)
        a->is = s;
    play(a); /* Without a note yet: it wakes the sound chip. */
}

static void close_app(void *app)
{
    synth_t *a = app;
    os_save("synth", &a->is, sizeof a->is);
}

static bool change(synth_t *a, const os_key_t *k)
{
    int key = key_of(k->code);
    if (k->kind == OS_RELEASE)
        return key >= 0 && release(a, key);
    if (k->kind != OS_PRESS)
        return false;
    if (key >= 0) {
        press(a, key);
        return true;
    }
    switch (k->code) {
    case OS_KEY_LEFT:
        a->is.octave -= a->is.octave > LOWEST;
        break;
    case OS_KEY_RIGHT:
        a->is.octave += a->is.octave < HIGHEST;
        break;
    case OS_KEY_UP:
    case OS_KEY_DOWN:
        a->is.wave = (uint8_t)step(a->is.wave, arrow(k->code), 4);
        return true;
    case ' ':
        a->is.hold = !a->is.hold;
        if (!a->is.hold)
            let_go(a);
        return true;
    }
    return false;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    synth_t *a = app;
    /* Fn with a key is for the system. A release always counts. */
    if (k->kind != OS_RELEASE && (k->code == OS_KEY_ESC || k->held & OS_FN))
        return false;
    if (!a->ready) {
        if (k->kind == OS_PRESS && k->code == OS_KEY_ENTER)
            play(a);
        return true;
    }
    uint32_t before = sounding(a);
    if (!change(a, k))
        return true;
    play(a); /* Before anything that takes time. */
    if (!a->ready)
        a->count = 0;
    uint32_t after = sounding(a);
    if (!before && after)
        a->since = now;
    for (int i = 0; i < KEYS; i++)
        if (after >> i & 1)
            a->gone[i] = 0;
        else if (before >> i & 1)
            a->gone[i] = now;
    if (k->kind == OS_PRESS && key_of(k->code) >= 0 && a->count) {
        view_t v;
        name_chord(a, &v);
        a->base = v.root;
    }
    return true;
}

/* --- The picture --- */

/* From one colour to the other, t = 255 for all of the second. */
static unsigned blend(unsigned from, unsigned to, unsigned t)
{
    unsigned out = 0;
    for (int shift = 0; shift < 24; shift += 8)
        out |= ((from >> shift & 255) * (255 - t) + (to >> shift & 255) * t + 127) / 255 << shift;
    return out;
}

static void keyboard(gfx_surface_t *s, const view_t *v, int x0, int x1, int y1)
{
    gfx_surface_clip(s, &(gfx_rect_t){(int16_t)x0, FIELD + 2, (int16_t)(x1 - x0),
                                      (int16_t)(y1 - FIELD - 2)});
    clear(s, DARK);
    for (int black = 0; black < 2; black++)
        for (int i = 0; i < KEYS; i++) {
            if ((BLACK >> i % 12 & 1) != black)
                continue;
            int x = 1 + 17 * (place[i % 12] + 7 * (i / 12)) + (black ? 10 : 0);
            if (x >= x1 || x + 16 <= x0)
                continue;
            unsigned glow = v->glow[i], hue = hues[i % 12];
            char cap[2] = {letters[i], 0};
            if (cap[0] >= 'a')
                cap[0] -= 32;
            if (black) {
                box(s, x, 60, 13, 47, 3.5, DARK);
                if (glow)
                    box(s, x + 1, 60, 11, 45, 3, blend(DARK, hue, glow));
                C(x + 7, 101, cap, CaptionB, glow > 127 ? DARK : WHITE);
            } else {
                box(s, x, 71, 16, glow ? 63 : 62, 4, blend(WHITE, hue, glow));
                fit(x + (17 - width(cap, CaptionB)) / 2, 128, cap, CaptionB,
                    glow > 127 ? DARK : 0x8a7f8e, 16);
            }
        }
    gfx_surface_clip(s, NULL);
}

/* The large letters of the Tuner: strokes in a cell of 52 x 60, here at 68 %. */
static void letter(gfx_surface_t *s, char ch)
{
    static const struct {
        char ch;
        const char *strokes;
    } all[] = {{'B', "0006 0060 6081 8182 8263 6303 6384 8485 8566 6606"},
               {'C', "8170 7010 1001 0105 0516 1676 7685"},
               {'D', "0006 0060 6081 8185 8566 6606"},
               {'E', "0006 0080 0373 0686"},
               {'F', "0006 0080 0373"},
               {'G', "8170 7010 1001 0105 0516 1676 7685 8583 8343"},
               {'H', "0006 8086 0383"}};
    const float k = 0.68f;
    if (ch == 'A') { /* Not on the grid of the others. */
        line(s, 16, 16 + 61 * k, 16 + 24 * k, 16, 7.5, DARK);
        line(s, 16 + 28 * k, 16, 16 + 52 * k, 16 + 61 * k, 7.5, DARK);
        line(s, 16 + 11 * k, 16 + 42 * k, 16 + 41 * k, 16 + 42 * k, 7.5, DARK);
        return;
    }
    for (size_t i = 0; i < sizeof all / sizeof *all; i++)
        for (const char *p = all[i].strokes; all[i].ch == ch && *p; p += p[4] ? 5 : 4)
            line(s, 16 + (p[0] - '0') * 6.5f * k, 16 + (p[1] - '0') * 10 * k,
                 16 + (p[2] - '0') * 6.5f * k, 16 + (p[3] - '0') * 10 * k, 7.5, DARK);
}

/* The name of one of the twelve notes: a letter, and up to two more. */
static void note_name(int note, char out[4])
{
    const char *p = T(NAMES);
    while (note--)
        p = strchr(p, ' ') + 1;
    size_t n = strcspn(p, " ");
    copy_text(out, 4, p);
    if (n < 3)
        out[n] = 0;
}

/* What stands behind the name of the root. */
static void chord_name(const view_t *v, char *line, size_t room)
{
    copy_text(line, room, v->chord < CHORDS ? text_in(os_language(), chord_texts[v->chord])
                          : v->others       ? " +"
                                            : "");
    for (int up = 1; up < 12 && v->others; up++) {
        int note = (v->root + up) % 12;
        size_t n = strlen(line);
        if (v->others >> note & 1 && n + 5 < room) {
            line[n] = ' ';
            note_name(note, line + n + 1);
        }
    }
}

static void title(gfx_surface_t *s, const view_t *v)
{
    if (v->busy) {
        fit(12, 40, T(ERROR), Medium, DARK, 126);
        fit(12, 58, T(RETRY), Small, DARK, 126);
        return;
    }
    if (!v->keys) {
        L(12, 40, T(PLAY), Title, DARK);
        L(12, 58, T(LETTERS), Small, DARK);
        return;
    }
    const int x = 60; /* Behind the letter. */
    char name[4], line[48];
    note_name(v->root, name);
    letter(s, name[0]);
    L(x - 1, 28, name + 1, Title, DARK);
    chord_name(v, line, sizeof line);
    int length = 0;
    for (const char *p = line; *p; p = next_char(p))
        length++;
    fit(line[0] == ' ' ? x - 3 : x, 58, line, length > 7 ? SmallB : Title, DARK, 62);
}

/* One turn of the sound at rest. The notes that sound, added up, while there are any: their heights
 * are those of the notes, but it goes by slowly enough to see. */
static float height(const view_t *v, float x)
{
    static const float pitch[12] = {1,        1.05946f, 1.12246f, 1.18921f, 1.25992f, 1.33484f,
                                    1.41421f, 1.49831f, 1.5874f,  1.68179f, 1.7818f,  1.88775f};
    float sum = 0;
    int count = 0;
    for (int i = 0; i < KEYS; i++) {
        if (v->keys ? !(v->keys >> i & 1) : i > 0)
            continue;
        float p = v->keys ? x / 34 * pitch[i % 12] * (1 + i / 12) +
                                v->moment * (PICTURE / 900000.f) * (1 + i / 9.f)
                          : x / 51;
        p -= floorf(p);
        sum += v->wave == OS_SINE       ? sinf(p * 6.2831853f)
               : v->wave == OS_TRIANGLE ? 1 - 4 * fabsf(p - 0.5f)
               : v->wave == OS_SQUARE   ? (p < 0.5f ? 0.72f : -0.72f)
                                        : 1.5f * p - 0.75f;
        count++;
    }
    sum /= sqrtf((float)count);
    return sum > 1.15f ? 1.15f : sum < -1.15f ? -1.15f : sum;
}

static void wave(gfx_surface_t *s, const view_t *v)
{
    gfx_point_t p[51];
    for (int i = 0; i < 51; i++) {
        float y = (v->hold ? 37 : 42) - (v->busy ? 0 : 14 * height(v, 2.f * i));
        p[i] = (gfx_point_t){GFX_FX(128 + 2 * i), (gfx_fx_t)(floorf(y * 2 + 0.5f) * 128)};
    }
    /* Without sound the line is short, for the words beside it. */
    int from = v->busy ? 11 : 0;
    gfx_polyline(s, p + from, 51 - from, GFX_FX(3), ink(DARK));
}

/* Each note takes its share of the field. One that ended gives it back as it fades. Fills in the
 * colour of every column. */
static void colours(const view_t *v, uint16_t out[GFX_W])
{
    unsigned sum = 0, done = 0;
    for (int i = 0; i < KEYS; i++)
        sum += v->glow[i];
    int x = 0;
    for (int i = 0; i < KEYS && sum; i++) {
        if (!v->glow[i])
            continue;
        uint16_t c = rgb(blend(hues[i % 12], WHITE, i < 12 ? 0 : 56));
        done += v->glow[i];
        for (int end = (int)(GFX_W * done / sum); x < end; x++)
            out[x] = c;
    }
    for (; x < GFX_W; x++)
        out[x] = rgb(hues[v->base]);
}

/* The field between two columns and two rows. */
static void band(gfx_surface_t *s, const view_t *v, const uint16_t *colour, int x0, int x1, int y0,
                 int y1)
{
    gfx_surface_clip(s, &(gfx_rect_t){(int16_t)x0, (int16_t)y0, (int16_t)(x1 - x0),
                                      (int16_t)(y1 - y0)});
    for (int x = x0, end; x < x1; x = end) {
        for (end = x + 1; end < x1 && colour[end] == colour[x]; end++)
            ;
        gfx_rect(s, x, y0, end - x, y1 - y0, (gfx_ink_t){colour[x], 255});
    }
    if (x1 > WAVE_X)
        wave(s, v);
    static const text_t waves[] = {TEXT_SINE, TEXT_TRIANGLE, TEXT_SQUARE, TEXT_SAW};
    char b[48];
    text_sound(os_language(), b, sizeof b, text_in(os_language(), waves[v->wave]), v->octave);
    R(230, 16, b, CaptionB, DARK);
    if (v->hold)
        R(230, 67, T(HOLD), CaptionB, DARK);
    if (x0 < WAVE_X)
        title(s, v);
    gfx_surface_clip(s, NULL);
}

/* Takes all of from..to into a run that has a part of it. */
static void whole(int *x, int *end, int from, int to)
{
    if (*x < to && *end > from) {
        *x = *x < from ? *x : from;
        *end = *end > to ? *end : to;
    }
}

/* Fills in the picture for now. False when nothing in it moves. */
static bool look(synth_t *a, view_t *v, int64_t now)
{
    memset(v, 0, sizeof *v);
    v->keys = sounding(a);
    int64_t pictures = (now - a->since) / PICTURE, at = a->since + pictures * PICTURE;
    bool moves = v->keys;
    for (int i = 0; i < KEYS; i++) {
        if (v->keys >> i & 1) {
            v->glow[i] = 255;
        } else if (a->gone[i]) {
            int64_t past = at - a->gone[i];
            v->glow[i] = past <= 0 ? 255 : past >= FADE ? 0 : (uint8_t)(255 - past * 255 / FADE);
            if (!v->glow[i])
                a->gone[i] = 0;
            moves |= v->glow[i];
        }
    }
    v->moment = v->keys ? (uint32_t)pictures : 0;
    name_chord(a, v);
    v->base = a->base;
    v->wave = a->is.wave;
    v->octave = a->is.octave;
    v->hold = a->is.hold;
    return moves;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    synth_t *a = app;
    view_t v, *old = &a->shown;
    uint16_t colour[GFX_W], before[GFX_W];
    if (!a->ready) {
        /* The instrument at rest: a flat wave, and keys that do not play. */
        v = (view_t){.busy = true,
                     .chord = CHORDS,
                     .wave = a->is.wave,
                     .octave = a->is.octave,
                     .hold = a->is.hold};
        colours(&v, colour);
        fill(s, 0, FIELD, GFX_W, 2, DARK);
        keyboard(s, &v, 0, GFX_W, GFX_H);
        gfx_rect(s, 0, FIELD + 2, GFX_W, GFX_ROWS - FIELD - 2, (gfx_ink_t){rgb(DARK), 150});
        band(s, &v, colour, 0, GFX_W, 0, FIELD);
        a->drawn = false;
        return OS_NEVER;
    }
    bool moves = look(a, &v, now);
    colours(&v, colour);
    if (!a->drawn) {
        fill(s, 0, FIELD, GFX_W, 2, DARK);
        keyboard(s, &v, 0, GFX_W, GFX_H);
    }
    for (int i = 0; i < KEYS && a->drawn; i++)
        if (v.glow[i] != old->glow[i]) {
            bool black = BLACK >> i % 12 & 1;
            int x = 1 + 17 * (place[i % 12] + 7 * (i / 12)) + (black ? 10 : 0);
            keyboard(s, &v, x, x + (black ? 13 : 16), black ? 107 : GFX_H);
        }
    if (!a->drawn || !v.keys != !old->keys || v.root != old->root || v.chord != old->chord ||
        v.others != old->others || v.wave != old->wave || v.octave != old->octave ||
        v.hold != old->hold) {
        band(s, &v, colour, 0, GFX_W, 0, FIELD);
    } else {
        /* Runs of columns with a new colour. Two that are close are one, as each costs the text.
         * No run ends within a line: cut there, its smooth edge could be a shade off. */
        bool turns = v.keys != old->keys || v.moment != old->moment;
        colours(old, before);
        for (int x = 0, end = 0; x < GFX_W; x++) {
            if (colour[x] == before[x])
                continue;
            for (int i = end = x + 1; i < GFX_W && i < end + 16; i++)
                if (colour[i] != before[i])
                    end = i + 1;
            if (v.keys)
                whole(&x, &end, LETTER_X, LETTER_X + LETTER_W);
            if (!turns)
                whole(&x, &end, WAVE_X, WAVE_X + WAVE_W);
            band(s, &v, colour, x, end, 0, FIELD);
            x = end - 1;
        }
        if (turns)
            band(s, &v, colour, WAVE_X, WAVE_X + WAVE_W, WAVE_Y, WAVE_Y + WAVE_H);
    }
    *old = v;
    a->drawn = true;
    return moves ? a->since + ((now - a->since) / PICTURE + 1) * PICTURE : OS_NEVER;
}

const os_app_t app_synth = {SUMIOS_API, sizeof(synth_t), open_app, close_app, key, draw};
