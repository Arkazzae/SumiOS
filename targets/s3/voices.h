/* The sound of os_notes: eight voices at 44.1 kHz in one signal. Pure and all in integers, so that
 * a computer computes the same samples as the device and the tests compare them one by one.
 *
 * voices_t is everything the sound depends on. A copy of it from the start of a block gives that
 * block again, sample by sample. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum {
    VOICES = 8,
    NOTE_RUN = 32,        /* Levels go in straight lines this many samples long. */
    NOTE_FULL = 1 << 23,  /* The level of a note that is down. */
    NOTE_ATTACK = NOTE_FULL / 12 + 1, /* A run: 8.7 ms from silence to full. */
    NOTE_CUT = NOTE_FULL / 8, /* A run: from full to silence within a block. */
    NOTE_FADE = 6,        /* In a run a fading note loses 1/64 of its level, */
    NOTE_END = 10700,     /* and this, so that it is silent after 120 ms. */
    NOTE_ROOM = NOTE_FULL / 16, /* See voices_fill. */
    NOTE_SHARE = 2,       /* So many notes are as loud as one alone. More share the scale. */
    NOTE_LESS = 5,        /* In a run the divisor grows by 1/32, 0.4 dB a millisecond. */
};

typedef struct {
    uint32_t phase;      /* A whole turn is 2^32. */
    uint32_t level : 24; /* Up to NOTE_FULL. A voice at 0 that is not down is free. */
    uint32_t note : 7, down : 1;
} note_t;

typedef struct {
    note_t v[VOICES];
    uint32_t from : 2, wave : 2; /* os_wave_t. The next block goes from one to the other. */
    uint32_t cut : 1;            /* Notes that are not down end within a block. */
    uint32_t divisor : 27;       /* What the sum of the voices is divided by, see voices_fill. */
} voices_t;

/* How far a note turns in a sample. The table has the notes 120 to 131, with 440 Hz as note 69, and
 * an octave lower is half of it. */
static inline uint32_t note_step(unsigned note)
{
    static const uint32_t top[12] = {
        815363807,  863847862,  915214929,  969636441,  1027294024, 1088380105,
        1153098554, 1221665363, 1294309365, 1371273005, 1452813141, 1539201906,
    };
    return top[note % 12] >> (10 - note / 12);
}

static inline bool voices_sound(const voices_t *s)
{
    for (unsigned i = 0; i < VOICES; ++i)
        if (s->v[i].level || s->v[i].down)
            return true;
    return false;
}

/* The notes that are down from the next sample on, each once and at most eight. A note that fades
 * rises again from where it is. A new one takes a free voice, or else the quietest that fades: it
 * goes on from that one's phase and level at its own pitch, so the signal has no step. */
static inline void voices_set(voices_t *s, const uint8_t *notes, unsigned count, unsigned wave)
{
    uint32_t want[4] = {0};
    for (unsigned i = 0; i < count; ++i)
        want[notes[i] >> 5 & 3] |= 1u << (notes[i] & 31);
    s->wave = wave & 3;
    s->cut = 0;
    for (unsigned i = 0; i < VOICES; ++i)
        if (!(want[s->v[i].note >> 5] >> (s->v[i].note & 31) & 1))
            s->v[i].down = 0;
    /* From the lowest up, so that the order of the list makes no difference. */
    for (unsigned note = 0; note < 128; ++note) {
        if (!(want[note >> 5] >> (note & 31) & 1))
            continue;
        note_t *best = NULL;
        for (unsigned i = 0; i < VOICES; ++i) {
            note_t *v = s->v + i;
            if (v->note == note && (v->down || v->level)) {
                best = v;
                break;
            }
            if (!v->down && (!best || v->level < best->level))
                best = v;
        }
        if (!best->level && !best->down)
            best->phase = 0;
        best->note = note & 127;
        best->down = 1;
    }
}

/* The upper half of a product: one instruction on this chip. */
static inline int32_t note_mul(int32_t a, int32_t b)
{
    return (int32_t)((int64_t)a * b >> 32);
}

/* 1 - near / step in Q15, for a place in the wave that is `near` away, less than a step. */
static inline int32_t note_near(uint32_t near, uint32_t inverse)
{
    return 32768 - (int32_t)((uint64_t)near * inverse >> 32);
}

/* A sample between -2^31 and 2^31. Jumps and corners have endless harmonics, which fold back as
 * other tones. So the two samples around a jump follow a parabola (polyBLEP) and those around a
 * corner a cubic, its integral. `turn` is a step, and two of them make the window in which that
 * matters: in square and triangle, with two places in a turn, both count half turns. */
static inline __attribute__((always_inline)) int32_t note_wave(unsigned wave, uint32_t p,
                                                                uint32_t turn, uint32_t window,
                                                                uint32_t inverse, uint32_t corner)
{
    uint32_t v, x = wave == 3 ? p : 2 * p;
    int32_t z, t;
    if (wave == 0) {
        /* A quarter turn is z (1.57031 - z^2 (0.64310 - 0.07270 z^2)), 80 dB clean and below 1. */
        z = (int32_t)p;
        z = (int32_t)(2 * (uint32_t)(z ^ z >> 31) + 0x80000000u);
        t = note_mul(z, z);
        return note_mul(z, 843055198 - note_mul(t, 1381047924 - note_mul(t, 624450947))) * 8;
    }
    bool soft = __builtin_expect(x + turn < window, 0);
    if (wave == 1) {
        z = (int32_t)p;
        v = 2 * (uint32_t)(z ^ z >> 31) + 0x80000000u;
        if (soft) {
            t = note_near(x < turn ? x : -x, inverse);
            uint32_t c = 2 * (uint32_t)((uint64_t)(uint32_t)((t * t >> 15) * t) * corner >> 32);
            v += p + turn / 2 < turn ? c : -c;
        }
        return (int32_t)v;
    }
    if (wave == 2) {
        v = 0x7fffffff;
        if (soft) {
            t = x < turn ? note_near(x, inverse) : 0;
            v -= 2 * (uint32_t)(t * t);
            t = -x < turn ? note_near(-x, inverse) : 0;
            v -= 2 * (uint32_t)(t * t);
        }
        return (int32_t)v ^ (int32_t)~p >> 31;
    }
    v = p + 0x80000000u;
    if (soft) {
        t = note_near(x < turn ? x : -x, inverse);
        v += x < turn ? 2 * (uint32_t)(t * t) : -(2 * (uint32_t)(t * t));
    }
    return (int32_t)v;
}

static inline __attribute__((always_inline)) void note_line(unsigned wave, uint32_t p,
                                                             uint32_t step, int32_t level,
                                                             int32_t change, int32_t *mix)
{
    uint32_t turn = wave == 3 ? step : 2 * step, inverse = UINT32_MAX / (turn >> 15);
    uint32_t window = turn >> 31 ? UINT32_MAX : 2 * turn;
    uint32_t corner = (uint32_t)((uint64_t)step * 2863311531u >> 31); /* 4/3 of it. */
    /* All four go up through 0 at phase 0, so a note starts there and two waves blend in step. The
     * formulas have the lowest point there, and the jump of the saw. */
    p += wave == 3 ? 0x80000000u : wave == 2 ? 0 : 0x40000000u;
    for (int32_t *end = mix + NOTE_RUN; mix < end; ++mix) {
        level += change;
        *mix += note_mul(note_wave(wave, p, turn, window, inverse, corner), level);
        p += step;
    }
}

/* One run of one voice in one wave, its level going from one value to the other. The peaks differ
 * so that the four sound about equally loud: their A-weighted levels meet over the notes 36 to 107. */
static inline void note_run(unsigned wave, uint32_t p, uint32_t step, int32_t from, int32_t to,
                             int32_t *mix)
{
    static const uint16_t peak[4] = {27853, 32767, 14746, 22938};
    from = (from >> 8) * peak[wave] >> 7;
    int32_t change = (((to >> 8) * peak[wave] >> 7) - from) / NOTE_RUN;
    switch (wave) {
    case 0: note_line(0, p, step, from, change, mix); break;
    case 1: note_line(1, p, step, from, change, mix); break;
    case 2: note_line(2, p, step, from, change, mix); break;
    default: note_line(3, p, step, from, change, mix); break;
    }
}

/* How loud a voice is at a level: x^2 (3 - 2x), which starts and ends flat. Straight lines between
 * the runs are close enough to it. */
static inline int32_t note_loud(uint32_t level)
{
    uint32_t x = level >> 8;
    return (int32_t)((uint64_t)(x * x) * (3 * 32768 - 2 * x) >> 22);
}

/* `count` samples, a power of two of runs. A change of the wave blends over all of them.
 *
 * The sum of the voices is divided by the divisor, which is never less than the sum of their
 * loudness and a little room. A voice never passes its loudness, and both go in straight lines
 * between the ends of a run, so no sample passes the full scale, whatever the notes do. The
 * divisor grows slowly to the number of notes, but at least NOTE_SHARE: a note that joins must not
 * push down the others at once, which is heard as a click. It shrinks as notes fade. One note or
 * each of two reach 16/33 of the scale, eight together 128/129. */
static inline void voices_fill(voices_t *s, int16_t *out, unsigned count)
{
    for (unsigned at = 0; at < count; at += NOTE_RUN) {
        int32_t mix[NOTE_RUN] = {0}, first = 0, sum = 0, notes = 0;
        for (unsigned k = 0; k < VOICES; ++k) {
            note_t *v = s->v + k;
            int32_t level = v->level;
            if (!level && !v->down)
                continue;
            int32_t a = note_loud(v->level);
            if (v->down) {
                level += NOTE_ATTACK;
                level = level < NOTE_FULL ? level : NOTE_FULL;
            } else {
                level -= s->cut ? NOTE_CUT : (level >> NOTE_FADE) + NOTE_END;
                level = level > 0 ? level : 0;
            }
            v->level = (uint32_t)level & 0xffffff;
            int32_t b = note_loud(v->level);
            uint32_t step = note_step(v->note);
            if (s->from != s->wave) {
                int32_t x = a / (int)count * (int)at, y = b / (int)count * (int)(at + NOTE_RUN);
                note_run(s->from, v->phase, step, a - x, b - y, mix);
                note_run(s->wave, v->phase, step, x, y, mix);
            } else {
                note_run(s->wave, v->phase, step, a, b, mix);
            }
            v->phase += step * NOTE_RUN;
            first += a;
            sum += b;
            notes += v->down ? NOTE_FULL : b;
        }
        int32_t want = (notes > NOTE_SHARE * NOTE_FULL ? notes : NOTE_SHARE * NOTE_FULL) + NOTE_ROOM;
        int32_t before = (int32_t)s->divisor, after;
        if (!first) /* Out of silence there is nothing to push down. */
            before = want;
        after = before + (before >> NOTE_LESS);
        if (after > want)
            after = want;
        if (after < sum + NOTE_ROOM)
            after = sum + NOTE_ROOM;
        s->divisor = (uint32_t)after & 0x7ffffff;
        int32_t change = (after - before) / NOTE_RUN, gain = (1 << 30) / (before >> 8);
        for (unsigned i = 0; i < NOTE_RUN; ++i) {
            if (change) {
                before += change;
                gain = (1 << 30) / (before >> 8);
            }
            out[at + i] = (int16_t)((mix[i] >> 7) * gain >> 15);
        }
    }
    s->from = s->wave;
}
