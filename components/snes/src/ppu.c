/* Scanline video. Register behaviour and layer priorities adapted from
 * Sol OS (emu/snes/src/ppu.rs). No SNES-sized framebuffer is allocated. */
#include "internal.h"

/* A colour in three fields of five bits, blue at 0, red at 11 and green at 22, so that one
 * addition or multiplication serves all three. GUARD has the bit above each field. LINE is the
 * format of a line, where green has six bits. A palette entry keeps the colour of the console in
 * the bits which LINE leaves free, five places up, beside the one that goes to the line. */
enum { FIELDS = 0x07c0f81f, GUARD = 0x08010020, LINE = 0x07e0f81f, ONES = 0x00400801 };

static inline uint32_t fields(unsigned c)
{
    return (c & 31) << 11 | ((c >> 10) & 31) | ((c << 17) & 0x07c00000);
}
/* (v * level + 7) / 15 in every field, then green with its top bit below it. */
static inline uint32_t shown(uint32_t c, unsigned level)
{
    if (level != 15) {
        uint32_t n = c * level + 7 * ONES;
        uint32_t m = n + ((n >> 4) & FIELDS);
        c = ((n + ((m >> 4) & FIELDS) + ONES) >> 4) & FIELDS;
    }
    return c | ((c >> 5) & 0x00200000);
}
static uint32_t entry(uint32_t c, unsigned level)
{
    return c << 5 | shown(c, level);
}
static unsigned colour(const snes_ppu_t *p, unsigned i)
{
    uint32_t c = p->palette[i] >> 5;
    return ((c >> 11) & 31) | ((c >> 17) & 0x3e0) | (c & 31) << 10;
}

static unsigned vaddr(const snes_ppu_t *p)
{
    unsigned v = p->va, mode = (p->regs[0x15] >> 2) & 3;
    if (mode) {
        unsigned n = mode + 4, mask = (1u << n) - 1;
        v = (v & ~((mask << 3) | 7)) | ((v & mask) << 3) | ((v >> n) & 7);
    }
    return v * 2 & 65535;
}
static void advance(snes_t *s, unsigned high, bool prefetch)
{
    snes_ppu_t *p = &s->ppu;
    if (high != (p->regs[0x15] >> 7))
        return;
    if (prefetch)
        p->read_buffer = half(s->vram + vaddr(p));
    static const unsigned step[] = {1, 32, 128, 128};
    p->va += step[p->regs[0x15] & 3];
}
static unsigned object(snes_ppu_t *p)
{
    unsigned at = p->oa;
    p->oa = (at + 1) & 1023;
    return at < 512 ? at : 512 + (at & 31);
}
void snes_ppu_write(snes_t *s, unsigned r, uint8_t v)
{
    snes_ppu_t *p = &s->ppu;
    if (r > 0x33)
        return;
    if (r == 1 && ((p->regs[1] ^ v) & 224))
        p->sorted = false;
    p->regs[r] = v;
    if (r == 0x18 || r == 0x19) {
        s->vram[vaddr(p) + (r & 1)] = v;
        advance(s, r & 1, false);
    } else if (r == 2 || r == 3)
        p->oa = 2 * (word(p->regs + 2) & 511);
    else if (r == 4) {
        unsigned i = object(p);
        p->sorted = false;
        if (i >= 512)
            p->oam[i] = v;
        else if (i & 1) {
            p->oam[i - 1] = p->object_low;
            p->oam[i] = v;
        } else
            p->object_low = v;
    } else if (r >= 13 && r <= 20) {
        unsigned n = r - 13;
        if (n < 2) {
            p->matrix[6 + n] = (v << 8) | p->prev7;
            p->prev7 = v;
        }
        p->scroll[n] = (v << 8) | ((n & 1) ? p->prev : (p->prev & 248) | ((p->scroll[n] >> 8) & 7));
        p->prev = v;
    } else if (r == 0x16 || r == 0x17) {
        p->va = r == 0x16 ? (p->va & 0xff00) | v : (p->va & 255) | (v << 8);
        p->read_buffer = half(s->vram + vaddr(p));
    } else if (r >= 0x1b && r <= 0x20) {
        p->matrix[r - 0x1b] = (v << 8) | p->prev7;
        p->prev7 = v;
    } else if (r == 0x21)
        p->ca = 2 * v;
    else if (r == 0x22) {
        if (p->ca & 1)
            p->palette[p->ca >> 1] =
                entry(fields((v & 127) << 8 | p->colour_low), p->level);
        else
            p->colour_low = v;
        p->ca = (p->ca + 1) & 511;
    } else if (r == 0x32) {
        for (int i = 0; i < 3; i++)
            if (v & (32 << i))
                p->fixed = (p->fixed & ~(31 << (5 * i))) | ((v & 31) << (5 * i));
    }
}

uint8_t snes_ppu_read(snes_t *s, unsigned r)
{
    snes_ppu_t *p = &s->ppu;
    switch (r) {
    case 0x34:
    case 0x35:
    case 0x36:
        return ((int16_t)p->matrix[0] * (int8_t)(p->matrix[1] >> 8)) >> ((r - 0x34) * 8);
    case 0x37:
        p->latched_h = s->cycles * 2;
        p->latched_v = s->line;
        p->regs[63] |= 64;
        break;
    case 0x38:
        return p->oam[object(p)];
    case 0x39:
    case 0x3a: {
        unsigned v = p->read_buffer;
        advance(s, r - 0x39, true);
        return r == 0x39 ? v : v >> 8;
    }
    case 0x3b: {
        unsigned v = colour(p, p->ca >> 1) >> (8 * (p->ca & 1));
        p->ca = (p->ca + 1) & 511;
        return v;
    }
    case 0x3c:
        p->h_high = !p->h_high;
        return p->h_high ? p->latched_h : p->latched_h >> 8;
    case 0x3d:
        p->v_high = !p->v_high;
        return p->v_high ? p->latched_v : p->latched_v >> 8;
    case 0x3e:
        return p->regs[62] | 1;
    case 0x3f: {
        unsigned prev = p->regs[63];
        p->regs[63] &= ~64;
        p->v_high = p->h_high = false;
        return prev | 3 | (s->pal ? 16 : 0);
    }
    }
    return s->open_bus;
}

/* One bit for each dot of a line, the left one in bit 7 of a byte. Four bytes on either side of
 * the 32 take what tiles and sprites have beyond the edges. */
enum { ROW = 8 };
typedef struct {
    uint32_t w[1 + ROW + 1];
} row_t;
/* One byte of palette for each dot, with two words on either side. Zero is no dot at all. */
enum { DOTS = 2 + 64 + 2 };
/* The 33 tiles of a layer and a note on their priorities. They live among the words of a line. */
typedef uint16_t __attribute__((may_alias)) tile_t;

typedef struct {
    const snes_t *s;
    const uint8_t *r;
    unsigned y, mode;
    uint32_t *object, *spare;    /* The dots of the sprites and of a layer made apart. */
    row_t inside[2];             /* The two windows. */
    row_t rank[4], bright;       /* Sprites by priority, and those that take part in colour math. */
    uint8_t ranks, ready;        /* Priorities with a sprite here, layers that have their tiles. */
    tile_t (*tiles)[34];
    row_t *seven;                /* Mode 7: any dot, and the two halves of EXTBG. */
} line_t;

/* Four bits to four bytes of 0 or 1, the left dot in the lowest byte, then the mirror image. */
static const uint32_t spread[32] = {
    0x00000000, 0x01000000, 0x00010000, 0x01010000, 0x00000100, 0x01000100, 0x00010100, 0x01010100,
    0x00000001, 0x01000001, 0x00010001, 0x01010001, 0x00000101, 0x01000101, 0x00010101, 0x01010101,
    0x00000000, 0x00000001, 0x00000100, 0x00000101, 0x00010000, 0x00010001, 0x00010100, 0x00010101,
    0x01000000, 0x01000001, 0x01000100, 0x01000101, 0x01010000, 0x01010001, 0x01010100, 0x01010101,
};
static inline uint32_t cover(unsigned four)
{
    uint32_t v = spread[four];
    return (v << 8) - v;
}
/* The four planes of a row are in two words of 16 bits. */
static inline uint32_t left(const uint32_t *t, unsigned lo, unsigned hi)
{
    return t[(lo >> 4) & 15] + 2 * (t[lo >> 12] + 2 * (t[(hi >> 4) & 15] + 2 * t[hi >> 12]));
}
static inline uint32_t right(const uint32_t *t, unsigned lo, unsigned hi)
{
    return t[lo & 15] + 2 * (t[(lo >> 8) & 15] + 2 * (t[hi & 15] + 2 * t[(hi >> 8) & 15]));
}
static inline unsigned nibbles(unsigned v)
{
    return (v & 0x0f0f) << 4 | ((v >> 4) & 0x0f0f);
}
static unsigned mirror(unsigned v)
{
    v = nibbles(v);
    v = (v & 0x33) << 2 | ((v >> 2) & 0x33);
    return (v & 0x55) << 1 | ((v >> 1) & 0x55);
}
/* Add eight dots at a place that is no multiple of four. Nothing is there yet. */
static inline void add8(uint32_t *to, unsigned shift, uint32_t a, uint32_t b)
{
    to[0] |= a << shift;
    to[1] |= b << shift | (a >> 1) >> (31 - shift);
    to[2] |= (b >> 1) >> (31 - shift);
}

static void span(row_t *row, unsigned from, unsigned to)
{
    memset(row, 0, sizeof *row);
    if (from > to)
        return;
    uint8_t *b = (uint8_t *)(row->w + 1);
    memset(b + from / 8, 255, to / 8 - from / 8 + 1);
    b[from / 8] &= 255 >> (from & 7);
    b[to / 8] &= 255 << (7 - (to & 7));
}
/* The dots inside the window of a layer, or false where it has none. */
static bool window(const line_t *l, unsigned layer, uint32_t *out)
{
    unsigned cfg = (l->r[0x23 + layer / 2] >> ((layer & 1) * 4)) & 15;
    if (!(cfg & 10))
        return false;
    uint32_t flip_a = -(cfg & 1), flip_b = -((cfg >> 2) & 1);
    unsigned logic = (l->r[0x2a + layer / 4] >> (2 * (layer & 3))) & 3;
    for (unsigned i = 0; i < ROW; i++) {
        uint32_t a = l->inside[0].w[1 + i] ^ flip_a, b = l->inside[1].w[1 + i] ^ flip_b;
        if (!(cfg & 2))
            a = b;
        else if (cfg & 8)
            a = !logic ? a | b : logic == 1 ? a & b : logic == 2 ? a ^ b : ~(a ^ b);
        out[i] = a;
    }
    return true;
}

/* A bit for each dot of a layer made apart: not zero after the mask. */
static void gather(const uint32_t *dots, row_t *row, uint32_t keep)
{
    uint8_t *to = (uint8_t *)(row->w + 1);
    for (unsigned i = 2; i < 66; i += 2) {
        uint32_t a = dots[i] & keep, b = dots[i + 1] & keep;
        a = (((a & 0x7f7f7f7f) + 0x7f7f7f7f) | a) >> 7 & 0x01010101;
        b = (((b & 0x7f7f7f7f) + 0x7f7f7f7f) | b) >> 7 & 0x01010101;
        *to++ = ((a * 0x08040201) >> 20 & 0xf0) | ((b * 0x08040201) >> 24 & 15);
    }
}
/* Take the dots of a layer made apart where nothing hides them. */
static void merge(uint32_t *out, row_t *taken, const row_t *hidden, const uint32_t *dots,
                  const row_t *row, uint32_t keep)
{
    out += 2;
    dots += 2;
    for (unsigned i = 1; i <= ROW; i++, out += 8, dots += 8) {
        uint32_t bits = row->w[i] & ~hidden->w[i];
        taken->w[i] |= bits;
        for (unsigned at = 0; bits; at += 2, bits >>= 8) {
            out[at] |= dots[at] & cover((bits >> 4) & 15) & keep;
            out[at + 1] |= dots[at + 1] & cover(bits & 15) & keep;
        }
    }
}

static const uint8_t depth[8][4] = {{2, 2, 2, 2}, {4, 4, 2, 0}, {4, 4}, {8, 4},
                                    {8, 2},       {4, 2},       {4},    {0}};

/* Column of eight dots of a layer: the word of the map, with the number of the eight by eight
 * tile that lies there also when tiles are larger. */
static unsigned tile_at(const line_t *l, unsigned map, unsigned row, unsigned column, bool wide,
                        unsigned below)
{
    unsigned tx = wide ? column >> 1 : column;
    unsigned at = row + 2 * (tx & 31) + ((map & 1) && (tx & 32) ? 2048 : 0);
    unsigned tile = half(l->s->vram + (at & 65534));
    unsigned add = wide ? (column ^ (tile >> 14)) & 1 : 0;
    if (below & 32)
        add += (below ^ (tile >> 11)) & 16;
    return add ? (tile & 0xfc00) | ((tile + add) & 1023) : tile;
}

/* The 33 columns on the line, as tile_at() gives them. Up to the end of a map of 32 the words
 * follow one another, and one word has two columns of a large tile. */
static unsigned columns(const uint8_t *vram, tile_t *tiles, unsigned map, unsigned row,
                        unsigned column, unsigned below, unsigned *all)
{
    unsigned any = 0, both = 65535, wide = below >> 5, tx = column >> wide;
    tile_t *end = tiles + 33;
    while (tiles < end) {
        unsigned at = row + 2 * (tx & 31) + ((map & 1) && (tx & 32) ? 2048 : 0);
        const uint8_t *from = vram + (at & 65534), *last = from + 64 - 2 * (tx & 31);
        for (; from < last && tiles < end; from += 2) {
            unsigned tile = half(from);
            any |= tile;
            both &= tile;
            if (wide) {
                unsigned first = tile + ((below ^ (tile >> 11)) & 16) + ((tile >> 14) & 1);
                tile &= 0xfc00;
                if (!(column & 1)) {
                    *tiles++ = tile | (first & 1023);
                    if (tiles == end)
                        break;
                }
                column = 0;
                /* The tile number may be odd, so the other half is one more or one less. */
                *tiles++ = tile | ((first + (tile & 16384 ? -1 : 1)) & 1023);
            } else
                *tiles++ = tile;
        }
        tx = (tx & ~31) + 32;
    }
    *all = both;
    return any;
}

/* The columns of one priority, `want` as in the word of the map. `start` is the row in tile 0. */
static __attribute__((noinline)) void dots8(const uint8_t *vram, const tile_t *tiles,
                                            uint32_t *out, row_t *taken, const row_t *hidden,
                                            unsigned start, unsigned fine, unsigned bits,
                                            unsigned want, unsigned tint)
{
    /* The first `fine` dots of a column lie in the byte before. */
    const uint8_t *hide = (const uint8_t *)hidden + 3;
    uint8_t *take = (uint8_t *)taken + 3;
    unsigned blank = 65536; /* The last empty one: they come in rows. */
    out += (8 - fine) >> 2;
    for (const tile_t *end = tiles + 33; tiles < end; hide++, take++, out += 2) {
        unsigned tile = *tiles++;
        if (tile == blank || ((tile ^ want) & 8192))
            continue;
        unsigned dots = ~((hide[0] << 8 | hide[1]) >> fine) & 255;
        if (!dots)
            continue;
        unsigned at = (start + (tile & 1023) * 8 * bits) & 65535;
        const uint8_t *from = vram + (tile & 32768 ? at ^ 14 : at);
        unsigned lo = half(from), hi = bits > 2 ? half(from + 16) : 0;
        unsigned some = lo | hi;
        if (bits == 8)
            some |= half(from + 32) | half(from + 48);
        some = (some | some >> 8) & 255;
        if (!some) {
            blank = tile;
            continue;
        }
        const uint32_t *t = spread;
        if (tile & 16384) {
            t += 16;
            lo = nibbles(lo);
            hi = nibbles(hi);
            some = mirror(some);
        }
        dots &= some;
        if (!dots)
            continue;
        uint32_t a = left(t, lo, hi), b = right(t, lo, hi);
        if (bits == 8) {
            lo = half(from + 32);
            hi = half(from + 48);
            if (tile & 16384) {
                lo = nibbles(lo);
                hi = nibbles(hi);
            }
            a += left(t, lo, hi) << 4;
            b += right(t, lo, hi) << 4;
        } else {
            uint32_t under = ((((tile >> 10) & 7) << bits) + tint) * 0x01010101;
            a += under;
            b += under;
        }
        if (dots != 255) {
            a &= cover(dots >> 4);
            b &= cover(dots & 15);
        }
        add8(out, 8 * (-fine & 3), a, b);
        dots <<= fine;
        take[0] |= dots >> 8;
        take[1] |= dots;
    }
}

/* The tiles of a layer on this line with one priority. */
static void tiled(line_t *l, uint32_t *out, row_t *taken, const row_t *hidden, unsigned layer,
                  unsigned high)
{
    const snes_ppu_t *p = &l->s->ppu;
    const uint8_t *r = l->r, *vram = l->s->vram;
    unsigned bits = depth[l->mode][layer], map = r[7 + layer];
    unsigned base = ((r[11 + layer / 2] >> ((layer & 1) * 4)) & 15) * 8192;
    unsigned mosaic = r[6] & (1 << layer) ? (r[6] >> 4) + 1 : 1;
    unsigned sy = l->y - (mosaic > 1 ? l->y % mosaic : 0) + 1 + p->scroll[2 * layer + 1];
    bool half_dots = l->mode == 5 || l->mode == 6, tall = r[5] & (16 << layer);
    unsigned ty = tall ? sy >> 4 : sy >> 3;
    /* For tile_at: bit 5 for tiles of sixteen lines, bit 4 for the lower half. */
    unsigned below = tall ? 32 | (sy & 8) << 1 : 0;
    unsigned row = (map & 252) * 512 + 64 * (ty & 31);
    if ((map & 2) && (ty & 32))
        row += (map & 1) ? 4096 : 2048;
    unsigned tint = l->mode ? 0 : 32 * layer, scroll = p->scroll[2 * layer];
    sy = (sy & 7) * 2;
    row_t own;

    if (half_dots) {
        /* Every second dot of a layer of 512. */
        uint8_t *to = (uint8_t *)(l->spare + 2);
        unsigned lo = 0, hi = 0, tile = 0;
        for (unsigned x = 0; x < 256; x++) {
            unsigned sx = 2 * (x + scroll), dot = sx & 7;
            if (!x || !dot) {
                tile = tile_at(l, map, row, sx >> 3, true, below);
                unsigned at = base + (tile & 1023) * 8 * bits + (sy ^ (tile & 32768 ? 14 : 0));
                bool wanted = ((tile >> 13) & 1) == high;
                lo = wanted ? half(vram + (at & 65534)) : 0;
                hi = wanted && bits > 2 ? half(vram + ((at + 16) & 65534)) : 0;
            }
            if (!(tile & 16384))
                dot ^= 7;
            unsigned u = lo >> dot, v = hi >> dot;
            unsigned c = (u & 1) | ((u >> 7) & 2) | (v & 1) << 2 | ((v >> 5) & 8);
            to[x] = c ? c + (((tile >> 10) & 7) << bits) : 0;
        }
    } else {
        tile_t *tiles = l->tiles[layer];
        if (!(l->ready & (1 << layer))) {
            unsigned all = 65535;
            unsigned any = columns(l->s->vram, tiles, map, row, scroll >> 3, below, &all);
            tiles[33] = (any & 8192 ? 2 : 0) | (all & 8192 ? 0 : 1);
            l->ready |= 1 << layer;
        }
        if (!(tiles[33] & (1 << high)))
            return;
        uint32_t *to = out;
        if (mosaic > 1) {
            to = memset(l->spare, 0, DOTS * sizeof *out);
            memset(&own, 0, sizeof own);
            own.w[0] = own.w[1 + ROW] = ~0u;
        }
        dots8(vram, tiles, to, mosaic > 1 ? &own : taken, mosaic > 1 ? &own : hidden,
              base + sy, scroll & 7, bits, high << 13, tint);
        if (mosaic == 1)
            return;
    }
    if (mosaic > 1) {
        uint8_t *dot = (uint8_t *)(l->spare + 2);
        for (unsigned x = 0; x < 256; x += mosaic)
            memset(dot + x, dot[x], mosaic < 256 - x ? mosaic : 256 - x);
    }
    gather(l->spare, &own, ~0u);
    merge(out, taken, hidden, l->spare, &own, ~0u);
}

static int sign13(int a)
{
    return ((a & 8191) ^ 4096) - 4096;
}
static int clip10(int a)
{
    return (a & 8192) ? (a | ~1023) : (a & 1023);
}
/* Mode 7 goes to the spare dots once and serves both screens and both backgrounds. */
static void affine(line_t *l)
{
    const uint8_t *r = l->r, *vram = l->s->vram;
    const uint16_t *m = l->s->ppu.matrix;
    int a = (int16_t)m[0], b = (int16_t)m[1], c = (int16_t)m[2], d = (int16_t)m[3];
    int cx = sign13(m[4]), cy = sign13(m[5]);
    int dx = clip10(sign13(m[6]) - cx), dy = clip10(sign13(m[7]) - cy);
    int y = l->y + 1;
    if (r[26] & 2)
        y = 255 - y;
    int u = ((a * dx) & ~63) + ((b * dy) & ~63) + ((b * y) & ~63) + cx * 256;
    int v = ((c * dx) & ~63) + ((d * dy) & ~63) + ((d * y) & ~63) + cy * 256;
    if (r[26] & 1) {
        u += 255 * a;
        v += 255 * c;
        a = -a;
        c = -c;
    }
    uint8_t *to = (uint8_t *)(l->spare + 2), *end = to + 256;
    bool edge = r[26] & 128, fill = r[26] & 64;
    for (; to < end; to++, u += a, v += c) {
        unsigned tile = 0;
        if (!edge || !((u | v) >> 18))
            tile = vram[((v >> 3) & 0x7f00) | ((u >> 10) & 0xfe)];
        else if (!fill) {
            *to = 0;
            continue;
        }
        *to = vram[tile * 128 + ((v >> 4) & 0x70) + ((u >> 7) & 14) + 1];
    }
    gather(l->spare, &l->seven[0], ~0u);
    if (r[51] & 64) {
        gather(l->spare, &l->seven[1], 0x7f7f7f7f);
        gather(l->spare, &l->seven[2], 0x80808080);
        for (unsigned i = 1; i <= ROW; i++) {
            uint32_t some = l->seven[1].w[i], high = l->seven[2].w[i];
            l->seven[1].w[i] = some & ~high;
            l->seven[2].w[i] = some & high;
        }
    }
}

static const uint8_t widths[8][2] = {{8, 16},  {8, 32},  {8, 64},  {16, 32},
                                     {16, 64}, {32, 64}, {16, 32}, {16, 32}};
static unsigned height(unsigned size, unsigned w)
{
    return size == 6 ? w * 2 : size == 7 ? 32 : w;
}
/* The sprites that touch each band of eight lines, sprite 0 in the top bit of the first word. */
static void sort_objects(snes_ppu_t *p)
{
    unsigned size = p->regs[1] >> 5;
    memset(p->bands, 0, sizeof p->bands);
    for (unsigned i = 0; i < 128; i++) {
        const uint8_t *o = p->oam + 4 * i;
        unsigned high = (p->oam[512 + i / 4] >> ((i & 3) * 2)) & 3;
        unsigned w = widths[size][high >> 1], x = o[0] + 256 * (high & 1);
        if (x > 256 && x + w <= 512)
            continue;
        for (unsigned band = o[1] >> 3, last = (o[1] + height(size, w) - 1) >> 3; band <= last;
             band++)
            if ((band & 31) < 28)
                p->bands[band & 31][i >> 5] |= 0x80000000u >> (i & 31);
    }
    p->sorted = true;
}
static void sliver(line_t *l, row_t *taken, const uint8_t *o, unsigned x, unsigned at)
{
    const uint8_t *vram = l->s->vram;
    unsigned lo = half(vram + (at & 65534)), hi = half(vram + ((at + 16) & 65534));
    unsigned dots = lo | hi, attr = o[3];
    dots = (dots | dots >> 8) & 255;
    if (!dots)
        return;
    const uint32_t *t = spread;
    if (attr & 64) {
        t += 16;
        lo = nibbles(lo);
        hi = nibbles(hi);
        dots = mirror(dots);
    }
    /* The dots start in the byte before k + 1 unless fine is 0, as in tiled(). */
    unsigned k = (x + 7) >> 3, fine = -x & 7;
    uint8_t *take = (uint8_t *)taken + 3 + k;
    dots &= ~((take[0] << 8 | take[1]) >> fine);
    if (!dots)
        return;
    uint32_t under = (128 + ((attr >> 1) & 7) * 16) * 0x01010101u;
    add8(l->object + ((x + 8) >> 2), 8 * (x & 3), (left(t, lo, hi) + under) & cover(dots >> 4),
         (right(t, lo, hi) + under) & cover(dots & 15));
    unsigned rank = (attr >> 4) & 3, both = dots << fine;
    uint8_t *mine = (uint8_t *)&l->rank[rank] + 3 + k;
    take[0] |= both >> 8;
    take[1] |= both;
    mine[0] |= both >> 8;
    mine[1] |= both;
    if (attr & 8) {
        uint8_t *bright = (uint8_t *)&l->bright + 3 + k;
        bright[0] |= both >> 8;
        bright[1] |= both;
    }
    l->ranks |= 1 << rank;
}
static void objects(snes_t *s, line_t *l)
{
    snes_ppu_t *p = &s->ppu;
    if (!p->sorted)
        sort_objects(p);
    const uint32_t *band = p->bands[l->y >> 3];
    if (!(band[0] | band[1] | band[2] | band[3]))
        return;
    unsigned sel = p->regs[1], size = sel >> 5;
    unsigned first = (p->regs[3] & 128) ? (p->oa >> 2) & 127 : 0;
    unsigned count = 0, slivers = 0;
    row_t taken;
    memset(l->object, 0, DOTS * sizeof *l->object);
    memset(l->rank, 0, sizeof l->rank + sizeof l->bright);
    memset(&taken, 0, sizeof taken);
    /* From the first sprite round to the one before it. */
    for (unsigned n = 0; n < 5; n++) {
        unsigned at = ((first >> 5) + n) & 3;
        uint32_t left = band[at], from = 0xffffffffu >> (first & 31);
        left &= !n ? from : n == 4 ? ~from : 0xffffffffu;
        while (left) {
            unsigned bit = __builtin_clz(left), i = 32 * at + bit;
            left &= ~(0x80000000u >> bit);
            const uint8_t *o = p->oam + 4 * i;
            unsigned high = (p->oam[512 + i / 4] >> ((i & 3) * 2)) & 3;
            unsigned w = widths[size][high >> 1], h = height(size, w);
            unsigned y = (l->y - o[1]) & 255;
            if (y >= h)
                continue;
            unsigned x = o[0] + 256 * (high & 1), attr = o[3];
            if (++count > 32) {
                p->regs[62] |= 64;
                return;
            }
            if (attr & 128)
                y = h - 1 - y;
            unsigned base =
                (sel & 7) * 16384 + ((attr & 1) ? (((sel >> 3) & 3) + 1) * 8192 : 0) + 2 * (y & 7);
            unsigned line = o[2] + (y / 8) * 16;
            for (unsigned block = 0; block < w; block += 8) {
                unsigned sx = (x + block) & 511;
                if (x != 256 && sx >= 256 && sx <= 504)
                    continue;
                if (++slivers > 34) {
                    p->regs[62] |= 128;
                    return;
                }
                if (sx >= 256 && sx <= 504)
                    continue;
                unsigned tx = attr & 64 ? w - 8 - block : block;
                unsigned tile = (line & 240) | ((o[2] + tx / 8) & 15);
                sliver(l, &taken, o, sx > 504 ? sx - 512 : sx, base + 32 * tile);
            }
        }
    }
}

/* What lies in front of what, from the front. A background has its number and 8 for tiles of
 * high priority, a sprite has 4 and its priority times 8. */
enum { S0 = 4, S1 = 12, S2 = 20, S3 = 28, HI = 8, END = 255 };
static const uint8_t order[4][14] = {
    {S3, 0 | HI, 1 | HI, S2, 0, 1, S1, 2 | HI, 3 | HI, S0, 2, 3, END},
    {2 | HI, S3, 0 | HI, 1 | HI, S2, 0, 1, S1, S0, 2, END},
    {S3, 0 | HI, S2, 1 | HI, S1, 0, S0, 1, END},
    {S3, S2, 1 | HI, S1, 0, S0, 1, END},
};

/* One screen, from the front to the back until every dot is taken. `math` gets the dots of the
 * layers that take part in colour math. */
static void screen(line_t *l, uint32_t *out, row_t *taken, unsigned sub, row_t *math)
{
    const uint8_t *r = l->r;
    unsigned layers = r[44 + sub], masks = r[46 + sub], mode = l->mode;
    memset(out, 0, DOTS * sizeof *out);
    taken->w[0] = taken->w[1 + ROW] = ~0u;
    const uint8_t *next = order[mode == 7 ? 3 : mode > 1 ? 2 : (r[5] & 15) == 9];
    for (; *next != END; next++) {
        unsigned layer = *next & 7, high = *next >> 3;
        if (!(layers & (1 << layer)))
            continue;
        if (layer == 4 ? !(l->ranks & (1 << high)) : mode != 7 && !depth[mode][layer])
            continue;
        if (mode == 7 && layer == 1 && !(r[51] & 64))
            continue;
        row_t hidden = *taken;
        uint32_t mask[ROW];
        if ((masks & (1 << layer)) && window(l, layer, mask))
            for (unsigned i = 0; i < ROW; i++)
                hidden.w[1 + i] |= mask[i];
        if (layer == 4)
            merge(out, taken, &hidden, l->object, &l->rank[high], ~0u);
        else if (mode != 7)
            tiled(l, out, taken, &hidden, layer, high);
        else {
            if (!l->ready)
                affine(l);
            l->ready = 1;
            merge(out, taken, &hidden, l->spare, &l->seven[layer ? 1 + high : 0],
                  layer ? 0x7f7f7f7f : ~0u);
        }
        uint32_t full = ~0u;
        bool mixed = math && (r[49] & (1 << layer));
        for (unsigned i = 1; i <= ROW; i++) {
            uint32_t now = taken->w[i];
            full &= now;
            if (mixed)
                math->w[i] |= now & ~hidden.w[i] & (layer == 4 ? l->bright.w[i] : ~0u);
        }
        if (full == ~0u)
            return;
    }
}

/* Where colour math or the black of the main screen is off, by two bits of CGWSEL. */
static uint32_t blocked(unsigned select, uint32_t inside)
{
    return select == 3 ? ~0u : select == 2 ? inside : select == 1 ? ~inside : 0;
}

typedef struct {
    const uint32_t *palette;
    uint32_t fixed;
    unsigned level;
    bool subtract, half, half_fixed;
} math_t;
/* Eight dots of which some are mixed with the other screen or with the fixed colour. */
static void mixed8(const math_t *m, uint32_t *out, const uint32_t *dots, const uint32_t *other,
                   unsigned mix, unsigned black, unsigned use)
{
    uint32_t a = dots[0], b = other[0];
    for (unsigned bit = 128; bit; bit >>= 1, a >>= 8, b >>= 8) {
        if (bit == 8) {
            a = dots[1];
            b = other[1];
        }
        uint32_t c = m->palette[a & 255], sum = c & LINE;
        bool clip = black & bit;
        if (clip)
            sum = 0;
        if (mix & bit) {
            c = clip ? 0 : (c >> 5) & FIELDS;
            uint32_t d = m->fixed;
            bool half = m->half_fixed;
            if (use & bit) {
                d = (m->palette[b & 255] >> 5) & FIELDS;
                half = m->half;
            }
            uint32_t over;
            if (m->subtract) {
                c = (c | GUARD) - d;
                over = c & GUARD; /* Fields that did not go below zero. */
                c &= over - (over >> 5);
            } else {
                c += d;
                over = c & GUARD;
                if (!half || clip)
                    c |= over - (over >> 5);
            }
            if (half && !clip)
                c >>= 1;
            sum = shown(c & FIELDS, m->level);
        }
        *out++ = sum;
    }
}

void snes_render(snes_t *s, unsigned y, snes_line_t output, void *user)
{
    snes_ppu_t *p = &s->ppu;
    const uint8_t *r = p->regs;
    /* The dots of the main screen lie at the end and are read before the line reaches them. The
     * sprites, the spare dots and the tiles are done with by then. */
    uint32_t line[4 * DOTS], *main = line + 3 * DOTS;
    unsigned level = r[0] & 15, math = r[49] & 63, control = r[48];
    if ((r[0] & 128) || !level) {
        memset(line, 0, SNES_WIDTH * sizeof *line);
        output(user, y, line);
        return;
    }
    if (p->level != level) {
        for (unsigned i = 0; i < 256; i++)
            p->palette[i] = entry((p->palette[i] >> 5) & FIELDS, level);
        p->level = level;
    }
    line_t l;
    l.s = s;
    l.r = r;
    l.y = y;
    l.mode = r[5] & 7;
    l.object = line;
    l.spare = line + DOTS;
    l.tiles = (tile_t(*)[34])(line + 2 * DOTS);
    l.seven = (row_t *)(line + 2 * DOTS);
    l.ranks = l.ready = 0;
    bool blend = (control & 2) && math;
    if ((r[44] | (blend ? r[45] : 0)) & 16)
        objects(s, &l);
    if ((r[0x23] | r[0x24] | r[0x25]) & 0xaa) {
        span(&l.inside[0], r[0x26], r[0x27]);
        span(&l.inside[1], r[0x28], r[0x29]);
    }
    row_t taken, mix, black;
    memset(&taken, 0, sizeof taken);
    memset(&mix, 0, sizeof mix);
    screen(&l, main, &taken, 0, math ? &mix : NULL);

    uint32_t some = 0, dark = 0;
    if (!(control & 240) || !window(&l, 5, black.w + 1))
        memset(&black, 0, sizeof black);
    for (unsigned i = 0; (math || (control & 192)) && i < ROW; i++) {
        uint32_t v = mix.w[1 + i], inside = black.w[1 + i];
        if (math & 32)
            v |= ~taken.w[1 + i];
        some |= mix.w[1 + i] = v & ~blocked((control >> 4) & 3, inside);
        dark |= black.w[1 + i] = blocked(control >> 6, inside);
    }
    math_t m = {p->palette, fields(p->fixed), level, r[49] & 128, r[49] & 64,
                (r[49] & 64) && !(control & 2)};
    /* Adding or taking away black changes nothing. */
    if (!blend && !m.fixed && !m.half)
        some = 0;
    /* The other screen is needed only where it is mixed in, the rest counts as taken. */
    uint32_t other[DOTS];
    const uint32_t *second = main + 2;
    row_t *use = &taken;
    memset(use, 0, sizeof *use);
    if (some && blend) {
        for (unsigned i = 1; i <= ROW; i++)
            use->w[i] = ~mix.w[i];
        screen(&l, other, use, 1, NULL);
        second = other + 2;
        some = 0;
        for (unsigned i = 1; i <= ROW; i++) {
            use->w[i] &= mix.w[i];
            if (!m.fixed)
                mix.w[i] = use->w[i];
            some |= mix.w[i];
        }
    }
    const uint32_t *palette = p->palette, *from = main + 2;
    const uint8_t *mix8 = (const uint8_t *)(mix.w + 1), *black8 = (const uint8_t *)(black.w + 1);
    const uint8_t *use8 = (const uint8_t *)(use->w + 1);
    bool plain = !some && !dark;
    uint32_t *out = line;
    for (unsigned i = 0; i < 32; i++, from += 2, out += 8) {
        unsigned mixed = plain || !some ? 0 : mix8[i], clip = plain ? 0 : black8[i];
        if (mixed | clip) {
            mixed8(&m, out, from, second + 2 * i, mixed, clip, use8[i]);
            continue;
        }
        uint32_t a = from[0], b = from[1];
        out[0] = palette[a & 255] & LINE;
        out[1] = palette[(a >> 8) & 255] & LINE;
        out[2] = palette[(a >> 16) & 255] & LINE;
        out[3] = palette[a >> 24] & LINE;
        out[4] = palette[b & 255] & LINE;
        out[5] = palette[(b >> 8) & 255] & LINE;
        out[6] = palette[(b >> 16) & 255] & LINE;
        out[7] = palette[b >> 24] & LINE;
    }
    output(user, y, line);
}
