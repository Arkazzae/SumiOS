/* Compose one line from the back to the front. Sprites are sorted among themselves
 * first. A line without blending needs one colour a dot. With blending each dot also
 * keeps its layer and the dot below it. */
#include "internal.h"
enum { OBJ = 16, BACK = 32, ALL = 63, SEMI = 32768, WIDTH = 240, NONE = 255 };
typedef struct {
    /* With blending: the colour, SEMI and the layer from bit 16. The colours of the line
     * then come to lie over the dots that are done. */
    _Alignas(16) union {
        half_t row[WIDTH];
        word_t top[WIDTH];
    };
    /* A sprite has its order in the top byte. */
    uint32_t below[WIDTH], obj[WIDTH];
    _Alignas(16) uint8_t window[WIDTH];
    bool semi, deep;
    uint8_t all, some; /* layers that every dot shows and that any dot shows */
    uint8_t orders;    /* of the sprites on this line, and the dots they cover */
    uint8_t from[4], to[4];
} line_t;
/* Each span lies in the aligned scratch line. The S3 vector unit rounds
 * addresses down, so do not pass pixels or buffers owned by the caller. */
static inline void paint(word_t *p, unsigned words, uint32_t value)
{
#if defined(__XTENSA__) && defined(GBA_IRAM)
    __asm__ volatile ("ee.vldbc.32 q0, %1\n\t"
                      "loop %2, 1f\n\t"
                      "ee.vst.128.ip q0, %0, 16\n"
                      "1:" : "+&a"(p) : "a"(&value), "a"(words / 4) : "memory");
#else
    for (unsigned i = 0; i < words; i++)
        p[i] = value;
#endif
}
static inline void strip(word_t *p)
{
#if defined(__XTENSA__) && defined(GBA_IRAM)
    const word_t *read = p;
    uint32_t mask = 0x7fff7fff;
    __asm__ volatile ("ee.vldbc.32 q0, %2\n\t"
                      "loop %3, 1f\n\t"
                      "ee.vld.128.ip q1, %1, 16\n\t"
                      "ee.vld.128.ip q2, %1, 16\n\t"
                      "ee.andq q1, q1, q0\n\t"
                      "ee.andq q2, q2, q0\n\t"
                      "ee.vst.128.ip q1, %0, 16\n\t"
                      "ee.vst.128.ip q2, %0, 16\n"
                      "1:" : "+&a"(p), "+&a"(read) : "a"(&mask), "a"(WIDTH / 16) : "memory");
#else
    for (unsigned i = 0; i < WIDTH / 2; i++)
        p[i] &= 0x7fff7fff;
#endif
}
#define HOT static inline __attribute__((always_inline))
HOT void put(line_t *l, int x, uint32_t v, bool deep)
{
    if (deep) {
        l->below[x] = l->top[x];
        l->top[x] = v;
    } else
        l->row[x] = v; /* Bit 15 goes at the end of the line. */
}
static inline bool within(unsigned v, unsigned range)
{
    unsigned lo = range >> 8, hi = range & 255;
    return lo <= hi ? v >= lo && v < hi : v >= lo || v < hi;
}
/* The next run of dots from end on where the windows show the layer. */
static bool span(const line_t *l, unsigned layer, int *x, int *end)
{
    int i = *end;
    if (l->all & layer) {
        *x = i;
        *end = WIDTH;
        return i < WIDTH;
    }
    if (!(l->some & layer))
        return false;
    uint32_t four = layer * 0x01010101u;
    while (i < WIDTH && !(l->window[i] & layer))
        i += i % 4 || *(const word_t *)(l->window + i) & four ? 1 : 4;
    *x = i;
    while (i < WIDTH && (l->window[i] & layer))
        i += i % 4 || ~*(const word_t *)(l->window + i) & four ? 1 : 4;
    *end = i;
    return *x < WIDTH;
}
static void show(line_t *l, unsigned range, unsigned layers)
{
    unsigned lo = range >> 8, hi = range & 255;
    if (hi > WIDTH)
        hi = WIDTH;
    if (lo > (range & 255)) {
        memset(l->window, layers, hi);
        hi = WIDTH;
    }
    if (lo < hi)
        memset(l->window + lo, layers, hi - lo);
}
typedef struct {
    uint32_t key; /* its order, layer and SEMI */
    int from, to; /* the dots that lie on the line */
    bool window;
} sprite_t;
static inline void dot(line_t *l, const sprite_t *s, int x, const uint16_t *pal, unsigned index,
                       unsigned shown)
{
    if (s->window)
        l->window[x] = shown;
    else if (l->obj[x] >> 24 > s->key >> 24)
        l->obj[x] = s->key | (pal[index] & 32767);
}
static const uint8_t sizes[][2] = {{8, 8},   {16, 16}, {32, 32}, {64, 64}, {16, 8},  {32, 8},
                                   {32, 16}, {64, 32}, {8, 16},  {8, 32},  {16, 32}, {32, 64}};

/* OAM writes flush the batch. Keep hardware order, horizontal clipping
 * and the per-line cost of objects outside the visible columns. */
void gba_objects(const gba_t *g, uint8_t *list, unsigned first, unsigned count)
{
    for (unsigned i = 0; i < 128; i++) {
        const uint16_t *o = g->oam + 4 * i;
        unsigned a = o[0], shape = a >> 14;
        if ((a & 0x300) == 0x200 || shape == 3 || ((a >> 10) & 3) == 3)
            continue;
        unsigned height = sizes[shape * 4 + (o[1] >> 14)][1] << ((a >> 9) & 1);
        /* Y wraps at 256. The top lies in this batch or an earlier top
         * still covers the first row. */
        if (((first - a) & 255) < height || ((a - first) & 255) < count)
            *list++ = i;
    }
    *list = 128;
}

static void sprites(gba_t *g, line_t *l, unsigned ctrl, const uint8_t *list)
{
    int budget = ctrl & 32 ? 954 : 1210;
    unsigned shown = REG(0x4a) >> 8;
    const uint8_t *tiles = g->vram + 65536;
    for (unsigned cursor = 0;; ++cursor) {
        unsigned i = list ? list[cursor] : cursor;
        if (i == 128)
            break;
        const uint16_t *o = g->oam + 4 * i;
        unsigned a = o[0];
        int y = (g->line - a) & 255;
        if (y >= 128 || (a & 0x300) == 0x200 || (y >= 64 && !(a & 512))) {
            /* Unused objects often share their first attribute. None can reach
             * this line, regardless of size, so the rest of the run costs no dots. */
            while (!list && cursor < 124 && o[4] == a && o[8] == a && o[12] == a && o[16] == a)
                o += 16, cursor += 4;
            continue;
        }
        unsigned b = o[1], t = o[2], shape = a >> 14, mode = (a >> 10) & 3;
        bool affine = a & 256, dbl = a & 512, wide = a & 8192, mosaic = a & 4096;
        if (shape == 3 || mode == 3 || ((ctrl & 7) >= 3 && (t & 1023) < 512))
            continue;
        const uint8_t *size = sizes[shape * 4 + (b >> 14)];
        int w = size[0], h = size[1], boxw = w << dbl, boxh = h << dbl;
        if (y >= boxh)
            continue;
        budget -= affine ? 10 + 2 * boxw : boxw;
        if (budget < 0)
            break;
        int left = b & 511;
        if (left >= 256)
            left -= 512;
        if (left >= WIDTH || left + boxw <= 0)
            continue;
        if (mode == 2 && !(ctrl & 32768))
            continue;
        if (!l->orders) {
            paint(l->obj, WIDTH, ~0u);
            memset(l->from, WIDTH, 4);
            memset(l->to, 0, 4);
        }
        unsigned order = (t >> 10) & 3;
        l->orders |= mode == 2 ? 16 : 1 << order;
        l->semi |= mode == 1;
        sprite_t s = {order << 27 | OBJ << 16 | (mode == 1 ? SEMI : 0), left < 0 ? 0 : left,
                      left + boxw > WIDTH ? WIDTH : left + boxw, mode == 2};
        if (s.from < l->from[order])
            l->from[order] = s.from;
        if (s.to > l->to[order])
            l->to[order] = s.to;
        const uint16_t *pal = g->palette + 256 + (wide ? 0 : (t >> 12) * 16);
        unsigned step = wide ? 2 : 1, pitch = ctrl & 64 ? (w / 8) * step : 32;
        unsigned first = (t & 1023) & (wide && !(ctrl & 64) ? ~1u : ~0u);
        if (!affine && !mosaic) {
            int ty = b & 8192 ? h - 1 - y : y;
            bool flip = b & 4096;
            unsigned at = (first + ty / 8 * pitch) * 32 + (ty & 7) * (wide ? 8 : 4);
            int go = 1;
            step *= 32;
            if (flip) {
                at += (w / 8 - 1) * step;
                step = 0u - step;
                go = -1;
            }
            for (int x = left; x < s.to; x += 8, at += step) {
                if (x + 8 <= s.from)
                    continue;
                const word_t *p = (const word_t *)(tiles + (at & 32764));
                int d = flip ? x + 7 : x;
                if (!wide && !s.window && x >= s.from && x + 8 <= s.to) {
                    uint32_t bits = *p;
                    for (; bits; bits >>= 4, d += go)
                        if ((bits & 15) && l->obj[d] >> 24 > s.key >> 24)
                            l->obj[d] = s.key | (pal[bits & 15] & 32767);
                    continue;
                }
                for (unsigned half = 0; half <= wide; half++) {
                    uint32_t bits = p[half];
                    if (wide) {
                        for (int e = d; bits; bits >>= 8, e += go)
                            if ((bits & 255) && e >= s.from && e < s.to)
                                dot(l, &s, e, pal, bits & 255, shown);
                        d += 4 * go;
                    } else
                        for (; bits; bits >>= 4, d += go)
                            if ((bits & 15) && d >= s.from && d < s.to)
                                dot(l, &s, d, pal, bits & 15, shown);
                }
            }
            continue;
        }
        int mx = 1 + ((REG(0x4c) >> 8) & 15), my = 1 + (REG(0x4c) >> 12);
        if (mosaic) {
            y -= g->line % my;
            if (y < 0)
                y = 0;
        }
        const uint16_t *m = g->oam + ((b >> 9) & 31) * 16 + 3;
        for (int x = s.from; x < s.to; x++) {
            int dx = x - left - (mosaic ? x % mx : 0), tx, ty;
            if (dx < 0)
                dx = 0;
            if (affine) {
                int du = dx - boxw / 2, dv = y - boxh / 2;
                tx = w / 2 + ((du * (int16_t)m[0] + dv * (int16_t)m[4]) >> 8);
                ty = h / 2 + ((du * (int16_t)m[8] + dv * (int16_t)m[12]) >> 8);
                if ((unsigned)tx >= (unsigned)w || (unsigned)ty >= (unsigned)h)
                    continue;
            } else {
                tx = b & 4096 ? w - 1 - dx : dx;
                ty = b & 8192 ? h - 1 - y : y;
            }
            unsigned tile = first + ty / 8 * pitch + tx / 8 * step;
            unsigned pos = (ty & 7) * 8 + (tx & 7);
            unsigned index = tiles[(tile * 32 + (wide ? pos : pos / 2)) & 32767];
            if (!wide)
                index = (index >> ((tx & 1) * 4)) & 15;
            if (index)
                dot(l, &s, x, pal, index, shown);
        }
    }
}
/* One layer of tiles between two dots. */
HOT void tiles(gba_t *g, line_t *l, unsigned n, unsigned cfg, int from, int to, bool deep)
{
    unsigned y = g->line + REG(0x12 + n * 4), scroll = REG(0x10 + n * 4);
    unsigned base = (cfg >> 8 & 31) * 2048, block = (cfg >> 2 & 3) * 16384;
    if ((cfg & 32768) && (y & 256))
        base += cfg & 16384 ? 4096 : 2048;
    base += ((y >> 3) & 31) * 64;
    uint32_t layer = deep ? 1u << (16 + n) : 0;
    bool wide = cfg & 128;
    unsigned size = wide ? 8 : 4, last = wide ? 255 : 15;
    unsigned u = scroll + from, turn = cfg & 16384 ? 2048 : 0;
    /* A transparent row stays transparent across palette changes and
     * horizontal flips. Keep the vertical flip as part of its key. */
    unsigned blank = ~0u;
    /* The span is narrower than one 32-tile map block. Resolve
     * the two possible rows here, and wrap at most once. */
    unsigned col = (u >> 3) & 31;
    const half_t *map = (const half_t *)(g->vram + ((base + (u & 256 ? turn : 0)) & 65535));
    const half_t *wrap = map + 32;
    map += col;
    for (int x = from - (int)(u & 7); x < to; x += 8) {
        if (map == wrap)
            map = (const half_t *)(g->vram + ((base + (u & 256 ? 0 : turn)) & 65535));
        unsigned t = *map++;
        if ((t & 0xbff) == blank) {
            /* Skip another pair in the same row when it is also transparent. */
            if (!((uintptr_t)map & 3)) {
                uint32_t same = blank * 65537u;
                while (map != wrap && x + 16 < to &&
                       (*(const word_t *)map & 0x0bff0bffu) == same) {
                    map += 2;
                    x += 16;
                }
            }
            continue;
        }
        unsigned dy = (t & 2048 ? ~y : y) & 7;
        unsigned at = block + ((t & 1023) * 8 + dy) * size;
        if (at >= 65536)
            continue;
        const word_t *p = (const word_t *)(g->vram + at);
        int go = t & 1024 ? -1 : 1, d = t & 1024 ? x + 7 : x;
        bool whole = x >= from && x + 8 <= to;
        const uint16_t *pal = g->palette + (wide ? 0 : (t >> 12) * 16);
        if (!whole) {
            for (unsigned half = 0; half <= wide; half++, d += 4 * go) {
                uint32_t bits = p[half];
                for (int e = d; bits; bits >>= size, e += go)
                    if ((bits & last) && e >= from && e < to)
                        put(l, e, layer | (pal[bits & last] & 32767), deep);
            }
            continue;
        }
        /* Dot by dot without a loop: the LX7 takes a field out of a word at once. */
#define DOT(at, shift, mask)                                                                       \
    if (bits >> (shift) & (mask))                                                                  \
    put(l, x + (at), layer | (pal[bits >> (shift) & (mask)] & (deep ? 32767 : 65535)), deep)
        uint32_t bits = *p;
        if (!bits && (!wide || !p[1])) {
            blank = t & 0xbff;
            continue;
        }
        /* All eight dots select one nonzero entry. A horizontal flip
         * keeps the colour. With effects the previous layer still matters. */
        if (!wide && bits == (bits & 15) * 0x11111111u) {
            uint32_t v = pal[bits & 15];
            if (deep) {
                v = layer | (v & 32767);
                for (int j = x; j < x + 8; j++)
                    put(l, j, v, true);
            } else if (x & 1) {
                for (int j = x; j < x + 8; j++)
                    l->row[j] = v;
            } else {
                word_t *out = (word_t *)(l->row + x);
                out[0] = out[1] = out[2] = out[3] = v * 65537u;
            }
            continue;
        }
        if (!wide) {
            if (go > 0) {
                DOT(0, 0, 15);
                DOT(1, 4, 15);
                DOT(2, 8, 15);
                DOT(3, 12, 15);
                DOT(4, 16, 15);
                DOT(5, 20, 15);
                DOT(6, 24, 15);
                DOT(7, 28, 15);
            } else {
                DOT(7, 0, 15);
                DOT(6, 4, 15);
                DOT(5, 8, 15);
                DOT(4, 12, 15);
                DOT(3, 16, 15);
                DOT(2, 20, 15);
                DOT(1, 24, 15);
                DOT(0, 28, 15);
            }
        } else
            for (unsigned half = 0; half < 2; half++, bits = p[1]) {
                if (!bits)
                    continue;
                if (go > 0) {
                    DOT(4 * half, 0, 255);
                    DOT(4 * half + 1, 8, 255);
                    DOT(4 * half + 2, 16, 255);
                    DOT(4 * half + 3, 24, 255);
                } else {
                    DOT(7 - 4 * half, 0, 255);
                    DOT(6 - 4 * half, 8, 255);
                    DOT(5 - 4 * half, 16, 255);
                    DOT(4 - 4 * half, 24, 255);
                }
            }
#undef DOT
    }
}
static __attribute__((noinline)) void plain(gba_t *g, line_t *l, unsigned n, unsigned cfg,
                                            int from, int to)
{
    tiles(g, l, n, cfg, from, to, false);
}
static __attribute__((noinline)) void deep(gba_t *g, line_t *l, unsigned n, unsigned cfg, int from,
                                           int to)
{
    tiles(g, l, n, cfg, from, to, true);
}
/* The same with mosaic: one dot is repeated for a whole block. */
static void blocks(gba_t *g, line_t *l, unsigned n, unsigned cfg, int from, int to)
{
    unsigned mx = 1 + (REG(0x4c) & 15), my = 1 + ((REG(0x4c) >> 4) & 15);
    unsigned y = g->line - g->line % my + REG(0x12 + n * 4);
    unsigned base = (cfg >> 8 & 31) * 2048, block = (cfg >> 2 & 3) * 16384;
    if ((cfg & 32768) && (y & 256))
        base += cfg & 16384 ? 4096 : 2048;
    base += ((y >> 3) & 31) * 64;
    bool wide = cfg & 128;
    for (int x = from; x < to; x++) {
        unsigned u = REG(0x10 + n * 4) + x - x % mx, addr = base + ((u >> 3) & 31) * 2;
        if ((cfg & 16384) && (u & 256))
            addr += 2048;
        unsigned t = rd16(g->vram + (addr & 65535));
        unsigned dx = (t & 1024 ? ~u : u) & 7, dy = (t & 2048 ? ~y : y) & 7;
        unsigned at = block + ((t & 1023) * 8 + dy) * (wide ? 8 : 4);
        if (at >= 65536)
            continue;
        unsigned index = wide ? g->vram[at + dx] : (g->vram[at + dx / 2] >> ((dx & 1) * 4)) & 15;
        if (index)
            put(l, x, 1u << (16 + n) | (g->palette[(wide ? 0 : (t >> 12) * 16) + index] & 32767),
                l->deep);
    }
}
static void transform(gba_t *g, line_t *l, unsigned n, unsigned cfg, unsigned mode, int from,
                      int to)
{
    unsigned offset = 0x20 + 16 * (n - 2), size = 128u << (cfg >> 14);
    const uint8_t *map = g->vram + ((cfg >> 8) & 31) * 2048;
    unsigned block = ((cfg >> 2) & 3) * 16384;
    const uint8_t *page = g->vram + (REG(0) & 16 ? 40960 : 0);
    unsigned mx = 1 + (REG(0x4c) & 15), my = 1 + ((REG(0x4c) >> 4) & 15);
    unsigned sy = cfg & 64 ? g->line % my : 0;
    unsigned pa = (int16_t)REG(offset), pc = (int16_t)REG(offset + 4);
    unsigned a = g->ref[(n - 2) * 2] - sy * (int16_t)REG(offset + 2);
    unsigned b = g->ref[(n - 2) * 2 + 1] - sy * (int16_t)REG(offset + 6);
    uint32_t layer = 1u << (16 + n);
    bool isdeep = l->deep, wrap = cfg & 8192, mosaic = (cfg & 64) && mx > 1;
    a += from * pa;
    b += from * pc;
    /* Horizontal scaling of an indexed bitmap stays on one source row.
     * Zero is transparent, even over a lower-priority object. */
    if (mode == 4 && !mosaic && !pc) {
        if ((b >> 8) >= 160)
            return;
        const uint8_t *row = page + (b >> 8) * WIDTH;
        for (int x = from; x < to; x++, a += pa) {
            unsigned u = a >> 8;
            if (u < WIDTH && row[u])
                put(l, x, layer | (g->palette[row[u]] & 32767), isdeep);
        }
        return;
    }
    /* An unrotated tile row needs one map lookup per tile. */
    if (mode < 3 && !mosaic && !pc && pa == 256) {
        unsigned v = b >> 8;
        if (v >= size && !wrap)
            return;
        v &= size - 1;
        unsigned base = (unsigned)(map - g->vram) + (v >> 3) * (size >> 3);
        block += 8 * (v & 7);
        for (int x = from; x < to;) {
            unsigned u = a >> 8;
            int width = 8 - (u & 7);
            if (width > to - x)
                width = to - x;
            a += width * 256;
            if (u < size || wrap) {
                unsigned entry = base + ((u & (size - 1)) >> 3);
                const uint8_t *p = g->vram + block + 64 * g->vram[entry & 65535] + (u & 7);
                for (int i = 0; i < width; i++)
                    if (p[i])
                        put(l, x + i, layer | (g->palette[p[i]] & 32767), isdeep);
            }
            x += width;
        }
        return;
    }
    if (mode < 3 && !mosaic) {
        unsigned base = (unsigned)(map - g->vram);
        const uint8_t *tiles = g->vram + block;
        for (int x = from; x < to; x++, a += pa, b += pc) {
            unsigned u = a >> 8, v = b >> 8;
            if (!wrap && (u | v) >= size)
                continue;
            u &= size - 1;
            v &= size - 1;
            unsigned entry = base + (v >> 3) * (size >> 3) + (u >> 3);
            unsigned at = 64 * g->vram[entry & 65535] + 8 * (v & 7) + (u & 7);
            if (tiles[at])
                put(l, x, layer | (g->palette[tiles[at]] & 32767), isdeep);
        }
        return;
    }
    for (int x = from; x < to; x++, a += pa, b += pc) {
        unsigned u = a >> 8, v = b >> 8, color;
        if (mosaic) {
            u = (a - x % mx * pa) >> 8;
            v = (b - x % mx * pc) >> 8;
        }
        if (mode < 3) {
            if ((u | v) >= size) {
                if (!wrap)
                    continue;
                u &= size - 1;
                v &= size - 1;
            }
            const uint8_t *entry = map + (v / 8) * (size / 8) + u / 8;
            if (entry >= g->vram + 65536)
                entry -= 65536;
            unsigned at = block + 64 * *entry + 8 * (v & 7) + (u & 7);
            if (at >= 65536 || !g->vram[at])
                continue;
            color = g->palette[g->vram[at]];
        } else if (mode == 5) {
            if (u >= 160 || v >= 128)
                continue;
            color = ((const half_t *)page)[v * 160 + u];
        } else {
            if (u >= 240 || v >= 160)
                continue;
            if (mode == 4) {
                unsigned index = page[v * 240 + u];
                if (!index)
                    continue;
                color = g->palette[index];
            } else
                color = ((const half_t *)g->vram)[v * 240 + u];
        }
        put(l, x, layer | (color & 32767), isdeep);
    }
}
static inline unsigned limit(unsigned a)
{
    return a > 16 ? 16 : a;
}
/* Two colours at once in three fields, each with room for a product. */
static inline uint32_t spread(uint32_t c)
{
    return (c | c << 16) & 0x03e07c1f;
}
static inline unsigned blend(unsigned c, unsigned d, unsigned a, unsigned b)
{
    uint32_t v = (spread(c) * a + spread(d) * b) >> 4, over = v & 0x04008020;
    v = (v | (over - (over >> 5))) & 0x03e07c1f;
    return (v | v >> 16) & 32767;
}
static void effect(gba_t *g, line_t *l, unsigned effects, unsigned kind)
{
    unsigned a = limit(REG(0x52) & 31), b = limit((REG(0x52) >> 8) & 31),
             fade = limit(REG(0x54) & 31);
    /* With effects allowed across the whole line and no translucent
     * object, the selection masks are constant. For a fade the layer
     * underneath is irrelevant. For alpha, only load it on a hit. */
    if (!l->semi && (l->all & 32)) {
        uint32_t first = (effects & ALL) << 16;
        if (kind == 1) {
            uint32_t second = (effects & 0x3f00) << 8;
            for (unsigned x = 0; x < WIDTH; x++) {
                uint32_t p = l->top[x], c = p & 32767;
                if ((p & first) && (l->below[x] & second))
                    c = blend(c, l->below[x] & 32767, a, b);
                l->row[x] = c;
            }
        } else {
            /* The weights sum to 16, so no channel can saturate. */
            unsigned scale = kind == 2 ? 16 - fade : fade;
            uint32_t white = kind == 2 ? spread(32767) * fade : 0;
            for (unsigned x = 0; x < WIDTH; x++) {
                uint32_t p = l->top[x], c = p & 32767;
                if (p & first) {
                    uint32_t v = ((spread(c) * scale + white) >> 4) & 0x03e07c1f;
                    unsigned dot = (v | v >> 16) & 32767;
                    c = kind == 2 ? dot : c - dot;
                }
                l->row[x] = c;
            }
        }
        return;
    }
    for (unsigned x = 0; x < WIDTH; x++) {
        uint32_t p = l->top[x], q = l->below[x];
        unsigned c = p & 32767;
        bool allowed = (l->all & 32) || (l->window[x] & 32), first = allowed && (effects & p >> 16);
        if (first || (p & SEMI)) {
            bool second = (effects >> 8) & (q >> 16);
            if (second && ((p & SEMI) || kind == 1))
                c = blend(c, q & 32767, a, b);
            else if (first && kind == 2)
                c = blend(c, 32767, 16 - fade, fade);
            else if (first && kind == 3)
                c -= blend(c, 0, fade, 0);
        }
        l->row[x] = c;
    }
}
void gba_render(gba_t *g, gba_line_t out)
{
    gba_render_list(g, out, NULL);
}

void gba_render_list(gba_t *g, gba_line_t out, const uint8_t *list)
{
    line_t l;
    unsigned ctrl = REG(0), mode = ctrl & 7;
    if (ctrl & 128) {
        paint((word_t *)l.row, WIDTH / 2, 0x7fff7fff);
        out(g->user, g->line, l.row);
        return;
    }
    l.semi = false;
    l.orders = 0;
    l.all = l.some = ALL;
    bool split = ctrl & 0xe000;
    if (split)
        paint((word_t *)l.window, WIDTH / 4, (REG(0x4a) & ALL) * 0x01010101u);
    if (ctrl & 4096)
        sprites(g, &l, ctrl, list);
    for (int i = 1; i >= 0; i--) {
        if (!(ctrl & (8192 << i)) || !within(g->line, REG(0x44 + 2 * i)))
            continue;
        show(&l, REG(0x40 + 2 * i), REG(0x48) >> (8 * i) & ALL);
    }
    if (split) {
        uint32_t all = ~0u, some = 0;
        for (unsigned x = 0; x < WIDTH; x += 4) {
            uint32_t v = *(const word_t *)(l.window + x);
            all &= v;
            some |= v;
        }
        all &= all >> 16;
        some |= some >> 16;
        l.all = all & all >> 8;
        l.some = some | some >> 8;
    }
    unsigned effects = REG(0x50), kind = (effects >> 6) & 3;
    static const uint8_t backgrounds[] = {15, 7, 12, 4, 4, 4, 0, 0};
    unsigned layers = (ctrl >> 8) & backgrounds[mode] & l.some;
    unsigned visible = layers | BACK | (l.orders & 15 ? OBJ : 0);
    unsigned second = (effects >> 8) & visible;
    bool first = (l.some & 32) && (effects & visible);
    /* Only carry two layers through the compositor when they can interact.
     * With full brightness or darkness the original colours do not matter. */
    if (kind >= 2 && (REG(0x54) & 16) && (l.all & 32) && (effects & visible) == visible &&
        !(l.semi && second)) {
        uint32_t colour = kind == 2 ? 0x7fff7fff : 0;
        paint((word_t *)l.row, WIDTH / 2, colour);
        out(g->user, g->line, l.row);
        return;
    }
    l.deep = (l.semi && second) || (first && (kind == 1 ? second : kind && REG(0x54) & 31));
    /* At full weight on the front and zero on the back, even a translucent object is opaque. */
    if (l.deep && kind == 1 && (REG(0x52) & 0x1f10) == 16)
        l.deep = false;
    bool bitmap = mode == 4 && layers && (l.all & 4) && !l.deep && !(REG(12) & 64) &&
                  REG(0x20) == 256 && !REG(0x24) && (unsigned)g->ref[0] < 256 &&
                  (unsigned)g->ref[1] < 160 * 256 && !(l.orders & (14u << (REG(12) & 3)) & 15);
    unsigned back = g->palette[0] & 32767;
    if (l.deep) {
        paint(l.top, WIDTH, BACK << 16 | back);
        paint(l.below, WIDTH, 0);
    } else if (bitmap) {
        /* No lower-priority sprite: palette index zero is the backdrop.
         * The bitmap fills the entire row, so no separate clear is needed. */
        const uint8_t *page = g->vram + (ctrl & 16 ? 40960 : 0);
        const word_t *src = (const word_t *)(page + (g->ref[1] >> 8) * WIDTH);
        const uint16_t *pal = g->palette;
        for (int x = 0; x < WIDTH; x += 4) {
            uint32_t v = *src++;
            l.row[x] = pal[v & 255] & 32767;
            l.row[x + 1] = pal[(v >> 8) & 255] & 32767;
            l.row[x + 2] = pal[(v >> 16) & 255] & 32767;
            l.row[x + 3] = pal[v >> 24] & 32767;
        }
        layers = 0;
    } else
        paint((word_t *)l.row, WIDTH / 2, back * 65537u);
    /* Each byte is one priority, with the backgrounds above the sprite bit.
     * Draw the highest set bit first: BG3 to BG0, then objects at that priority. */
    /* Copy the four sprite bits at shifts 0, 7, 14 and 21 and take bit 0 of each byte. */
    uint32_t draw = ((l.orders & 15) * 0x00204081u) & 0x01010101u;
    bool mask = l.semi || (layers && mode < 2); /* SEMI or a palette bit. */
    while (layers) {
        unsigned n = 31 - __builtin_clz(layers);
        layers ^= 1u << n;
        draw |= (2u << n) << (8 * (REG(8 + 2 * n) & 3));
    }
    while (draw) {
        unsigned bit = 31 - __builtin_clz(draw);
        draw ^= 1u << bit;
        if (!(bit & 7)) {
            int from = l.from[bit >> 3], to = l.to[bit >> 3];
            for (int x, end = from; end < to && span(&l, OBJ, &x, &end);) {
                int stop = end < to ? end : to;
                if (l.deep) {
                    for (; x < stop; x++)
                        if ((l.obj[x] >> 27) == (bit >> 3))
                            put(&l, x, l.obj[x] & 0xffffff, true);
                } else
                    for (; x < stop; x++)
                        if ((l.obj[x] >> 27) == (bit >> 3))
                            l.row[x] = l.obj[x];
            }
            continue;
        }
        unsigned n = (bit & 7) - 1, cfg = REG(8 + 2 * n);
        bool text = mode == 0 || (mode == 1 && n < 2);
        for (int x, end = 0; span(&l, 1 << n, &x, &end);) {
            if (!text)
                transform(g, &l, n, cfg, mode, x, end);
            else if (cfg & 64 && REG(0x4c) & 255)
                blocks(g, &l, n, cfg, x, end);
            else if (l.deep)
                deep(g, &l, n, cfg, x, end);
            else
                plain(g, &l, n, cfg, x, end);
        }
    }
    if (l.deep)
        effect(g, &l, effects, kind);
    else if (mask)
        strip((word_t *)l.row);
    out(g->user, g->line, l.row);
}
