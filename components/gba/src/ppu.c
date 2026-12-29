/* Compose one line. The key in the top byte sorts depth, then OBJ,
 * then BG number. Keep the runner-up for alpha blending. */
#include "internal.h"
enum { OBJ = 16, BACK = 32, SEMI = 32768, WIDTH = 240 };
typedef struct {
    uint32_t top[WIDTH], below[WIDTH], obj[WIDTH];
    uint8_t window[WIDTH];
    bool semi;
} line_t;
static inline uint32_t pixel(unsigned order, unsigned layer, unsigned color)
{
    return (order << 24) | (layer << 16) | (color & 32767);
}
static inline void place(line_t *l, unsigned x, uint32_t v)
{
    if (v < l->top[x]) {
        l->below[x] = l->top[x];
        l->top[x] = v;
    } else if (v < l->below[x])
        l->below[x] = v;
}
static inline bool within(unsigned v, unsigned range)
{
    unsigned lo = range >> 8, hi = range & 255;
    return lo <= hi ? v >= lo && v < hi : v >= lo || v < hi;
}
static void sprites(gba_t *g, line_t *l, unsigned ctrl)
{
    static const uint8_t sizes[][2] = {{8, 8},   {16, 16}, {32, 32}, {64, 64}, {16, 8},  {32, 8},
                                       {32, 16}, {64, 32}, {8, 16},  {8, 32},  {16, 32}, {32, 64}};
    int budget = ctrl & 32 ? 954 : 1210;
    memset(l->obj, 255, sizeof l->obj);
    for (unsigned i = 0; i < 128; i++) {
        const uint16_t *o = g->oam + i * 4;
        unsigned a = o[0], b = o[1], t = o[2], shape = a >> 14, mode = (a >> 10) & 3;
        bool affine = a & 256, dbl = a & 512, wide = a & 8192;
        if (shape == 3 || mode == 3 || (!affine && dbl) || ((ctrl & 7) >= 3 && (t & 1023) < 512))
            continue;
        const uint8_t *size = sizes[shape * 4 + (b >> 14)];
        int w = size[0], h = size[1], boxw = w << dbl, boxh = h << dbl;
        int y = (g->line - a) & 255;
        if (y >= boxh)
            continue;
        budget -= affine ? 10 + 2 * boxw : boxw;
        if (budget < 0)
            break;
        int left = (b & 511);
        if (left >= 256)
            left -= 512;
        if (left >= WIDTH || left + boxw <= 0)
            continue;
        l->semi |= mode == 1;
        int mx = 1 + ((REG(0x4c) >> 8) & 15), my = 1 + (REG(0x4c) >> 12);
        if (a & 4096) {
            y -= g->line % my;
            if (y < 0)
                y = 0;
        }
        unsigned mat = ((b >> 9) & 31) * 16 + 3;
        int first = left < 0 ? -left : 0, end = left + boxw > WIDTH ? WIDTH - left : boxw;
        for (int u = first; u < end; u++) {
            unsigned x = left + u;
            int dx = a & 4096 ? u - (int)x % mx : u, tx, ty;
            if (dx < 0)
                dx = 0;
            if (affine) {
                const uint16_t *m = g->oam + mat;
                int du = dx - boxw / 2, dv = y - boxh / 2;
                tx = w / 2 + ((du * (int16_t)m[0] + dv * (int16_t)m[4]) >> 8);
                ty = h / 2 + ((du * (int16_t)m[8] + dv * (int16_t)m[12]) >> 8);
                if (tx < 0 || ty < 0 || tx >= w || ty >= h)
                    continue;
            } else {
                tx = b & 4096 ? w - 1 - dx : dx;
                ty = b & 8192 ? h - 1 - y : y;
            }
            unsigned step = wide ? 2 : 1, span = ctrl & 64 ? (w / 8) * step : 32;
            unsigned tile = (t & 1023) + ty / 8 * span + tx / 8 * step;
            if (wide && !(ctrl & 64))
                tile &= ~1u;
            unsigned pos = (ty & 7) * 8 + (tx & 7);
            unsigned color = g->vram[65536 + ((tile * 32 + (wide ? pos : pos / 2)) & 32767)];
            if (!wide)
                color = (color >> ((tx & 1) * 4)) & 15;
            if (!color)
                continue;
            if (mode == 2) {
                if (ctrl & 32768)
                    l->window[x] = REG(0x4a) >> 8;
                continue;
            }
            if (!wide)
                color += (t >> 12) * 16;
            unsigned key = ((t >> 10) & 3) * 8;
            if ((l->obj[x] >> 24) > key)
                l->obj[x] = pixel(key, OBJ, g->palette[256 + color]) | (mode == 1 ? SEMI : 0);
        }
    }
}
static void text(gba_t *g, line_t *l, unsigned n, unsigned key, unsigned cfg)
{
    unsigned mx = 1 + (REG(0x4c) & 15), my = 1 + ((REG(0x4c) >> 4) & 15);
    unsigned y = g->line;
    if (cfg & 64)
        y -= y % my;
    y += REG(0x12 + n * 4);
    unsigned base = (cfg >> 8 & 31) * 2048, block = (cfg >> 2 & 3) * 16384;
    if ((cfg & 32768) && (y & 256))
        base += cfg & 16384 ? 4096 : 2048;
    base += ((y >> 3) & 31) * 64;
    unsigned layer = 1 << n, scroll = REG(0x10 + n * 4);
    bool wide = cfg & 128, mosaic = (cfg & 64) && mx > 1;
    /* Read the map and calculate the tile row once per span. In mosaic
     * mode one pixel is repeated for an entire span. */
    for (unsigned x = 0, end; x < WIDTH; x = end) {
        unsigned u = scroll + x;
        end = x + (mosaic ? mx : 8 - (u & 7));
        if (end > WIDTH)
            end = WIDTH;
        unsigned addr = base + ((u >> 3) & 31) * 2;
        if ((cfg & 16384) && (u & 256))
            addr += 2048;
        unsigned t = rd16(g->vram + (addr & 65535));
        unsigned dy = (y ^ (t & 2048 ? 7 : 0)) & 7;
        unsigned at = block + ((t & 1023) * 8 + dy) * (wide ? 8 : 4);
        if (at >= 65536)
            continue;
        const uint8_t *row = g->vram + at;
        unsigned bank = wide ? 0 : (t >> 12) * 16;
        unsigned dx = (u ^ (t & 1024 ? 7 : 0)) & 7;
        int step = mosaic ? 0 : t & 1024 ? -1 : 1;
        for (unsigned col = x; col < end; col++, dx += step) {
            unsigned index = wide ? row[dx] : (row[dx / 2] >> ((dx & 1) * 4)) & 15;
            if (index && (l->window[col] & layer))
                place(l, col, pixel(key, layer, g->palette[bank + index]));
        }
    }
}
static void transform(gba_t *g, line_t *l, unsigned n, unsigned key, unsigned cfg, unsigned mode)
{
    unsigned layer = 1u << n, offset = 0x20 + 16 * (n - 2), size = 128u << (cfg >> 14);
    unsigned base = ((cfg >> 8) & 31) * 2048, block = ((cfg >> 2) & 3) * 16384;
    unsigned page = REG(0) & 16 ? 40960 : 0;
    unsigned mx = 1 + (REG(0x4c) & 15), my = 1 + ((REG(0x4c) >> 4) & 15);
    unsigned sy = cfg & 64 ? g->line % my : 0;
    unsigned a = g->ref[(n - 2) * 2] - sy * (int16_t)REG(offset + 2);
    unsigned b = g->ref[(n - 2) * 2 + 1] - sy * (int16_t)REG(offset + 6);
    for (unsigned x = 0; x < WIDTH; x++) {
        if (!(l->window[x] & layer))
            continue;
        unsigned dx = cfg & 64 ? x - x % mx : x;
        unsigned u = (a + dx * (int16_t)REG(offset)) >> 8;
        unsigned v = (b + dx * (int16_t)REG(offset + 4)) >> 8;
        unsigned color;
        if (mode < 3) {
            if ((u >= size || v >= size) && !(cfg & 8192))
                continue;
            u &= size - 1;
            v &= size - 1;
            unsigned t = g->vram[(base + (v / 8) * (size / 8) + u / 8) & 65535];
            unsigned at = block + 64 * t + 8 * (v & 7) + (u & 7);
            if (at >= 65536)
                continue;
            unsigned i = g->vram[at];
            if (!i)
                continue;
            color = g->palette[i];
        } else if (mode == 5) {
            if (u >= 160 || v >= 128)
                continue;
            color = rd16(g->vram + page + 2 * (v * 160 + u));
        } else {
            if (u >= 240 || v >= 160)
                continue;
            if (mode == 4) {
                unsigned index = g->vram[page + v * 240 + u];
                if (!index)
                    continue;
                color = g->palette[index];
            } else
                color = rd16(g->vram + 2 * (v * 240 + u));
        }
        place(l, x, pixel(key, layer, color));
    }
}
static inline unsigned limit(unsigned a)
{
    return a > 16 ? 16 : a;
}
static unsigned blend(unsigned c, unsigned d, unsigned a, unsigned b)
{
    unsigned out = 0;
    for (unsigned i = 0; i <= 10; i += 5) {
        unsigned v = (((c >> i) & 31) * a + ((d >> i) & 31) * b) >> 4;
        out |= (v > 31 ? 31 : v) << i;
    }
    return out;
}
void gba_render(gba_t *g, gba_line_t out)
{
    uint16_t row[WIDTH];
    line_t l;
    unsigned ctrl = REG(0), mode = ctrl & 7;
    if (ctrl & 128) {
        for (unsigned x = 0; x < WIDTH; x++)
            row[x] = 32767;
        out(g->user, g->line, row);
        return;
    }
    l.semi = false;
    memset(l.window, ctrl & 0xe000 ? REG(0x4a) & 63 : 63, WIDTH);
    if (ctrl & 4096)
        sprites(g, &l, ctrl);
    for (int i = 1; i >= 0; i--) {
        if (!(ctrl & (8192 << i)) || !within(g->line, REG(0x44 + 2 * i)))
            continue;
        for (unsigned x = 0; x < WIDTH; x++)
            if (within(x, REG(0x40 + 2 * i)))
                l.window[x] = REG(0x48) >> (8 * i);
    }
    uint32_t back = pixel(32, BACK, g->palette[0]);
    for (unsigned x = 0; x < WIDTH; x++) {
        l.top[x] = back;
        l.below[x] = ~0u;
        if ((ctrl & 4096) && (l.window[x] & OBJ) && l.obj[x] != ~0u)
            place(&l, x, l.obj[x]);
    }
    for (unsigned i = 0; i < 4; i++) {
        if (!(ctrl & (256 << i)))
            continue;
        unsigned cfg = REG(8 + 2 * i), key = (cfg & 3) * 8 + 1 + i;
        if (mode == 0 || (mode == 1 && i < 2))
            text(g, &l, i, key, cfg);
        else if ((mode == 2 && i >= 2) || (i == 2 && mode <= 5))
            transform(g, &l, i, key, cfg, mode);
    }
    unsigned effects = REG(0x50), kind = (effects >> 6) & 3;
    if (!kind && !l.semi) {
        for (unsigned x = 0; x < WIDTH; x++)
            row[x] = l.top[x] & 32767;
        out(g->user, g->line, row);
        return;
    }
    unsigned a = limit(REG(0x52) & 31), b = limit((REG(0x52) >> 8) & 31),
             fade = limit(REG(0x54) & 31);
    for (unsigned x = 0; x < WIDTH; x++) {
        uint32_t p = l.top[x], q = l.below[x];
        unsigned c = p & 32767;
        if ((l.window[x] & 32) || (p & SEMI)) {
            bool first = (l.window[x] & 32) && (effects & (p >> 16) & 63),
                 second = q != ~0u && ((effects >> 8) & (q >> 16) & 63);
            if (second && ((p & SEMI) || (first && kind == 1)))
                c = blend(c, q, a, b);
            else if (first && kind == 2)
                c = blend(c, 32767, 16 - fade, fade);
            else if (first && kind == 3)
                c -= blend(c, 0, fade, 0);
        }
        row[x] = c;
    }
    out(g->user, g->line, row);
}
