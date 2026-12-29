/* HuC6270 video registers, tile and sprite planes and HuC6260 palette. */
#include "internal.h"
static unsigned increment(pce_t *p)
{
    static const uint8_t step[] = {1, 32, 64, 128};
    return step[(p->reg[5] >> 11) & 3];
}
static void prefetch(pce_t *p)
{
    unsigned i = p->reg[1];
    p->readbuf = i < 32768 ? p->vram[i] : 0;
}
static void palette(pce_t *p, unsigned n)
{
    if (n && n < 256 && !(n & 15))
        return;
    unsigned v = p->raw[n], r = (v >> 3) & 7, g = v >> 6, b = v & 7;
    if (p->vce & 128) {
        unsigned l = (299 * r + 587 * g + 114 * b) * 31 / 7000;
        p->rgb[n] = (l << 11) | (l << 6) | l;
    } else
        p->rgb[n] = (((31 * r + 3) / 7) << 11) | (g * 9 << 5) | ((31 * b + 3) / 7);
    if (!n)
        for (unsigned i = 16; i < 256; i += 16)
            p->rgb[i] = p->rgb[0];
}
uint8_t pce_video_read(pce_t *p, unsigned a)
{
    if (a >= 1024) {
        if ((a & 7) == 4)
            return p->raw[p->address];
        if ((a & 7) == 5) {
            unsigned v = p->raw[p->address];
            p->address = (p->address + 1) & 511;
            return 254 | (v >> 8);
        }
        return 255;
    }
    switch (a & 3) {
    case 0: {
        unsigned v = p->status;
        p->status &= 64;
        return v;
    }
    case 2:
        return p->readbuf;
    case 3: {
        unsigned v = p->readbuf >> 8;
        if (p->index == 2) {
            p->reg[1] += increment(p);
            prefetch(p);
        }
        return v;
    }
    default:
        return 0;
    }
}
static void start_dma(pce_t *p)
{
    if (!p->dma_pending || p->dma || (!p->blank && (p->reg[5] & 192)))
        return;
    p->dma_pending = false;
    p->status |= 64;
    unsigned words = p->reg[18] + 1;
    p->dma = (words * 4 + words / 16) * (p->vce & 2 ? 2 : p->vce & 1 ? 3 : 4);
}
void pce_finish_dma(pce_t *p)
{
    unsigned d = p->reg[15];
    if (p->sat_dma) {
        p->sat_dma = false;
        if (d & 1)
            p->status |= 8;
    } else {
        do {
            p->vram[p->reg[17] & 32767] = p->vram[p->reg[16] & 32767];
            p->reg[16] += d & 4 ? -1 : 1;
            p->reg[17] += d & 8 ? -1 : 1;
        } while (p->reg[18]--);
        if (d & 2)
            p->status |= 16;
    }
    p->status &= ~64;
    p->dma = 0;
    start_dma(p);
}
static const uint8_t heights[] = {16, 32, 64, 64};
static void sort_sprites(pce_t *p)
{
    memset(p->bands, 0, sizeof p->bands);
    for (unsigned i = 0; i < 64; i++) {
        const uint16_t *s = p->sat + i * 4;
        int top = (s[0] & 1023) - 64, last = top + heights[(s[3] >> 12) & 3] - 1;
        if (last < 0)
            continue;
        for (int band = top < 0 ? 0 : top >> 4; band < 17 && band <= last >> 4; band++)
            p->bands[band][i >> 5] |= 0x80000000u >> (i & 31);
    }
}
void pce_blank(pce_t *p, unsigned div)
{
    p->blank = true;
    if (p->reg[5] & 8)
        p->status |= 32;
    if (!p->dma && (p->sat_pending || (p->reg[15] & 16))) {
        for (unsigned i = 0; i < 256; i++)
            p->sat[i] = p->vram[(p->reg[19] + i) & 32767];
        sort_sprites(p);
        p->sat_pending = false;
        p->sat_dma = true;
        p->dma = 1040 * div;
        p->status |= 64;
    } else
        start_dma(p);
}
void pce_video_write(pce_t *p, unsigned a, uint8_t v)
{
    if (a >= 1024) {
        unsigned n = p->address;
        switch (a & 7) {
        case 0: {
            bool grey = (p->vce ^ v) & 128;
            p->vce = v;
            if (grey)
                for (unsigned j = 0; j < 512; j++)
                    palette(p, j);
            break;
        }
        case 2:
            p->address = (n & 256) | v;
            break;
        case 3:
            p->address = (n & 255) | ((v & 1) << 8);
            break;
        case 4:
            p->raw[n] = (p->raw[n] & 256) | v;
            palette(p, n);
            break;
        case 5:
            p->raw[n] = (p->raw[n] & 255) | ((v & 1) << 8);
            palette(p, n);
            p->address = (n + 1) & 511;
            break;
        }
        return;
    }
    if (!(a & 3))
        p->index = v & 31;
    if (!(a & 2))
        return;
    unsigned i = p->index;
    uint16_t *r = p->reg;
    r[i] = a & 1 ? (r[i] & 255) | (v << 8) : (r[i] & 65280) | v;
    switch (i) {
    case 1:
        prefetch(p);
        break;
    case 2:
        if (a & 1) {
            if (r[0] < 32768)
                p->vram[r[0]] = r[2];
            r[0] += increment(p);
        }
        break;
    case 8:
        p->scroll = r[8];
        break;
    case 18:
        if (a & 1) {
            p->dma_pending = true;
            start_dma(p);
        }
        break;
    case 19:
        p->sat_pending = true;
        break;
    }
}
/* Words for the video memory, with register 2 selected. */
void pce_video_words(pce_t *p, const uint8_t *data, unsigned words)
{
    unsigned at = p->reg[0], step = increment(p), v = p->reg[2];
    for (; words; words--, data += 2, at = (at + step) & 0xffff) {
        v = data[0] | data[1] << 8;
        if (at < 32768)
            p->vram[at] = v;
    }
    p->reg[0] = at;
    p->reg[2] = v;
}
/* The bits of a byte in the low bits of eight colour numbers, the leftmost dot in the top one. */
#define DOTS(v)                                                                                    \
    (((v) & 128u) << 21 | ((v) & 64) << 18 | ((v) & 32) << 15 | ((v) & 16) << 12 |                 \
     ((v) & 8) << 9 | ((v) & 4) << 6 | ((v) & 2) << 3 | ((v) & 1))
#define DOTS4(v)  DOTS(v), DOTS((v) + 1), DOTS((v) + 2), DOTS((v) + 3)
#define DOTS16(v) DOTS4(v), DOTS4((v) + 4), DOTS4((v) + 8), DOTS4((v) + 12)
#define DOTS64(v) DOTS16(v), DOTS16((v) + 16), DOTS16((v) + 32), DOTS16((v) + 48)
static const uint32_t dots[256] = {DOTS64(0), DOTS64(64), DOTS64(128), DOTS64(192)};
static inline void eight(uint16_t *out, const uint16_t *rgb, uint32_t row)
{
    out[0] = rgb[row >> 28];
    out[1] = rgb[(row >> 24) & 15];
    out[2] = rgb[(row >> 20) & 15];
    out[3] = rgb[(row >> 16) & 15];
    out[4] = rgb[(row >> 12) & 15];
    out[5] = rgb[(row >> 8) & 15];
    out[6] = rgb[(row >> 4) & 15];
    out[7] = rgb[row & 15];
}
__attribute__((noinline)) static void background(pce_t *p, unsigned w)
{
    static const uint8_t shifts[] = {5, 6, 7, 7};
    unsigned shift = shifts[(p->reg[9] >> 4) & 3], y = p->scroll & (p->reg[9] & 64 ? 511 : 255);
    unsigned col = p->reg[7] >> 3, wrap = (1u << shift) - 1;
    const uint16_t *map = p->vram + ((y >> 3) << shift), *tiles = p->vram + (y & 7);
    uint16_t *out = p->pixels + 8 - (p->reg[7] & 7), *end = p->pixels + 8 + w;
    uint8_t *solid = p->solid + 2;
    uint16_t empty = p->rgb[0];
    for (; out < end; out += 8) {
        unsigned entry = map[col++ & wrap];
        const uint16_t *tile = tiles + ((entry & 2047) << 4);
        unsigned a = tile[0], b = tile[8], any = a | b;
        *solid++ = any | any >> 8;
        if (any)
            eight(out, p->rgb + ((entry >> 8) & 240),
                  dots[a & 255] | dots[a >> 8] << 1 | dots[b & 255] << 2 | dots[b >> 8] << 3);
        else
            out[0] = out[1] = out[2] = out[3] = out[4] = out[5] = out[6] = out[7] = empty;
    }
    solid[0] = solid[1] = 0;
}
static uint32_t turn(uint32_t row)
{
    row = row >> 16 | row << 16;
    row = ((row >> 8) & 0xff00ff) | (row & 0xff00ff) << 8;
    return ((row >> 4) & 0x0f0f0f0f) | (row & 0x0f0f0f0f) << 4;
}
/* Sprites from the first one to the last, so a dot belongs to the first that has it, even if the
 * background hides it. Without a line only the flags for too many and for a hit are found. */
__attribute__((noinline)) static void sprites(pce_t *p, unsigned y, unsigned w, uint16_t *line)
{
    unsigned cells = 0, skip = p->reg[7] & 7;
    bool narrow = (p->reg[9] & 12) == 4, hits = p->reg[5] & 1;
    /* The dots of sprite 0, the leftmost in bit 31, and where they are. */
    uint32_t zero = 0;
    int zero_x = 0;
    if (line)
        memset(p->taken, 0, (w / 32 + 2) * 4);
    for (unsigned half = 0; half < 2; half++)
        for (uint32_t left = p->bands[y >> 4][half]; left;) {
            unsigned n = __builtin_clz(left), i = half * 32 + n;
            left &= ~(0x80000000u >> n);
            const uint16_t *s = p->sat + i * 4;
            unsigned attr = s[3], h = heights[(attr >> 12) & 3], wide = (attr >> 8) & 1;
            unsigned row = y + 64 - (s[0] & 1023);
            if (row >= h)
                continue;
            if (attr & 32768)
                row = h - 1 - row;
            unsigned pattern = ((s[2] >> 1) & 1023) & ~((h / 16 - 1) * 2 + wide);
            for (unsigned cell = 0; cell <= wide; cell++) {
                if (cells++ == 16) {
                    if (p->reg[5] & 2)
                        p->status |= 2;
                    return;
                }
                if (!line && !(hits && (!i || zero)))
                    continue;
                /* Counted from dot -32. */
                unsigned x = (s[1] & 1023) + cell * 16;
                if (x <= 16 || x >= w + 32)
                    continue;
                unsigned part = pattern + (cell ^ (attr & 2048 ? wide : 0)) + 2 * (row >> 4);
                const uint16_t *data = p->vram + ((part * 64 + (row & 15)) & 32767);
                if (narrow && (s[2] & 1))
                    data += 32;
                unsigned a = data[0], b = data[16], c = narrow ? 0 : data[32], d = narrow ? 0 : data[48];
                unsigned mine = a | b | c | d;
                if (attr & 2048) {
                    mine = ((mine >> 1) & 0x5555) | (mine & 0x5555) << 1;
                    mine = ((mine >> 2) & 0x3333) | (mine & 0x3333) << 2;
                    mine = ((mine >> 4) & 0x0f0f) | (mine & 0x0f0f) << 4;
                    mine = mine >> 8 | (mine & 255) << 8;
                }
                if (x < 32)
                    mine &= 0xffffu >> (32 - x);
                if (x > w + 16)
                    mine &= 0xffff0000u >> (w + 32 - x);
                if (!mine)
                    continue;
                if (hits) {
                    int by = (int)x - zero_x;
                    if (!i) {
                        zero |= cell ? mine : mine << 16;
                        zero_x = (int)x - cell * 16;
                    } else if (by > -16 && by < 32 &&
                               mine & (by < 0 ? zero >> 16 >> -by : zero << by >> 16))
                        p->status |= 1;
                }
                if (!line)
                    continue;
                uint32_t *taken = p->taken + (x >> 5);
                unsigned at = x & 31, spill = at > 16 ? 48 - at : 0;
                unsigned before = taken[0] << at >> 16;
                if (spill)
                    before |= taken[1] >> spill;
                mine &= ~before;
                taken[0] |= mine << 16 >> at;
                if (spill)
                    taken[1] |= mine << spill;
                if (!(attr & 128)) {
                    unsigned from = x - 16 + skip; /* The two bytes in front are dots -16 to -1. */
                    const uint8_t *solid = p->solid + (from >> 3);
                    mine &= ~((solid[0] << 16 | solid[1] << 8 | solid[2]) >> (8 - (from & 7)));
                }
                mine &= 0xffff;
                if (!mine)
                    continue;
                uint32_t rows[2] = {dots[a >> 8] | dots[b >> 8] << 1 | dots[c >> 8] << 2 | dots[d >> 8] << 3,
                                    dots[a & 255] | dots[b & 255] << 1 | dots[c & 255] << 2 | dots[d & 255] << 3};
                if (attr & 2048) {
                    uint32_t right = turn(rows[0]);
                    rows[0] = turn(rows[1]);
                    rows[1] = right;
                }
                const uint16_t *rgb = p->rgb + 256 + ((attr & 15) << 4);
                uint16_t *out = line + x - 32;
                for (unsigned side = 0; side < 2; side++, out += 8) {
                    uint32_t now = side ? mine << 24 : mine >> 8 << 24;
                    if (now == 0xff000000)
                        eight(out, rgb, rows[side]);
                    else
                        while (now) {
                            unsigned j = __builtin_clz(now);
                            now &= ~(0x80000000u >> j);
                            out[j] = rgb[rows[side] << (j * 4) >> 28];
                        }
                }
            }
        }
}
void pce_video_line(pce_t *p, unsigned y, unsigned h, pce_line_t line)
{
    unsigned w = ((p->reg[11] & 127) + 1) * 8;
    uint16_t *pixels = p->pixels + 8; /* On a word, for a faster scaler. */
    if (line) {
        if (p->reg[5] & 128)
            background(p, w);
        else {
            for (unsigned x = 0; x < w; x++)
                pixels[x] = p->rgb[256];
            memset(p->solid, 0, w / 8 + 5);
        }
    }
    if (p->reg[5] & 64 && (line || p->reg[5] & 3))
        sprites(p, y, w, line ? pixels : NULL);
    if (line)
        line(p->user, y, w, h, pixels);
}
