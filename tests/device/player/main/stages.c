/* The decoder's sources once more, renamed so that they stand beside the decoder of the firmware,
 * and a copy of mp3_layer3 with the cycle counter noted between the stages. Its stage functions are
 * the decoder's own, compiled here at -O2 as the audio component is. The copy must stay what
 * mp3_layer3 is: stages_compare checks that it gives the same samples.
 *
 * Each note adds the cycles since the last one to a stage: ten instructions, some 90 notes a frame
 * of MPEG-1. */
#include "stages.h"

#include <stdlib.h>

#include "esp_cpu.h"

/* The decoder of the firmware keeps these names. Its mp3_layer3 becomes a static function nothing
 * calls, which the compiler leaves out, so its stage functions are called from the copy alone, as
 * often as from the original. */
#define mp3_init   stage_init
#define mp3_decode stage_decode
#define mp3_seek   stage_seek
#define mp3_layer3 static inline plain_layer3
#include "mp3_layer3.c"
#undef mp3_layer3
#define mp3_layer3 timed_layer3
static bool timed_layer3(mp3_t *m, const mp3_frame_t *f, const uint8_t *frame, int16_t *pcm);
#include "mp3.c"
#undef mp3_layer3
#undef mp3_init
#undef mp3_decode
#undef mp3_seek

/* The firmware's decoder, to compare with. */
void mp3_init(mp3_t *m);
int mp3_decode(mp3_t *m, const uint8_t *in, size_t size, bool end, int16_t *pcm, size_t *used);

const char *const stage_names[STAGES] = {
    "side information",
    "scale factors",
    "Huffman and requantising",
    "stereo",
    "alias reduction",
    "IMDCT",
    "DCT",
    "window",
};

static uint32_t spent[STAGES], mark;
static bool huffman_alone;

static inline void stamp(int stage)
{
    uint32_t t = esp_cpu_get_cycle_count();
    spent[stage] += t - mark;
    mark = t;
}

/* spectrum without requantize: the values go to xr as they are. */
static int huffman_only(bits_t *b, int end, const mp3_frame_t *f, const granule_t *g,
                        const uint8_t *scf, bool ms, int32_t *xr, uint8_t *nonzero)
{
    int nb = bands_of(f, g);
    band_t band_k = band(f, g, 0);
    memset(xr, 0, 576 * sizeof *xr);
    memset(nonzero, 0, (size_t)nb);
    int big = 2 * g->big, region[3] = {min(g->region1, big), min(g->region2, big), big};
    int i = 0, k = 0, r = 0;
    scale_t sc;
    scale_band(&sc, &band_k, exponent(g, &band_k, scf, ms));

    while (i < big) {
        while (i >= sc.end) {
            band_k = band(f, g, ++k);
            scale_band(&sc, &band_k, exponent(g, &band_k, scf, ms));
        }
        while (i >= region[r])
            r++;
        const mp3_huff_t *h = &mp3_huff_tables[g->table[r]];
        const uint16_t *table = mp3_huff + h->start;
        int stop = min(sc.end, region[r]), any = 0;
        for (; i < stop; i += 2) {
            int x = 0, y = 0;
            if (h->bits) {
                refill(b);
                unsigned xy = huffman(b, table, h->bits);
                x = value(b, (int)(xy >> 4), h->linbits);
                y = value(b, (int)(xy & 15), h->linbits);
            }
            any |= x | y;
            xr[sc.dst] = x;
            xr[sc.dst + sc.step] = y;
            sc.dst += 2 * sc.step;
        }
        nonzero[k] |= any != 0;
    }

    const uint16_t *count1 = mp3_huff + mp3_count1a;
    while (i <= 572 && bits_pos(b) < end) {
        refill(b);
        unsigned vwxy = g->count1 ? 15 - (b->cache >> 28) : huffman(b, count1, 4) >> 4;
        if (g->count1) {
            b->cache <<= 4;
            b->n -= 4;
        }
        int v[4];
        for (int j = 0; j < 4; j++)
            v[j] = value(b, vwxy >> (3 - j) & 1, 0);
        if (bits_pos(b) > end)
            break;
        for (int j = 0; j < 4; j++, i++) {
            while (i >= sc.end) {
                band_k = band(f, g, ++k);
                scale_band(&sc, &band_k, exponent(g, &band_k, scf, ms));
            }
            if (v[j]) {
                xr[sc.dst] = v[j];
                nonzero[k] = 1;
            }
            sc.dst += sc.step;
        }
    }

    int top = 0;
    for (k = 0; k < nb; k++) {
        if (nonzero[k]) {
            band_k = band(f, g, k);
            top = max(top, (band_k.dst + band_k.step * (band_k.width - 1)) / 18 + 1);
        }
    }
    return top;
}

/* From here on copies of channel, granule, synthesis and mp3_layer3, with notes. */

static int timed_channel(mp3_t *m, const mp3_frame_t *f, granule_t *g, int ch, int scfsi, bool ms,
                         bool is, const main_t *data, int *pos, int32_t *xr, uint8_t *nonzero,
                         uint8_t *limit)
{
    int from = *pos >> 3, size = ((*pos + g->part23 + 7) >> 3) - from, end = g->part23 + (*pos & 7);
    bits_t b;
    gather(m->bits, data, from, size);
    bits_init(&b, m->bits, size, *pos & 7);
    *pos += g->part23;
    if (f->version)
        scalefactors2(&b, g, ch == 1 && is, m->scf[ch], limit);
    else
        scalefactors1(&b, g, scfsi, m->scf[ch]);
    stamp(STAGE_SCALES);
    if (!xr)
        return 0;
    int n = huffman_alone ? huffman_only(&b, end, f, g, m->scf[ch], ms, xr, nonzero)
                          : spectrum(&b, end, f, g, m->scf[ch], ms, xr, nonzero);
    stamp(STAGE_HUFFMAN);
    return n;
}

static void timed_synthesis(mp3_t *m, int16_t *pcm)
{
    int32_t *v = m->v[0];
    int slot = m->slot;
    for (int t = 0; t < 18; t++) {
        if (!slot) {
            /* Not memmove, which in the ROM of the S3 copies overlapping bytes one at a time.
             * Unrolled, or GCC turns the loop back into memmove. */
            for (int k = 0; k < 32; k++)
#pragma GCC unroll 15
                for (int i = 14; i >= 0; i--)
                    v[k * MP3_SLOTS + MP3_SLOTS - 15 + i] = v[k * MP3_SLOTS + i];
            slot = MP3_SLOTS - 15;
        }
        slot--;
        mp3_dct32(v, slot, m->xr[0] + t);
        stamp(STAGE_DCT);
        mp3_window(pcm + 32 * t, v, slot);
        stamp(STAGE_WINDOW);
    }
    m->slot = (uint8_t)slot;
}

static void timed_granule(mp3_t *m, const mp3_frame_t *f, granule_t *g, int gr,
                          const uint8_t *scfsi, const main_t *data, int *pos, int16_t *pcm)
{
    bool joint = f->mode == 1 && f->channels == 2;
    bool ms = joint && f->mode_ext & 2, is = joint && f->mode_ext & 1;
    bool apart = f->channels == 2 && (g[0].type != g[1].type || g[0].mixed != g[1].mixed);
    uint8_t nonzero[39], limit[39];
    int32_t *l = m->xr[0], *r = m->xr[1];
    int n = timed_channel(m, f, g, 0, gr ? scfsi[0] : 0, ms, is, data, pos, l, nonzero, limit);
    int n1 = 0;

    if (ms && !is && !apart) {
        if (!gr && scfsi[1])
            timed_channel(m, f, g + 1, 1, 0, ms, is, data, pos, NULL, nonzero, limit);
        else
            *pos += g[1].part23;
    } else if (f->channels == 2) {
        n1 = timed_channel(m, f, g + 1, 1, gr ? scfsi[1] : 0, ms, is, data, pos, r, nonzero, limit);
        if (ms || is) {
            if (!f->version)
                memset(limit, 7, sizeof limit);
            stereo(m, f, &g[1], nonzero, limit);
        }
        n = n1 = max(n, n1);
        if (apart) {
            for (int i = 0; i < 18 * n; i++) {
                l[i] >>= 1;
                r[i] >>= 1;
            }
            stamp(STAGE_STEREO);
            n1 = unalias(r, &g[1], n1);
            stamp(STAGE_ALIAS);
        } else {
            for (int i = 0; i < 18 * n; i++)
                l[i] = (l[i] + r[i]) >> 1;
            n1 = 0;
        }
    }
    stamp(STAGE_STEREO);
    n = unalias(l, g, n);
    stamp(STAGE_ALIAS);
    hybrid(m, g, n, n1);
    stamp(STAGE_IMDCT);
    timed_synthesis(m, pcm);
}

static bool timed_layer3(mp3_t *m, const mp3_frame_t *f, const uint8_t *frame, int16_t *pcm)
{
    mark = esp_cpu_get_cycle_count();
    bool lsf = f->version != 0;
    int side = lsf ? (f->channels == 1 ? 9 : 17) : (f->channels == 1 ? 17 : 32);
    const uint8_t *p = frame + 4 + f->crc;
    int n = f->size - 4 - f->crc - side, begin = 0;
    uint8_t scfsi[2] = {0, 0};
    granule_t gr[2][2];
    bits_t b;
    bits_init(&b, p, side, 0);
    bool ok = n >= 0 && side_info(&b, f, &begin, scfsi, gr) && begin <= m->stored;

    if (ok) {
        int bits = 0, pos = 0;
        for (int i = 0; i < (lsf ? 1 : 2); i++)
            for (int ch = 0; ch < f->channels; ch++)
                bits += gr[i][ch].part23;
        ok = bits <= 8 * (begin + n);
        main_t data = {m->reservoir + m->stored - begin, p + side, begin};
        stamp(STAGE_SIDE);
        for (int i = 0; i < (lsf ? 1 : 2) && ok; i++)
            timed_granule(m, f, gr[i], i, scfsi, &data, &pos, pcm + 576 * i);
    }

    n = max(n, 0);
    int keep = min(m->stored, (int)sizeof m->reservoir - n);
    if (keep > 0)
        memmove(m->reservoir, m->reservoir + m->stored - keep, (size_t)keep);
    keep = max(keep, 0);
    int add = min(n, (int)sizeof m->reservoir);
    memcpy(m->reservoir + keep, p + side + n - add, (size_t)add);
    m->stored = (uint16_t)(keep + add);
    stamp(STAGE_SIDE);
    return ok;
}

typedef struct {
    mp3_t m;
    int16_t pcm[MP3_MAX_SAMPLES];
} decoder_t;

int stages_compare(const uint8_t *data, size_t size, uint32_t *frames)
{
    decoder_t *a = malloc(sizeof *a), *b = malloc(sizeof *b);
    int wrong = 0;
    *frames = 0;
    if (!a || !b) {
        free(a);
        free(b);
        return -1;
    }
    huffman_alone = false;
    mp3_init(&a->m);
    stage_init(&b->m);
    for (size_t at = 0;;) {
        size_t used_a, used_b;
        int n = mp3_decode(&a->m, data + at, size - at, true, a->pcm, &used_a);
        int n_b = stage_decode(&b->m, data + at, size - at, true, b->pcm, &used_b);
        if (!n && !used_a)
            break;
        wrong += n != n_b || used_a != used_b || memcmp(a->pcm, b->pcm, (size_t)n * 2);
        *frames += n > 0;
        at += used_a;
    }
    free(a);
    free(b);
    return wrong;
}

void stages_time(const uint8_t *data, size_t size, int rounds, bool huffman_only, stages_t *out)
{
    decoder_t *d = malloc(sizeof *d);
    *out = (stages_t){0};
    if (!d)
        return;
    huffman_alone = huffman_only;
    for (int r = 0; r < rounds; r++) {
        stage_init(&d->m);
        for (size_t at = 0;;) {
            size_t used;
            for (int s = 0; s < STAGES; s++)
                spent[s] = 0;
            uint32_t t = esp_cpu_get_cycle_count();
            int n = stage_decode(&d->m, data + at, size - at, true, d->pcm, &used);
            t = esp_cpu_get_cycle_count() - t;
            if (!n && !used)
                break;
            at += used;
            if (n > 0) {
                out->frames++;
                out->whole += t;
                for (int s = 0; s < STAGES; s++)
                    out->spent[s] += spent[s];
            }
        }
    }
    huffman_alone = false;
    free(d);
}
