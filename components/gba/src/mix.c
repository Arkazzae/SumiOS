/* The inner loops of the games' own sound mixers, in C. A game works out its sound in
 * ARM code in IWRAM whether anybody hears it or not, and most of them do it with one
 * of the few loops below: a third of a frame and more. A loop is known by a hash of
 * its code, taken again at every entry, so code that has changed is no longer known.
 * Such a loop leaves registers, flags, memory and clocks as the interpreter does. It
 * stops in front of whatever is not plain: an event, a page that is not linked, the
 * end of a sample. The interpreter goes on from there. */
#include "internal.h"
#ifndef GBA_RAN
#define GBA_RAN(rounds)
#define GBA_OFF false
#endif
/* One frame for all of them would leave each too few registers. */
#define ALONE __attribute__((noinline))
typedef const int8_t __attribute__((may_alias)) sound_t;
typedef int16_t __attribute__((may_alias)) wave_t;
enum { STEREO = 0x630, HIGH = 0xff00ffff }; /* the other side lies that far on */
/* What an instruction costs in IWRAM, with its fetch. */
enum { ONE = 1, MUL = 3, TAKEN = 3, LOAD = 3, SAVE = 2 };

/* The page of a sample when a load would find it at once, or NULL. */
static sound_t *linked(const gba_t *g, uint32_t a)
{
    if (a >> 24 == 3)
        return (sound_t *)g->iwram + (a & 32767 & ~INSIDE);
    const gba_link_t *l = &g->link[0][(a >> PAGE_BITS) & (GBA_LINKS - 1)];
    return l->tag == a >> PAGE_BITS ? (sound_t *)(l->base + (a & ~INSIDE)) : NULL;
}
/* How far a loop may go. Its jumps back count for the watch over loops that wait, see
 * cpu.c: `stop` is what is left of the rounds when the next jump would begin one. While
 * a watch is on, stores keep its log. */
typedef struct {
    unsigned rounds, stop;
    int least; /* clocks that have to be left for a round */
} way_t;
static void budget(const gba_t *g, way_t *w, unsigned rounds)
{
    w->rounds = rounds;
    w->stop = !g->loop.watch && rounds >= g->loop.left ? rounds - (g->loop.left - 1) : 0;
}
/* Whether the watch began at a jump of this loop. */
static bool own(const gba_t *g, const uint8_t *loop, unsigned bytes)
{
    return g->loop.pc - g->code_offset - (uint32_t)(uintptr_t)loop < bytes;
}
/* False when the watch could find one of the rounds to be the one it began with. It
 * cannot when it began at another jump or when this run is past that round already:
 * `ahead` says that it is not. A watch also ends after a time, and the interpreter gets
 * the last rounds before that. */
static bool plan(const gba_t *g, way_t *w, unsigned rounds, int left, int most, bool same,
                 bool ahead)
{
    const gba_loop_t *l = &g->loop;
    budget(g, w, rounds);
    w->least = most;
    if (!l->watch)
        return true;
    /* Let round_trip see the first return that can end this watch.
     * A jump elsewhere cannot revisit the watched branch here. */
    unsigned window = same ? GBA_REVISIT : GBA_ROUND;
    int late = (int)(g->limit - l->cycles) - (int)window;
    if (g->limit - left - l->cycles > window || (same && ahead))
        return false;
    if (late > 0)
        w->least += late;
    return true;
}
static ALONE void logged(gba_t *g, const void *at, uint32_t v, unsigned width)
{
    gba_store(g, 0x03000000u + (uint32_t)((const uint8_t *)at - g->iwram), v, width);
}
/* One voice into a buffer of two sides, four samples to a word, which r5 counts in its
 * upper bits. With a change of pitch a sample lies between two of the voice: some games
 * have the position in lr and a spare number in r9, others the other way round. Without
 * one, `place` is 0 and each sample of the voice is taken as it is. */
static ALONE mixed_t voice(gba_t *g, const uint8_t *loop, unsigned bytes, mixed_t m,
                           unsigned place)
{
    gba_cpu_t *c = &g->cpu;
    const gba_loop_t *watch = &g->loop;
    uint32_t *r = c->r, at = r[5], position = r[place], step = r[4], low = r[0], slope = r[1];
    uint32_t a = r[6], b = r[7], first = r[10], second = r[11], wet = 0, count = r[2];
    unsigned todo = r[8], off = at & 32767, in = r[3] & INSIDE, on = 0;
    uint32_t span = (uint32_t)(loop - g->iwram);
    sound_t *from = linked(g, r[3]);
    if ((at & 0x3f000003) != 0x03000000 || todo - 1 >= STEREO || !from ||
        off + STEREO + todo + 4 > 32768 ||
        (off < span + bytes + 8 && span < off + STEREO + todo + 4))
        return m;
    /* The clocks of a sample, of a step in the voice and of a word that is full. */
    enum {
        SAMPLE = 3 * MUL + 8 * ONE + 2 * TAKEN,
        SIMPLE = 2 * MUL + 6 * ONE + TAKEN,
        STEP = 6 * ONE,
        WORD = 2 * SAVE + ONE + 2 * LOAD + ONE,
        LAST = 2 * LOAD + 2
    };
    int left = m.left, get = 1 + g->wait[0][0][(r[3] >> 24) & 15];
    unsigned n = ((todo + 3) & ~3u) - (at >> 30);
    way_t way;
    if (!plan(g, &way, n, left, place ? SAMPLE + STEP + 2 * get + WORD : SIMPLE + get + WORD,
              own(g, loop, bytes),
              watch->r[8] < todo || (watch->r[8] == todo && watch->r[5] >> 30 > at >> 30)))
        return m;
    word_t *out = (word_t *)(g->iwram + off);
    unsigned rounds = n;
    while (n != way.stop && left > way.least) {
        if (place) {
            uint32_t next = position + step;
            unsigned skip = next >> 23;
            if (skip && ((int32_t)count <= (int32_t)skip || in + skip >= GBA_PAGE))
                break;
            on = skip;
            wet = low + (uint32_t)((int32_t)(position * slope) >> 23);
            position = next & ~0x3f800000u;
            left -= SAMPLE;
            if (skip) {
                in += skip;
                count -= skip;
                low += slope;
                if (skip != 1) {
                    low = (uint32_t)from[in - 1];
                    left -= get;
                }
                slope = (uint32_t)from[in] - low;
                left -= STEP + get;
            }
        } else {
            if (in == GBA_PAGE)
                break;
            wet = (uint32_t)from[in++];
            left -= SIMPLE + get;
        }
        a = (first * wet & HIGH) + rotate(a, 8);
        b = (second * wet & HIGH) + rotate(b, 8);
        if (!(--n & 3)) {
            left -= WORD;
            if (UNLIKELY(watch->watch)) {
                logged(g, out + STEREO / 4, b, 4);
                logged(g, out, a, 4);
                if (!watch->watch)
                    budget(g, &way, n + 1);
            }
            out[STEREO / 4] = b;
            *out++ = a;
            if (!n) {
                left += LAST;
                break;
            }
            a = *out;
            b = out[STEREO / 4];
        }
    }
    if (n == rounds)
        return m;
    GBA_RAN(rounds - n);
    if (place) {
        r[0] = low;
        r[1] = slope;
        r[2] = count;
        r[12] = second * wet & HIGH;
        r[place] = position;
        r[9 + 14 - place] = on ? on - 1 : 0;
    } else {
        r[0] = wet;
        r[1] = second * wet & HIGH;
    }
    r[3] += in - (r[3] & INSIDE);
    r[6] = a;
    r[7] = b;
    unsigned moved = (uint32_t)((uint8_t *)out - g->iwram) - off;
    r[8] = todo - moved;
    r[5] = ((at & 0x3fffffff) + moved) | -n << 30;
    if (n & 3)
        gba_added(c, r[5] - (1u << 30), 1u << 30);
    else
        gba_taken(c, r[8] + 4, 4);
    if (!watch->watch)
        g->loop.left -= way.rounds - n - !n;
    return (mixed_t){left, n ? m.ip : loop + bytes};
}

/* The echo: both sides of a sample now and of one a picture ago, added up and made
 * quieter, go to both sides. */
static ALONE mixed_t echo(gba_t *g, const uint8_t *loop, unsigned bytes, mixed_t m)
{
    const gba_loop_t *watch = &g->loop;
    uint32_t *r = g->cpu.r, sum = 0, v = 0, factor = r[3];
    unsigned n = r[4], rounds = n, near = r[5] & 32767, far = (r[5] + r[6]) & 32767,
             old = r[7] & 32767, older = (r[7] + r[6]) & 32767;
    unsigned span = (unsigned)(loop - g->iwram), room = 32768 - n;
    if (n - 1 >= 32767 || (r[5] & r[7] & (r[5] + r[6]) & (r[7] + r[6])) >> 24 != 3 ||
        (r[5] | r[7] | (r[5] + r[6]) | (r[7] + r[6])) >> 24 != 3 || near > room || far > room ||
        old > room || older > room || (near < span + bytes + 8 && span < near + n) ||
        (far < span + bytes + 8 && span < far + n))
        return m;
    enum { ROUND = 4 * LOAD + 7 * ONE + MUL + 2 * SAVE + TAKEN };
    way_t way;
    int left = m.left;
    if (!plan(g, &way, n, left, ROUND, own(g, loop, bytes), watch->r[4] < n))
        return m;
    uint8_t *out = g->iwram + near;
    int to_far = (int)(far - near), to_old = (int)(old - near), to_older = (int)(older - near);
    while (n != way.stop && left > way.least) {
        sum = factor * (uint32_t)((int8_t)out[to_far] + (int8_t)out[0] + (int8_t)out[to_older] +
                                  (int8_t)out[to_old]);
        v = (uint32_t)((int32_t)sum >> 9);
        v += v >> 7 & 1;
        left -= ROUND;
        n--;
        if (UNLIKELY(watch->watch)) {
            logged(g, out + to_far, v, 1);
            logged(g, out, v, 1);
            if (!watch->watch)
                budget(g, &way, n + 1);
        }
        out[to_far] = v;
        *out++ = v;
        if (!n) {
            left += TAKEN - ONE;
            break;
        }
    }
    if (n == rounds)
        return m;
    GBA_RAN(rounds - n);
    r[0] = v;
    r[1] = sum;
    r[4] = n;
    r[5] += rounds - n;
    r[7] += rounds - n;
    gba_taken(&g->cpu, n + 1, 1);
    if (!watch->watch)
        g->loop.left -= way.rounds - n - !n;
    return (mixed_t){left, n ? m.ip : loop + bytes};
}

/* The other family of mixers adds up in two buffers of 16 bits, one for each side. Its
 * loops write out one or a few samples in a row, up to a pointer that ends them. */
static inline void put(gba_t *g, wave_t *at, uint32_t v)
{
    if (UNLIKELY(g->loop.watch))
        logged(g, at, v, 2);
    *at = v;
}
/* Whether bytes from an address of r lie in IWRAM, apart from the loop. */
static bool plain_ram(const gba_t *g, uint32_t a, uint32_t size, const uint8_t *loop,
                      unsigned bytes)
{
    unsigned at = a & 32767, span = (unsigned)(loop - g->iwram);
    return a >> 24 == 3 && size <= 32768 - at && (at >= span + bytes + 8 || span >= at + size);
}
/* The rounds are over or have to stop: what all loops with a pointer to compare do. */
static mixed_t leave(gba_t *g, const way_t *way, unsigned n, int left, uint32_t at, uint32_t end,
                     const uint8_t *next)
{
    gba_taken(&g->cpu, at, end);
    if (!g->loop.watch)
        g->loop.left -= way->rounds - n - !n;
    return (mixed_t){left, next};
}
/* A voice into both buffers, `many` samples in a round. Games multiply and add at once
 * or take the upper bits of the product, for which r9 is there. */
static ALONE mixed_t both(gba_t *g, const uint8_t *loop, unsigned bytes, mixed_t m,
                          unsigned many, bool upper)
{
    const gba_loop_t *watch = &g->loop;
    uint32_t *r = g->cpu.r, position = r[4], step = r[5], v = 0, wet = 0, part = r[9];
    uint32_t size = r[3] - r[1], n = (size + 2 * many - 1) / (2 * many), rounds = n;
    size = n * 2 * many;
    if (r[3] - r[1] > 32768 || !n || step >> 16 || ((r[1] | r[2]) & 1) ||
        !plain_ram(g, r[1], size, loop, bytes) || !plain_ram(g, r[2], size, loop, bytes))
        return m;
    enum { SAMPLE = 3 * ONE + 2 * (MUL + LOAD + SAVE), END = ONE + TAKEN };
    uint32_t page = ~0u;
    sound_t *from = NULL;
    way_t way;
    int left = m.left, more = upper ? 2 : 0, get = 1 + g->wait[0][0][(r[0] >> 24) & 15];
    int round = (int)many * (SAMPLE + more + get) + END;
    if (!plan(g, &way, n, left, round, own(g, loop, bytes), watch->r[1] > r[1]))
        return m;
    wave_t *one = (wave_t *)(g->iwram + (r[1] & 32767)),
           *two = (wave_t *)(g->iwram + (r[2] & 32767));
    while (n != way.stop && left > way.least) {
        uint32_t a = r[0] + (position >> 8), last = r[0] + ((position + (many - 1) * step) >> 8);
        if (a >> PAGE_BITS != page) {
            from = linked(g, a);
            if (!from || (a ^ r[0]) >> 24)
                break;
            page = a >> PAGE_BITS;
        }
        if (last >> PAGE_BITS != page)
            break;
        bool watched = watch->watch;
        for (unsigned i = many; i; i--) {
            wet = (uint32_t)from[(r[0] + (position >> 8)) & INSIDE];
            part = r[6] * wet;
            put(g, one, v = (uint32_t)*one + (upper ? (uint32_t)((int32_t)part >> 8) : part));
            one++;
            part = r[7] * wet;
            put(g, two, v = (uint32_t)*two + (upper ? (uint32_t)((int32_t)part >> 8) : part));
            two++;
            position += step;
        }
        left -= round;
        n--;
        if (UNLIKELY(watched) && !watch->watch)
            budget(g, &way, n + 1);
        if (!n) {
            left += TAKEN - ONE;
            break;
        }
    }
    if (n == rounds)
        return m;
    GBA_RAN(rounds - n);
    r[1] += (rounds - n) * 2 * many;
    r[2] += (rounds - n) * 2 * many;
    r[4] = position;
    r[8] = wet;
    if (upper)
        r[9] = part;
    r[12] = v;
    return leave(g, &way, n, left, r[1], r[3], n ? m.ip : loop + bytes);
}
/* Eight samples of 16 bits a round to 8 bits, with what is too loud cut off. Some games
 * divide by 128 before that. */
static ALONE mixed_t clip(gba_t *g, const uint8_t *loop, unsigned bytes, mixed_t m,
                          bool divide)
{
    const gba_loop_t *watch = &g->loop;
    uint32_t *r = g->cpu.r, v = 0, high = 0, size = r[2] - r[0], n = size / 16, rounds = n;
    if (size - 1 >= 32768 || (size & 15) || (r[0] & 1) || r[0] >> 24 != 3 ||
        (r[0] & 32767) + size > 32768 || !plain_ram(g, r[1], size / 2, loop, bytes))
        return m;
    way_t way;
    int left = m.left, round = 8 * (LOAD + 3 * ONE + SAVE + (divide ? 3 * ONE : 0)) + ONE + TAKEN;
    if (!plan(g, &way, n, left, round, own(g, loop, bytes), watch->r[1] > r[1]))
        return m;
    const wave_t *from = (const wave_t *)(g->iwram + (r[0] & 32767));
    uint8_t *out = g->iwram + (r[1] & 32767);
    while (n != way.stop && left > way.least) {
        bool watched = watch->watch;
        for (unsigned i = 8; i; i--) {
            int32_t wave = *from++;
            if (divide)
                wave = (wave < 0 ? wave + 127 : wave) >> 7;
            v = (uint32_t)wave;
            high = v & r[5];
            if (high && high != r[5])
                v = r[4] + (v >> 31);
            if (UNLIKELY(watch->watch))
                logged(g, out, v, 1);
            *out++ = v;
        }
        left -= round;
        n--;
        if (UNLIKELY(watched) && !watch->watch)
            budget(g, &way, n + 1);
        if (!n) {
            left += TAKEN - ONE;
            break;
        }
    }
    if (n == rounds)
        return m;
    GBA_RAN(rounds - n);
    r[0] += (rounds - n) * 16;
    r[1] += (rounds - n) * 8;
    r[3] = v;
    r[12] = high;
    return leave(g, &way, n, left, r[0], r[2], n ? m.ip : loop + bytes);
}
/* The second buffer is added to the first and then made quieter, eight samples a round. */
static ALONE mixed_t fold(gba_t *g, const uint8_t *loop, unsigned bytes, mixed_t m)
{
    const gba_loop_t *watch = &g->loop;
    uint32_t *r = g->cpu.r, sum = 0, v = 0, size = r[2] - r[0], n = (size + 15) / 16, rounds = n;
    if (size - 1 >= 32768 || ((r[0] | r[1]) & 1) || r[3] - 1 >= 31 ||
        !plain_ram(g, r[0], n * 16, loop, bytes) || !plain_ram(g, r[1], n * 16, loop, bytes))
        return m;
    enum { ROUND = 8 * (2 * LOAD + 3 * ONE + 2 * SAVE) + ONE + TAKEN };
    way_t way;
    int left = m.left;
    if (!plan(g, &way, n, left, ROUND, own(g, loop, bytes), watch->r[1] > r[1]))
        return m;
    wave_t *one = (wave_t *)(g->iwram + (r[0] & 32767)),
           *two = (wave_t *)(g->iwram + (r[1] & 32767));
    while (n != way.stop && left > way.least) {
        bool watched = watch->watch;
        for (unsigned i = 8; i; i--) {
            v = (uint32_t)*two;
            sum = (uint32_t)*one + v;
            put(g, one++, sum);
            v = (uint32_t)((int32_t)(v + r[4]) >> r[3]);
            put(g, two++, v);
        }
        left -= ROUND;
        n--;
        if (UNLIKELY(watched) && !watch->watch)
            budget(g, &way, n + 1);
        if (!n) {
            left += TAKEN - ONE;
            break;
        }
    }
    if (n == rounds)
        return m;
    GBA_RAN(rounds - n);
    r[0] += (rounds - n) * 16;
    r[1] += (rounds - n) * 16;
    r[5] = sum;
    r[12] = v;
    return leave(g, &way, n, left, r[0], r[2], n ? m.ip : loop + bytes);
}

/* Four packed multiply-accumulates between an LDM and an STM. The
 * accumulator of each multiply is the register loaded for that sample.
 * Advance input only within a linked page. Each group consumes at most
 * four bytes in the first form, eight in the second. */
static ALONE mixed_t packed(gba_t *g, const uint8_t *loop, unsigned bytes, mixed_t m, bool twice)
{
    uint32_t *r = g->cpu.r;
    unsigned src = r[3] >> 24, off = r[5] & 32767, pc = loop - g->iwram;
    if (r[5] >> 24 != 3 || (off & 3) || (src != 3 && (src < 8 || src > 13)) ||
        g->loop.watch || g->loop.left < 2 || r[8] - 5u >= 32768)
        return m;
    const sound_t *data = linked(g, r[3]);
    if (!data)
        return m;
    unsigned pos = r[3] & INSIDE;
    unsigned wait = 1 + g->wait[0][0][src];
    unsigned capacity = twice ? 8 : 4;
    int worst = 40 + 9 + 2 + 16 + capacity * wait;
    uint32_t a = r[6], slope = r[12], phase = r[7], step = r[4], level = r[11];
    uint32_t mask = ~((int32_t)r[2] >> 1), tmp = r[9];
    unsigned groups = 0;
    while (m.left > worst && pos + capacity < GBA_PAGE && off <= 32768 - 16 &&
           (off + 16 <= pc || off >= pc + bytes + 8) &&
           r[8] > 4 && g->loop.left > 1) {
        word_t *p = (word_t *)(void *)(g->iwram + off);
        unsigned begin = pos;
        bool multiply = true;
        m.left -= 40 + 9 + 2;
        for (unsigned j = 0; j < 4; ++j) {
            if (multiply) {
                tmp = phase * slope;
                m.left -= 2;
            }
            if (twice) {
                tmp = a + ((int32_t)tmp >> 23);
                a += slope;
            } else {
                tmp = (a << 1) + ((int32_t)tmp >> 22);
            }
            unsigned reg = j < 2 ? j : j == 2 ? 10 : 14;
            r[reg] = p[j] + level * tmp;
            if (tmp)
                m.left -= 2;
            phase += step;
            bool advance = (int32_t)phase >= 0;
            if (twice && advance)
                a = data[++pos];
            if (twice || advance) {
                if (!twice)
                    a += slope;
                slope = data[++pos] - a;
                multiply = slope != 0;
            } else
                multiply = true;
            phase &= mask;
        }
        m.left -= (pos - begin) * wait;
        p[0] = r[0];
        p[1] = r[1];
        p[2] = r[10];
        p[3] = r[14];
        off += 16;
        r[8] -= 4;
        g->loop.left--;
        groups++;
    }
    if (groups) {
        r[3] += pos - (r[3] & INSIDE);
        r[5] += groups * 16;
        r[6] = a;
        r[7] = phase;
        r[9] = tmp;
        r[12] = slope;
        gba_taken(&g->cpu, r[8] + 4, 4);
        GBA_RAN(groups);
    }
    return m;
}

/* A single packed accumulator, addressed backwards from a fixed end.
 * The branch into the refill routine stays with the interpreter. */
static ALONE mixed_t single(gba_t *g, const uint8_t *loop, unsigned bytes, mixed_t m)
{
    uint32_t *r = g->cpu.r;
    unsigned src = r[3] >> 24, pc = loop - g->iwram;
    unsigned n = r[8], start = r[5] - 4 * n, off = start & 32767;
    if (start >> 24 != 3 || (off & 3) || (src != 3 && (src < 8 || src > 13)) ||
        g->loop.watch || g->loop.left < 2 || n - 2u >= 8192)
        return m;
    const sound_t *data = linked(g, r[3]);
    if (!data)
        return m;
    unsigned pos = r[3] & INSIDE;
    unsigned wait = 1 + g->wait[0][0][src];
    uint32_t a = r[6], slope = r[12], phase = r[7], step = r[4], level = r[11];
    uint32_t count = r[2], tmp = r[9], v = r[0];
    while (m.left > (int)(28 + 2 * wait) && n > 1 && g->loop.left > 1 && off <= 32768 - 4 &&
           (off + 4 <= pc || off >= pc + bytes + 8)) {
        uint32_t next = phase + step;
        unsigned advance = next >> 23;
        if (advance && (pos + advance >= GBA_PAGE || (int32_t)count <= (int32_t)advance))
            break;
        uint32_t gain = (a << 1) + ((int32_t)(phase * slope) >> 22);
        if (gain) {
            word_t *p = (word_t *)(void *)(g->iwram + off);
            v = *p + level * gain;
            *p = v;
            m.left -= 5;
        }
        tmp = 0;
        phase = next;
        if (advance) {
            count -= advance;
            tmp = advance - 1;
            pos += advance;
            if (tmp) {
                a = data[pos - 1];
                m.left -= wait;
            } else
                a += slope;
            slope = data[pos] - a;
            phase &= ~0x3f800000u;
            m.left -= 23 + wait;
        } else
            m.left -= 17;
        off += 4;
        n--;
        g->loop.left--;
    }
    if (n != r[8]) {
        GBA_RAN(r[8] - n);
        r[0] = v;
        r[2] = count;
        r[3] += pos - (r[3] & INSIDE);
        r[6] = a;
        r[7] = phase;
        r[8] = n;
        r[9] = tmp;
        r[12] = slope;
        gba_taken(&g->cpu, n + 1, 1);
    }
    return m;
}

/* The loops: a key of the jump that closes the round, words in front of its target,
 * words in all, what it does and the hash. */
enum { PLAIN, VOICE_LR, VOICE_R9, ECHO, ADD_1, ADD_4, UPPER_1, UPPER_4, CLIP, CLIP_128, FOLD, PACKED_1, PACKED_2, SINGLE };
#define ROW(key, before, words, what, one, two) {key, before, words, what, {one, two}},
static const struct {
    uint16_t key;
    uint8_t before, words, what;
    uint32_t hash[2];
} known[] = {GBA_LOOPS(ROW)};
typedef struct {
    uint32_t one, two;
} hash_t;
static ALONE hash_t hash(const word_t *w, unsigned words)
{
    hash_t h = {0, 0};
    for (; words; words--) {
        h.one = h.one * 0x9e3779b1 + *w++;
        h.two = rotate(h.two + h.one, 15) * 0x85ebca77;
    }
    return h;
}
mixed_t gba_mix(gba_t *g, uint32_t op, const uint8_t *ip, int left)
{
    enum { SHORTEST = 44 }; /* clocks that are worth the hash */
    mixed_t m = {left, ip};
    hash_t h = {0, 0};
    unsigned words = 0, before = 0;
    if (left < SHORTEST || GBA_OFF)
        return m;
    for (unsigned i = 0; i < sizeof known / sizeof *known; i++) {
        if (known[i].key != gba_key(op))
            continue;
        unsigned bytes = known[i].words * 4;
        unsigned start = (unsigned)(ip - g->iwram) - known[i].before * 4;
        if (start > sizeof g->iwram - bytes)
            continue;
        const uint8_t *loop = g->iwram + start;
        if (words != known[i].words || before != known[i].before) {
            words = known[i].words;
            before = known[i].before;
            h = hash((const word_t *)(const void *)loop, words);
        }
        if (h.one != known[i].hash[0] || h.two != known[i].hash[1])
            continue;
        unsigned what = known[i].what;
        switch (what) {
        case SINGLE:
            return single(g, loop, bytes, m);
        case PACKED_1:
        case PACKED_2:
            return packed(g, loop, bytes, m, what == PACKED_2);
        case ECHO:
            return echo(g, loop, bytes, m);
        case ADD_1:
        case UPPER_1:
            return both(g, loop, bytes, m, 1, what == UPPER_1);
        case ADD_4:
        case UPPER_4:
            return both(g, loop, bytes, m, 4, what == UPPER_4);
        case CLIP:
        case CLIP_128:
            return clip(g, loop, bytes, m, what == CLIP_128);
        case FOLD:
            return fold(g, loop, bytes, m);
        default:
            return voice(g, loop, bytes, m, what == PLAIN ? 0 : what == VOICE_LR ? 14 : 9);
        }
    }
    if (words)
        g->strange[GBA_ODD(ip)] = ip;
    return m;
}
