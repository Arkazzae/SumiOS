#include <string.h>

#include "mp3_internal.h"

/* Bits of the side information or of one channel of a granule. Reading past the end gives zeros. */
typedef struct {
    const uint8_t *p;
    int size;       /* Bytes at p. */
    int at;         /* Bytes taken into the cache. */
    uint32_t cache; /* Left aligned. */
    int n;          /* Bits in the cache. */
} bits_t;

typedef struct {
    uint16_t part23, big, sfc, region1, region2;
    uint8_t gain, type, mixed, preflag, scale, count1;
    uint8_t table[3], subgain[3];
} granule_t;

/* A scale factor band, or one window of it in a short block, in the order of the bitstream. */
typedef struct {
    uint16_t end;  /* Index after its last value in the bitstream. */
    uint16_t dst;  /* Where its first value goes in xr. */
    uint8_t width; /* Values. */
    uint8_t step;  /* 1, or 3 when the windows of a short block are interleaved. */
    uint8_t sfb;
    uint8_t win; /* 0 to 2, 3 for a long band. */
} band_t;

static inline void refill(bits_t *b)
{
    for (; b->n <= 24; b->n += 8, b->at++)
        b->cache |= (uint32_t)(b->at < b->size ? b->p[b->at] : 0) << (24 - b->n);
}

/* Starts `skip` bits, less than 8, into p. */
static void bits_init(bits_t *b, const uint8_t *p, int size, int skip)
{
    *b = (bits_t){p, size, 0, 0, 0};
    refill(b);
    b->cache <<= skip;
    b->n -= skip;
}

static int bits_pos(const bits_t *b)
{
    return 8 * b->at - b->n;
}

/* At most 24 bits. */
static uint32_t get(bits_t *b, int k)
{
    refill(b);
    uint32_t v = (uint32_t)((uint64_t)b->cache >> (32 - k));
    b->cache <<= k;
    b->n -= k;
    return v;
}

static int min(int a, int b)
{
    return a < b ? a : b;
}

static int max(int a, int b)
{
    return a > b ? a : b;
}

/* First line of long band `sfb`, or of short band `sfb` in one window. */
static int long_start(const uint8_t *bands, int sfb)
{
    int s = 0;
    for (int i = 0; i < sfb; i++)
        s += bands[i];
    return s;
}

static int short_start(const uint8_t *bands, int sfb)
{
    return long_start(bands + 22, sfb);
}

static bool side_info(bits_t *b, const mp3_frame_t *f, int *begin, uint8_t *scfsi,
                      granule_t (*gr)[2])
{
    const uint8_t *bands = mp3_bands[f->rate];
    bool lsf = f->version != 0;
    *begin = (int)get(b, lsf ? 8 : 9);
    get(b, lsf ? f->channels : f->channels == 1 ? 5 : 3);
    for (int ch = 0; ch < f->channels && !lsf; ch++)
        scfsi[ch] = (uint8_t)get(b, 4);

    for (int i = 0; i < (lsf ? 1 : 2); i++) {
        for (int ch = 0; ch < f->channels; ch++) {
            granule_t *g = &gr[i][ch];
            g->part23 = (uint16_t)get(b, 12);
            g->big = (uint16_t)get(b, 9);
            g->gain = (uint8_t)get(b, 8);
            g->sfc = (uint16_t)get(b, lsf ? 9 : 4);
            if (get(b, 1)) {
                g->type = (uint8_t)get(b, 2);
                g->mixed = (uint8_t)get(b, 1);
                g->table[0] = (uint8_t)get(b, 5);
                g->table[1] = (uint8_t)get(b, 5);
                g->table[2] = 0;
                for (int w = 0; w < 3; w++)
                    g->subgain[w] = (uint8_t)get(b, 3);
                if (!g->type)
                    return false;
                g->region1 = (uint16_t)(g->type == 2 && !g->mixed ? 3 * short_start(bands, 3)
                                                                  : long_start(bands, 8));
                g->region2 = 576;
            } else {
                g->type = g->mixed = 0;
                for (int r = 0; r < 3; r++)
                    g->table[r] = (uint8_t)get(b, 5);
                int r0 = (int)get(b, 4), r1 = (int)get(b, 3);
                g->region1 = (uint16_t)long_start(bands, r0 + 1);
                g->region2 = (uint16_t)long_start(bands, min(r0 + r1 + 2, 22));
            }
            g->preflag = (uint8_t)(lsf ? 0 : get(b, 1));
            g->scale = (uint8_t)get(b, 1);
            g->count1 = (uint8_t)get(b, 1);
            if (g->big > 288)
                return false;
        }
    }
    return true;
}

/* Scale factors are kept as scf[sfb] for long bands and scf[3 * sfb + window] for short ones. A
 * mixed block has long bands 0 to 7 and short bands from 3, so the two never meet. */
static void scalefactors1(bits_t *b, const granule_t *g, int scfsi, uint8_t *scf)
{
    static const uint8_t slen[2][16] = {
        {0, 0, 0, 0, 3, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4},
        {0, 1, 2, 3, 0, 1, 2, 3, 1, 2, 3, 1, 2, 3, 2, 3},
    };
    static const uint8_t groups[5] = {0, 6, 11, 16, 21};
    int s1 = slen[0][g->sfc], s2 = slen[1][g->sfc];
    if (g->type == 2) {
        int sfb = 0;
        if (g->mixed) {
            for (; sfb < 8; sfb++)
                scf[sfb] = (uint8_t)get(b, s1);
            sfb = 3;
        }
        for (; sfb < 12; sfb++)
            for (int w = 0; w < 3; w++)
                scf[3 * sfb + w] = (uint8_t)get(b, sfb < 6 ? s1 : s2);
        scf[36] = scf[37] = scf[38] = 0;
        return;
    }
    for (int k = 0; k < 4; k++) {
        if (scfsi >> (3 - k) & 1)
            continue;
        for (int sfb = groups[k]; sfb < groups[k + 1]; sfb++)
            scf[sfb] = (uint8_t)get(b, k < 2 ? s1 : s2);
    }
    scf[21] = 0;
}

/* ISO/IEC 13818-3 2.4.3.2: how many scale factors each of the four parts has, by the range of
 * scalefac_compress and by long, short or mixed block. */
static const uint8_t lsf_count[6][3][4] = {
    {{6, 5, 5, 5}, {9, 9, 9, 9}, {6, 9, 9, 9}},
    {{6, 5, 7, 3}, {9, 9, 12, 6}, {6, 9, 12, 6}},
    {{11, 10, 0, 0}, {18, 18, 0, 0}, {15, 18, 0, 0}},
    {{7, 7, 7, 0}, {12, 12, 12, 0}, {6, 15, 12, 0}},
    {{6, 6, 6, 3}, {12, 9, 9, 6}, {6, 12, 9, 6}},
    {{8, 8, 5, 0}, {15, 12, 9, 0}, {6, 18, 9, 0}},
};

/* `limit` gets the largest value each scale factor can take, which marks an intensity position
 * as unused. */
static void scalefactors2(bits_t *b, granule_t *g, bool intensity, uint8_t *scf, uint8_t *limit)
{
    int c = g->sfc, row, s[4] = {0, 0, 0, 0};
    if (intensity) {
        c >>= 1;
        if (c < 180) {
            s[0] = c / 36, s[1] = c % 36 / 6, s[2] = c % 6, row = 3;
        } else if (c < 244) {
            c -= 180;
            s[0] = c >> 4, s[1] = c >> 2 & 3, s[2] = c & 3, row = 4;
        } else {
            c -= 244;
            s[0] = c / 3, s[1] = c % 3, row = 5;
        }
    } else if (c < 400) {
        s[0] = (c >> 4) / 5, s[1] = (c >> 4) % 5, s[2] = c >> 2 & 3, s[3] = c & 3, row = 0;
    } else if (c < 500) {
        c -= 400;
        s[0] = (c >> 2) / 5, s[1] = (c >> 2) % 5, s[2] = c & 3, row = 1;
    } else {
        c -= 500;
        s[0] = c / 3, s[1] = c % 3, row = 2;
        g->preflag = 1;
    }
    int kind = g->type == 2 ? 1 + g->mixed : 0, k = 0;
    memset(scf, 0, 39);
    memset(limit, 0, 39);
    for (int part = 0; part < 4; part++) {
        for (int n = lsf_count[row][kind][part]; n > 0; n--, k++) {
            int i = kind == 2 && k >= 6 ? k + 3 : k;
            scf[i] = (uint8_t)get(b, s[part]);
            limit[i] = (uint8_t)((1 << s[part]) - 1);
        }
    }
}

static int long_bands(const mp3_frame_t *f, const granule_t *g)
{
    return g->type != 2 ? 22 : g->mixed ? (f->version ? 6 : 8) : 0;
}

static int bands_of(const mp3_frame_t *f, const granule_t *g)
{
    return g->type != 2 ? 22 : g->mixed ? long_bands(f, g) + 30 : 39;
}

/* Band k of a granule in the order of the bitstream. A mixed block has long bands up to line 36,
 * 72 at 8 kHz, then short bands from 3. */
static band_t band(const mp3_frame_t *f, const granule_t *g, int k)
{
    const uint8_t *widths = mp3_bands[f->rate];
    int n = long_bands(f, g);
    if (k < n) {
        int start = long_start(widths, k);
        return (band_t){
            (uint16_t)(start + widths[k]), (uint16_t)start, widths[k], 1, (uint8_t)k, 3};
    }
    if (g->mixed)
        k += 9 - n;
    int sfb = k / 3, w = k % 3, width = widths[22 + sfb], start = 3 * short_start(widths, sfb);
    return (band_t){(uint16_t)(start + (w + 1) * width),
                    (uint16_t)(start + w),
                    (uint8_t)width,
                    3,
                    (uint8_t)sfb,
                    (uint8_t)w};
}

/* Exponent of the band in quarter steps: xr = |is|^(4/3) * 2^(q / 4). */
static int exponent(const granule_t *g, const band_t *band, const uint8_t *scf, bool ms)
{
    static const uint8_t pretab[22] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                       1, 1, 1, 1, 2, 2, 3, 3, 3, 2, 0};
    int q = g->gain - 210 - (ms ? 2 : 0), sf;
    if (band->win == 3) {
        sf = scf[band->sfb] + (g->preflag ? pretab[band->sfb] : 0);
    } else {
        sf = scf[3 * band->sfb + band->win];
        q -= 8 * g->subgain[band->win];
    }
    return q - (sf << (g->scale + 1));
}

/* x * 2^-s for x >= 0, rounded and kept within MP3_LIMIT. */
static int32_t scale(int32_t x, int s)
{
    if (s <= 0)
        return x > MP3_LIMIT >> -s ? MP3_LIMIT : x << -s;
    return min((x + (1 << (s - 1))) >> s, MP3_LIMIT);
}

/* |is|^(4/3) for 16 and up, as the small table would give it. */
static int32_t requantize_big(int a, int32_t f, int s)
{
    int32_t p;
    int e = 0;
    if (a <= 256) {
        p = mp3_pow43[a - 16];
    } else {
        /* (a / 2^k)^(4/3) from the table, times 2^(4k/3). */
        int k = 0;
        while (a >> k >= 256)
            k++;
        int i = a >> k, r = a & ((1 << k) - 1);
        p = mp3_pow43[i - 16];
        p += (int32_t)((int64_t)(mp3_pow43[i - 15] - p) * r >> k);
        p = (int32_t)((int64_t)p * mp3_third[k % 3] >> 31);
        e = k + k / 3 + 1;
    }
    /* p is Q20, so the product is Q18. */
    return scale(mp3_mulsh(p, f), min(s - 7 - e, 31));
}

static inline int32_t requantize(int v, int32_t f, int s)
{
    int a = v < 0 ? -v : v;
    int32_t x = a < 16 ? scale(mp3_mulsh(mp3_pow43_small[a], f), s - 2) : requantize_big(a, f, s);
    return v < 0 ? -x : x;
}

static inline unsigned huffman(bits_t *b, const uint16_t *table, int w)
{
    unsigned e = table[b->cache >> (32 - w)];
    while (e & 0x8000) {
        b->cache <<= w;
        b->n -= w;
        w = (e >> 12 & 7) + 1;
        e = table[(e & 0xfff) + (b->cache >> (32 - w))];
    }
    b->cache <<= e >> 8;
    b->n -= (int)(e >> 8);
    return e & 0xff;
}

/* A refill leaves 25 bits and a code takes at most 19, so the two signs need no refill. */
static inline int value(bits_t *b, int v, int linbits)
{
    if (v == 15 && linbits) {
        refill(b);
        v += (int)(b->cache >> (32 - linbits));
        b->cache <<= linbits;
        b->n -= linbits;
    }
    if (!v)
        return 0;
    int sign = (int)(b->cache >> 31);
    b->cache <<= 1;
    b->n--;
    return sign ? -v : v;
}

typedef struct {
    int32_t f;
    int s, dst, step, end;
} scale_t;

static void scale_band(scale_t *sc, const band_t *band, int q)
{
    /* Values of a band with s below -2 are all beyond the limit. */
    sc->f = mp3_quarter[q & 3];
    sc->s = min(max(-(q >> 2), -3), 31);
    sc->dst = band->dst;
    sc->step = band->step;
    sc->end = band->end;
}

/* Decodes and requantizes the values of one channel up to bit `end`. Marks the bands that hold a
 * value and returns how many subbands do. */
static int spectrum(bits_t *b, int end, const mp3_frame_t *f, const granule_t *g,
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
            xr[sc.dst] = x ? requantize(x, sc.f, sc.s) : 0;
            xr[sc.dst + sc.step] = y ? requantize(y, sc.f, sc.s) : 0;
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
                xr[sc.dst] = requantize(v[j], sc.f, sc.s);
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

/* Intensity stereo of one band: the right channel becomes a share of the left. */
static void intensity(int32_t *l, int32_t *r, const band_t *band, int pos, const mp3_frame_t *f,
                      int scale, bool ms)
{
    int32_t kl = 1 << 30, kr = 1 << 30;
    if (!f->version) {
        kl = mp3_intensity[2 * pos];
        kr = mp3_intensity[2 * pos + 1];
    } else if (pos) {
        int q = -((pos + 1) >> 1 << scale);
        int32_t k = mp3_quarter[q & 3] >> -(q >> 2);
        *(pos & 1 ? &kl : &kr) = k;
    }
    if (ms) {
        /* The left channel was requantized for middle/side, which is 1 / sqrt(2) too small. */
        kl = (int32_t)((int64_t)kl * mp3_quarter[2] >> 30);
        kr = (int32_t)((int64_t)kr * mp3_quarter[2] >> 30);
    }
    for (int i = 0; i < band->width * band->step; i += band->step) {
        int32_t x = l[i];
        l[i] = (int32_t)((int64_t)x * kl >> 30);
        r[i] = (int32_t)((int64_t)x * kr >> 30);
    }
}

/* Middle/side and intensity stereo, in place on both channels. The bands are those of the right
 * channel, `g`, and so are `nonzero` and `limit`, which marks unused intensity positions. */
static void stereo(mp3_t *m, const mp3_frame_t *f, const granule_t *g, const uint8_t *nonzero,
                   const uint8_t *limit)
{
    bool ms = f->mode_ext & 2, is = f->mode_ext & 1;
    int nb = bands_of(f, g), last[4] = {-1, -1, -1, -1};
    for (int k = 0; k < nb; k++) {
        band_t b = band(f, g, k);
        if (nonzero[k])
            last[b.win] = max(last[b.win], b.sfb);
    }
    bool short_values = last[0] >= 0 || last[1] >= 0 || last[2] >= 0;

    for (int k = 0; k < nb; k++) {
        band_t b = band(f, g, k);
        int32_t *l = m->xr[0] + b.dst, *r = m->xr[1] + b.dst;
        bool long_band = b.win == 3;
        if (is && b.sfb > last[b.win] && (!long_band || !short_values)) {
            /* The last band has no scale factor and takes the position of the one before. */
            int sfb = b.sfb == (long_band ? 21 : 12) ? b.sfb - 1 : b.sfb;
            int i = long_band ? sfb : 3 * sfb + b.win;
            if (m->scf[1][i] < limit[i]) {
                intensity(l, r, &b, m->scf[1][i], f, g->sfc & 1, ms);
                continue;
            }
        }
        for (int i = 0; ms && i < b.width * b.step; i += b.step) {
            int32_t x = l[i], y = r[i];
            l[i] = x + y;
            r[i] = x - y;
        }
    }
}

/* Alias reduction across the first `n` subband boundaries. */
static void antialias(int32_t *x, int n)
{
    for (int sb = 1; sb <= n; sb++) {
        int32_t *a = x + 18 * sb - 1, *b = x + 18 * sb;
        for (int i = 0; i < 8; i++) {
            int32_t u = a[-i], d = b[i], cs = mp3_alias[2 * i], ca = mp3_alias[2 * i + 1];
            a[-i] = mp3_mul31(u, cs) - mp3_mul31(d, ca);
            b[i] = mp3_mul31(d, cs) + mp3_mul31(u, ca);
        }
    }
}

/* Alias reduction, and how many subbands hold values after it. */
static int unalias(int32_t *x, const granule_t *g, int n)
{
    if (g->type != 2) {
        antialias(x, min(n, 31));
        return min(n + 1, 32);
    }
    if (g->mixed) {
        antialias(x, 1);
        return max(n, 2);
    }
    return n;
}

static void imdct(int32_t *x, int32_t *overlap, const granule_t *g, int sb)
{
    if (g->type == 2 && !(g->mixed && sb < 2)) {
        mp3_imdct12(x, overlap);
        return;
    }
    int window = g->mixed ? 0 : g->type == 3 ? 2 : g->type;
    mp3_imdct36(x, overlap, mp3_imdct_window + 36 * window);
}

/* Spectrum to subband samples, in xr[0]. Subbands from `n` on hold no values. With `n1`, xr[1]
 * has blocks of other types and its subband samples are added, its overlap through the stack. */
static void hybrid(mp3_t *m, const granule_t *g, int n, int n1)
{
    int32_t *x = m->xr[0], *y = m->xr[1], *overlap = m->overlap;
    for (int sb = 0; sb < 32; sb++, x += 18, y += 18, overlap += 18) {
        if (sb < n) {
            imdct(x, overlap, g, sb);
        } else {
            memcpy(x, overlap, 18 * sizeof *x);
            memset(overlap, 0, 18 * sizeof *overlap);
        }
        if (sb < n1) {
            int32_t tail[18] = {0};
            imdct(y, tail, g + 1, sb);
            for (int i = 0; i < 18; i++) {
                x[i] += y[i];
                overlap[i] += tail[i];
            }
        }
        /* Every other sample of the odd subbands is inverted, ISO/IEC 11172-3 2.4.3.4.10.4. */
        for (int t = 1; t < 18 && sb & 1; t += 2)
            x[t] = -x[t];
    }
}

static void synthesis(mp3_t *m, int16_t *pcm)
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
        mp3_window(pcm + 32 * t, v, slot);
    }
    m->slot = (uint8_t)slot;
}

typedef struct {
    const uint8_t *res, *frame; /* Main data from the reservoir, then from this frame. */
    int nres;
} main_t;

/* Copies `n` bytes of the main data from byte `from` into `to`. */
static void gather(uint8_t *to, const main_t *data, int from, int n)
{
    int a = min(max(data->nres - from, 0), n);
    memcpy(to, data->res + from, (size_t)a);
    memcpy(to + a, data->frame + from + a - data->nres, (size_t)(n - a));
}

/* Reads the scale factors of a channel, and its spectrum into `xr` unless that is NULL. Returns
 * the subbands that hold values. */
static int channel(mp3_t *m, const mp3_frame_t *f, granule_t *g, int ch, int scfsi, bool ms,
                   bool is, const main_t *data, int *pos, int32_t *xr, uint8_t *nonzero,
                   uint8_t *limit)
{
    /* The bits of the channel, copied together from the reservoir and the frame. */
    int from = *pos >> 3, size = ((*pos + g->part23 + 7) >> 3) - from, end = g->part23 + (*pos & 7);
    bits_t b;
    gather(m->bits, data, from, size);
    bits_init(&b, m->bits, size, *pos & 7);
    *pos += g->part23;
    if (f->version)
        scalefactors2(&b, g, ch == 1 && is, m->scf[ch], limit);
    else
        scalefactors1(&b, g, scfsi, m->scf[ch]);
    return xr ? spectrum(&b, end, f, g, m->scf[ch], ms, xr, nonzero) : 0;
}

/* One granule of (L + R) / 2 for stereo. Middle/side with the same blocks in both channels is the
 * middle channel alone. Otherwise both are decoded, and with the same blocks their spectra are
 * averaged. With different ones each half goes through its own IMDCT. */
static void granule(mp3_t *m, const mp3_frame_t *f, granule_t *g, int gr, const uint8_t *scfsi,
                    const main_t *data, int *pos, int16_t *pcm)
{
    bool joint = f->mode == 1 && f->channels == 2;
    bool ms = joint && f->mode_ext & 2, is = joint && f->mode_ext & 1;
    bool apart = f->channels == 2 && (g[0].type != g[1].type || g[0].mixed != g[1].mixed);
    uint8_t nonzero[39], limit[39];
    int32_t *l = m->xr[0], *r = m->xr[1];
    int n = channel(m, f, g, 0, gr ? scfsi[0] : 0, ms, is, data, pos, l, nonzero, limit), n1 = 0;

    if (ms && !is && !apart) {
        /* Granule 1 of MPEG-1 may reuse the scale factors of the side channel. */
        if (!gr && scfsi[1])
            channel(m, f, g + 1, 1, 0, ms, is, data, pos, NULL, nonzero, limit);
        else
            *pos += g[1].part23;
    } else if (f->channels == 2) {
        n1 = channel(m, f, g + 1, 1, gr ? scfsi[1] : 0, ms, is, data, pos, r, nonzero, limit);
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
            n1 = unalias(r, &g[1], n1);
        } else {
            for (int i = 0; i < 18 * n; i++)
                l[i] = (l[i] + r[i]) >> 1;
            n1 = 0;
        }
    }
    hybrid(m, g, unalias(l, g, n), n1);
    synthesis(m, pcm);
}

bool mp3_layer3(mp3_t *m, const mp3_frame_t *f, const uint8_t *frame, int16_t *pcm)
{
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
        for (int i = 0; i < (lsf ? 1 : 2) && ok; i++)
            granule(m, f, gr[i], i, scfsi, &data, &pos, pcm + 576 * i);
    }

    /* Keep the end of the main data for the frames that follow. */
    n = max(n, 0);
    int keep = min(m->stored, (int)sizeof m->reservoir - n);
    if (keep > 0)
        memmove(m->reservoir, m->reservoir + m->stored - keep, (size_t)keep);
    keep = max(keep, 0);
    int add = min(n, (int)sizeof m->reservoir);
    memcpy(m->reservoir + keep, p + side + n - add, (size_t)add);
    m->stored = (uint16_t)(keep + add);
    return ok;
}
