/* Scanline video. Register behaviour and layer priorities adapted from
 * Sol OS (emu/snes/src/ppu.rs). No SNES-sized framebuffer is allocated. */
#include "internal.h"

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
        p->read_buffer = word(s->vram + vaddr(p));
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
    p->regs[r] = v;
    if (r == 2 || r == 3)
        p->oa = 2 * (word(p->regs + 2) & 511);
    else if (r == 4) {
        unsigned i = object(p);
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
        p->read_buffer = word(s->vram + vaddr(p));
    } else if (r == 0x18 || r == 0x19) {
        s->vram[vaddr(p) + (r & 1)] = v;
        advance(s, r & 1, false);
    } else if (r >= 0x1b && r <= 0x20) {
        p->matrix[r - 0x1b] = (v << 8) | p->prev7;
        p->prev7 = v;
    } else if (r == 0x21)
        p->ca = 2 * v;
    else if (r == 0x22) {
        if (p->ca & 1)
            p->palette[p->ca >> 1] = ((v & 127) << 8) | p->colour_low;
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
        unsigned v = p->palette[p->ca >> 1] >> (8 * (p->ca & 1));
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

/* One byte of palette and one of layer/priority per pixel. This keeps both
 * screens, the object line and the output below 2.5 KiB on the stack. */
typedef struct {
    uint8_t colour, key;
} pixel_t;

static bool window(const uint8_t *r, unsigned layer, unsigned x)
{
    unsigned cfg = (r[0x23 + layer / 2] >> ((layer & 1) * 4)) & 15;
    if (!(cfg & 10))
        return false;
    bool a = (x >= r[0x26] && x <= r[0x27]) ^ !!(cfg & 1);
    bool b = (x >= r[0x28] && x <= r[0x29]) ^ !!(cfg & 4);
    if (!(cfg & 2))
        return b;
    if (!(cfg & 8))
        return a;
    switch ((r[0x2a + layer / 4] >> (2 * (layer & 3))) & 3) {
    case 0:
        return a || b;
    case 1:
        return a && b;
    case 2:
        return a != b;
    default:
        return a == b;
    }
}

static unsigned priority(const uint8_t *r, unsigned bg, unsigned tile)
{
    static const uint8_t z[2][4][2] = {{{8, 11}, {7, 10}, {2, 5}, {1, 4}},
                                       {{5, 11}, {2, 8}, {0, 0}, {0, 0}}};
    unsigned mode = r[5] & 7, high = (tile >> 13) & 1;
    if (bg == 2 && high && (r[5] & 15) == 9)
        return 13;
    return z[mode >= 2][bg][high];
}

/* Each pair of bitplanes is a little-endian word. Load the row once, then
 * shift the requested bits into the palette index. */
static unsigned plane(const uint8_t *ram, unsigned at, unsigned depth, unsigned x)
{
    unsigned pixel = 0;
    for (unsigned b = 0; b < depth; b += 2) {
        unsigned v = word(ram + ((at + 8 * b) & 65534)) >> (7 - x);
        pixel |= ((v & 1) | ((v >> 7) & 2)) << b;
    }
    return pixel;
}
static void tiled(const snes_t *s, pixel_t *out, unsigned layer, unsigned bits, unsigned y,
                  bool mask)
{
    const snes_ppu_t *p = &s->ppu;
    const uint8_t *r = p->regs;
    unsigned mode = r[5] & 7, scale = (mode == 5 || mode == 6) ? 2 : 1;
    unsigned h = (r[5] & (16 << layer)) ? 16 : 8, w = scale == 2 ? 16 : h;
    unsigned map = r[7 + layer], base = ((r[11 + layer / 2] >> ((layer & 1) * 4)) & 15) * 8192;
    unsigned mosaic = r[6] & (1 << layer) ? (r[6] >> 4) + 1 : 1;
    unsigned sy = y - y % mosaic + 1 + p->scroll[2 * layer + 1], ty = sy / h;
    unsigned row = (map & 252) * 512 + 64 * (ty & 31);
    if ((map & 2) && (ty & 32))
        row += (map & 1) ? 4096 : 2048;
    unsigned x = 0;
    while (x < 256) {
        unsigned sx = x * scale + p->scroll[2 * layer] * scale;
        unsigned tx = sx / w;
        unsigned addr = row + 2 * (tx & 31) + (((map & 1) && (tx & 32)) ? 2048 : 0);
        unsigned tile = word(s->vram + (addr & 65534));
        unsigned y0 = (sy & (h - 1)) ^ ((tile & 32768) ? h - 1 : 0);
        bool flip = tile & 16384;
        unsigned x0 = (sx & (w - 1)) ^ (flip ? w - 1 : 0);
        unsigned number = (tile + x0 / 8 + 16 * (y0 / 8)) & 1023;
        unsigned at = base + number * 8 * bits + (y0 & 7) * 2;
        unsigned palette =
            (bits == 8 ? 0 : ((tile >> 10) & 7) << bits) + (mode == 0 ? 32 * layer : 0);
        unsigned key = (priority(r, layer, tile) << 4) | layer;
        unsigned run = mosaic > 1 ? mosaic : (8 - (sx & 7)) / scale;
        if (run > 256 - x)
            run = 256 - x;
        unsigned last = x + run;
        unsigned lo = word(s->vram + (at & 65534));
        unsigned hi = bits >= 4 ? word(s->vram + ((at + 16) & 65534)) : 0;
        for (; x < last; x++) {
            unsigned dot = x0 & 7;
            if (mosaic == 1)
                x0 += flip ? -scale : scale;
            if (out[x].key >= key || (mask && window(r, layer, x)))
                continue;
            unsigned u = lo >> (7 - dot), v = hi >> (7 - dot);
            unsigned c = (u & 1) | ((u >> 7) & 2) | ((v & 1) << 2) | ((v >> 5) & 8);
            if (bits == 8)
                c |= plane(s->vram, at + 32, 4, dot) << 4;
            if (c)
                out[x] = (pixel_t){palette + c, key};
        }
    }
}

static int sign13(int a)
{
    return ((a & 8191) ^ 4096) - 4096;
}
static int clip10(int a)
{
    return (a & 8192) ? (a | ~1023) : (a & 1023);
}
static void affine(const snes_t *s, pixel_t *out, unsigned bg, int y, bool mask)
{
    const uint8_t *r = s->ppu.regs;
    if (bg && !(r[51] & 64))
        return;
    const uint16_t *m = s->ppu.matrix;
    int a = (int16_t)m[0], b = (int16_t)m[1], c = (int16_t)m[2], d = (int16_t)m[3];
    int cx = sign13(m[4]), cy = sign13(m[5]);
    int dx = clip10(sign13(m[6]) - cx), dy = clip10(sign13(m[7]) - cy);
    if (r[26] & 2)
        y = 255 - y;
    int x0 = ((a * dx) & ~63) + ((b * dy) & ~63) + ((b * y) & ~63) + cx * 256;
    int y0 = ((c * dx) & ~63) + ((d * dy) & ~63) + ((d * y) & ~63) + cy * 256;
    for (int x = 0; x < 256; x++) {
        int col = (r[26] & 1) ? 255 - x : x;
        unsigned u = (x0 + a * col) >> 8, v = (y0 + c * col) >> 8;
        unsigned tile = 0;
        if ((r[26] & 128) && (u >= 1024 || v >= 1024)) {
            if (!(r[26] & 64))
                continue;
        } else
            tile = s->vram[((v & 1016) << 5) | ((u & 1016) >> 2)];
        unsigned pixel = s->vram[tile * 128 + 16 * (v & 7) + 2 * (u & 7) + 1];
        unsigned z = bg ? (pixel & 128 ? 8 : 2) : 5;
        if (bg)
            pixel &= 127;
        if (pixel && (out[x].key >> 4) < z && (!mask || !window(r, bg, x)))
            out[x] = (pixel_t){pixel, z * 16 + bg};
    }
}

static void objects(snes_t *s, unsigned row, pixel_t *obj)
{
    static const uint8_t widths[8][2] = {{8, 16},  {8, 32},  {8, 64},  {16, 32},
                                         {16, 64}, {32, 64}, {16, 32}, {16, 32}};
    snes_ppu_t *p = &s->ppu;
    unsigned sel = p->regs[1], size = sel >> 5;
    unsigned first = (p->regs[3] & 128) ? (p->oa >> 2) & 127 : 0;
    unsigned count = 0, slivers = 0;
    for (unsigned n = 0; n < 128; n++) {
        unsigned i = (first + n) & 127;
        const uint8_t *o = p->oam + 4 * i;
        unsigned high = (p->oam[512 + i / 4] >> ((i & 3) * 2)) & 3;
        unsigned w = widths[size][high >> 1], h = size == 6 ? w * 2 : size == 7 ? 32 : w;
        unsigned y = (row - o[1]) & 255;
        if (y >= h)
            continue;
        unsigned left = o[0] + 256 * (high & 1), attr = o[3];
        if (left > 256 && left + w <= 512)
            continue;
        if (++count > 32) {
            p->regs[62] |= 64;
            break;
        }
        if (attr & 128)
            y = h - 1 - y;
        unsigned base = (sel & 7) * 16384 + ((attr & 1) ? (((sel >> 3) & 3) + 1) * 8192 : 0);
        unsigned key = (3 + 3 * ((attr >> 4) & 3)) * 16 + 4;
        for (unsigned block = 0; block < w; block += 8) {
            unsigned sx = (left + block) & 511;
            if (left != 256 && sx >= 256 && sx + 8 <= 512)
                continue;
            if (++slivers > 34) {
                p->regs[62] |= 128;
                return;
            }
            unsigned tx = attr & 64 ? w - 8 - block : block;
            unsigned tile = ((o[2] + (y / 8) * 16) & 240) | ((o[2] + tx / 8) & 15);
            unsigned at = base + 32 * tile + 2 * (y & 7);
            for (unsigned dot = 0; dot < 8; dot++) {
                unsigned x = (sx + dot) & 511;
                if (x >= 256 || obj[x].key)
                    continue;
                unsigned v = plane(s->vram, at, 4, attr & 64 ? 7 - dot : dot);
                if (v)
                    obj[x] = (pixel_t){128 + ((attr >> 1) & 7) * 16 + v, key};
            }
        }
    }
}

static void screen(const snes_t *s, unsigned y, pixel_t *out, const pixel_t *obj, unsigned sub)
{
    static const uint8_t depth[8][4] = {{2, 2, 2, 2}, {4, 4, 2, 0}, {4, 4}, {8, 4},
                                        {8, 2},       {4, 2},       {4},    {8, 8}};
    const uint8_t *r = s->ppu.regs;
    unsigned layers = r[44 + sub], masks = r[46 + sub], mode = r[5] & 7;
    memset(out, 0, 256 * sizeof *out);
    for (unsigned bg = 0; bg < 4; bg++) {
        if (!(layers & (1 << bg)) || !depth[mode][bg])
            continue;
        if (mode == 7)
            affine(s, out, bg, y + 1, masks & (1 << bg));
        else
            tiled(s, out, bg, depth[mode][bg], y, masks & (1 << bg));
    }
    if (layers & 16)
        for (unsigned x = 0; x < 256; x++)
            if (obj[x].key > out[x].key && (!(masks & 16) || !window(r, 4, x)))
                out[x] = obj[x];
}

static bool blocked(unsigned select, bool inside)
{
    return select == 3 || (select == 1 && !inside) || (select == 2 && inside);
}

void snes_render(snes_t *s, unsigned y, snes_line_t output, void *user)
{
    pixel_t main[256], sub[256], obj[256]={{0}};
    uint16_t line[256];
    const uint8_t *r = s->ppu.regs;
    unsigned level = r[0] & 15, math = r[49], control = r[48];
    if ((r[0] & 128) || !level) {
        memset(line, 0, sizeof line);
        output(user, y, line);
        return;
    }
    bool blend = (control & 2) && (math & 63);
    if ((r[44] | (blend ? r[45] : 0)) & 16)
        objects(s, y, obj);
    screen(s, y, main, obj, 0);
    if (blend)
        screen(s, y, sub, obj, 1);
    for (unsigned x = 0; x < 256; x++) {
        unsigned col = s->ppu.palette[main[x].colour];
        if ((math & 63) || (control & 192)) {
            unsigned layer = main[x].key ? main[x].key & 15 : 5;
            bool inside = (control & 240) && window(r, 5, x);
            bool clip = blocked(control >> 6, inside);
            if (clip)
                col = 0;
            if ((math & (1 << layer)) && (layer != 4 || main[x].colour >= 192) &&
                !blocked((control >> 4) & 3, inside)) {
                bool use = blend && sub[x].key;
                unsigned other = use ? s->ppu.palette[sub[x].colour] : s->ppu.fixed;
                unsigned sum = 0;
                for (int shift = 0; shift < 15; shift += 5) {
                    int a = (col >> shift) & 31, b = (other >> shift) & 31;
                    int v = (math & 128) ? a - b : a + b;
                    if ((math & 64) && !clip && (!(control & 2) || use))
                        v >>= 1;
                    sum |= (unsigned)(v < 0 ? 0 : v > 31 ? 31 : v) << shift;
                }
                col = sum;
            }
        }
        if (level != 15) {
            unsigned scaled = 0;
            for (int shift = 0; shift < 15; shift += 5)
                scaled |= ((((col >> shift) & 31) * level + 7) / 15) << shift;
            col = scaled;
        }
        line[x] = col;
    }
    output(user, y, line);
}
