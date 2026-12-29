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
    unsigned v = p->raw[n], r = (v >> 3) & 7, g = v >> 6, b = v & 7;
    if (p->vce & 128) {
        unsigned l = (299 * r + 587 * g + 114 * b) * 31 / 7000;
        p->rgb[n] = (l << 11) | (l << 6) | l;
    } else
        p->rgb[n] = (((31 * r + 3) / 7) << 11) | (g * 9 << 5) | ((31 * b + 3) / 7);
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
void pce_blank(pce_t *p, unsigned div)
{
    p->blank = true;
    if (p->reg[5] & 8)
        p->status |= 32;
    if (!p->dma && (p->sat_pending || (p->reg[15] & 16))) {
        for (unsigned i = 0; i < 256; i++)
            p->sat[i] = p->vram[(p->reg[19] + i) & 32767];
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
static void background(pce_t *p, unsigned w)
{
    static const uint8_t shifts[] = {5, 6, 7, 7};
    unsigned shift = shifts[(p->reg[9] >> 4) & 3], y = p->scroll & (p->reg[9] & 64 ? 511 : 255);
    unsigned col = p->reg[7] >> 3, skip = p->reg[7] & 7;
    for (unsigned x = 0; x < w; col++, skip = 0) {
        unsigned entry = p->vram[((y >> 3) << shift) | (col & ((1u << shift) - 1))];
        unsigned tile = ((entry & 2047) << 4) + (y & 7);
        unsigned a = p->vram[tile], b = p->vram[tile + 8];
        for (unsigned j = skip; j < 8 && x < w; j++) {
            unsigned lo = a >> (7 - j), hi = b >> (7 - j);
            unsigned n = (lo & 1) | ((lo >> 7) & 2) | ((hi & 1) << 2) | ((hi >> 5) & 8);
            p->pixels[x++] = n ? n | ((entry >> 8) & 240) : 0;
        }
    }
}
static void sprites(pce_t *p, unsigned y, unsigned w)
{
    static const uint8_t heights[] = {16, 32, 64, 64};
    unsigned cells = 0;
    for (unsigned i = 0; i < 256; i += 4) {
        const uint16_t *s = p->sat + i;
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
            unsigned part = pattern + (cell ^ (attr & 2048 ? wide : 0)) + 2 * (row >> 4);
            unsigned at = (part * 64 + (row & 15)) & 32767;
            bool narrow = (p->reg[9] & 12) == 4;
            if (narrow && (s[2] & 1))
                at += 32;
            unsigned a = p->vram[at], b = p->vram[at + 16], c = narrow ? 0 : p->vram[at + 32],
                     d = narrow ? 0 : p->vram[at + 48];
            for (unsigned j = 0; j < 16; j++) {
                unsigned x = (s[1] & 1023) - 32 + cell * 16 + j;
                if (x >= w)
                    continue;
                unsigned bit = attr & 2048 ? j : 15 - j;
                unsigned n = ((a >> bit) & 1) | (((b >> bit) & 1) << 1) | (((c >> bit) & 1) << 2) |
                             (((d >> bit) & 1) << 3);
                if (!n)
                    continue;
                unsigned old = p->pixels[x];
                if (old & 1024) {
                    if ((old & 2048) && (p->reg[5] & 1))
                        p->status |= 1;
                    continue;
                }
                unsigned col = (attr & 128) || !old ? 256 + ((attr & 15) << 4) + n : old;
                p->pixels[x] = col | 1024 | (i ? 0 : 2048);
            }
        }
    }
}
void pce_video_line(pce_t *p, unsigned y, unsigned h, pce_line_t line)
{
    unsigned w = ((p->reg[11] & 127) + 1) * 8;
    if (line && (p->reg[5] & 128))
        background(p, w);
    else
        memset(p->pixels, 0, w * 2);
    if (p->reg[5] & 64)
        sprites(p, y, w);
    if (line) {
        for (unsigned x = 0; x < w; x++) {
            unsigned n = p->pixels[x] & 511;
            p->pixels[x] = p->rgb[n || p->reg[5] & 128 ? n : 256];
        }
        line(p->user, y, w, h, p->pixels);
    }
}
