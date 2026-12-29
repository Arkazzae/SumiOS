#include "nes_internal.h"

/* Convert an address in one of the four logical name tables to cartridge
 * mirroring. Each physical table has 960 tiles and 64 attribute bytes. */
static inline unsigned table(const nes_t *n, unsigned addr)
{
    switch (n->mirror) {
    case MIRROR_LOW: return 0;
    case MIRROR_HIGH: return 1024;
    case MIRROR_VERTICAL: return addr & 1024;
    case MIRROR_HORIZONTAL: return (addr >> 1) & 1024;
    default: return addr & 3072;
    }
}

static inline unsigned palette(unsigned addr)
{
    return addr & (addr & 3 ? 31 : 15);
}

static uint8_t video(const nes_t *n, unsigned addr)
{
    if (addr < 0x2000)
        return n->chr[addr >> 10][addr & 1023];
    if (addr < 0x3f00)
        return n->names[table(n, addr) + (addr & 1023)];
    return n->palette[palette(addr)];
}

static unsigned port_address(nes_t *n)
{
    unsigned addr = n->v & 0x3fff;
    n->v = (n->v + (n->ctrl & 4 ? 32 : 1)) & 0x7fff;
    return addr;
}

uint8_t nes_port_read(nes_t *n, unsigned port)
{
    switch (port) {
    case 2:
        if (n->hit && n->dot >= n->hit)
            n->status |= 64;
        n->latch = n->status | (n->latch & 31);
        n->status &= 0x7f;
        n->second = false;
        break;
    case 4:
        n->latch = n->sprites[n->oam];
        break;
    case 7: {
        unsigned addr = port_address(n);
        /* Palette reads bypass the buffer but refill it from the table below. */
        n->latch = addr >= 0x3f00 ? video(n, addr) : n->buffer;
        n->buffer = video(n, addr >= 0x3f00 ? addr - 0x1000 : addr);
        break;
    }
    }
    return n->latch;
}

void nes_port_write(nes_t *n, unsigned port, uint8_t value)
{
    n->latch = value;
    switch (port) {
    case 0:
        if (value & ~n->ctrl & n->status & 0x80)
            n->nmi = true;
        n->ctrl = value;
        n->t = (n->t & 0x73ff) | ((value & 3) << 10);
        break;
    case 1:
        n->mask = value;
        break;
    case 3:
        n->oam = value;
        break;
    case 4:
        n->sprites[n->oam++] = value;
        n->marked = 0;
        break;
    case 5:
        if (!n->second) {
            n->t = (n->t & 0x7fe0) | (value >> 3);
            n->fine_x = value & 7;
        } else
            n->t = (n->t & 0x0c1f) | ((value & 7) << 12) | ((value & 248) << 2);
        n->second = !n->second;
        break;
    case 6:
        if (!n->second)
            n->t = (n->t & 255) | ((value & 63) << 8);
        else
            n->v = n->t = (n->t & 0x7f00) | value;
        n->second = !n->second;
        break;
    case 7: {
        unsigned addr = port_address(n);
        if (addr >= 0x3f00)
            n->palette[palette(addr)] = value & 63;
        else if (addr >= 0x2000)
            n->names[table(n, addr) + (addr & 1023)] = value;
        else if (!n->pages) {
            const uint8_t *page = n->chr[addr >> 10];
            n->chr_ram[(page - n->chr_ram) + (addr & 1023)] = value;
        }
        break;
    }
    }
}

/* End of visible line. Carry from fine Y into the tile row, then the
 * vertical table bit. A row of 31 can be set explicitly and wraps in place. */
void nes_scroll(nes_t *n)
{
    unsigned v = n->v;
    if ((v & 0x7000) < 0x7000)
        v += 0x1000;
    else {
        v &= 0x0fff;
        switch ((v >> 5) & 31) {
        case 29: v ^= 0x0800; v &= ~0x3e0u; break;
        case 31: v &= ~0x3e0u; break;
        default: v += 32; break;
        }
    }
    n->v = (v & 0x7be0) | (n->t & 0x041f);
}

/* Four dots written at once into the bytes of a line. */
typedef uint32_t __attribute__((may_alias)) dots_t;
enum { EACH = 0x01010101 };

/* Four bits of a pattern as four bytes, the leftmost dot first in memory. */
static const uint32_t spread[16] = {
    0x00000000, 0xff000000, 0x00ff0000, 0xffff0000, 0x0000ff00, 0xff00ff00, 0x00ffff00, 0xffffff00,
    0x000000ff, 0xff0000ff, 0x00ff00ff, 0xffff00ff, 0x0000ffff, 0xff00ffff, 0x00ffffff, 0xffffffff
};

/* The words that turn the two planes into the colours of one palette. */
typedef struct {
    uint32_t low, high, both;
} shades_t;

static inline uint32_t dots(uint32_t backdrop, const shades_t *c, unsigned lo, unsigned hi)
{
    uint32_t a = spread[lo], b = spread[hi];
    return backdrop ^ (a & c->low) ^ (b & c->high) ^ (a & b & c->both);
}

/* The two bytes of a background tile on this line. */
static inline const uint8_t *pattern(const uint8_t *const *chr, const uint8_t *tiles, unsigned v,
                                     unsigned row)
{
    unsigned index = tiles[v & 1023];
    return chr[index >> 6] + 16 * (index & 63) + row;
}

/* Colours go straight into the line. One bit a dot in solid tells where a
 * sprite behind the background is hidden and where sprite 0 hits it. */
static void background(nes_t *n, unsigned grey)
{
    shades_t shades[4];
    uint32_t backdrop = (n->palette[0] & grey) * EACH;
    for (int i = 0; i < 4; i++) {
        const uint8_t *p = n->palette + 4 * i;
        uint32_t low = (p[1] & grey) * EACH, high = (p[2] & grey) * EACH;
        shades[i].low = backdrop ^ low;
        shades[i].high = backdrop ^ high;
        shades[i].both = backdrop ^ low ^ high ^ (p[3] & grey) * EACH;
    }
    unsigned v = n->v & 0x7fff, fine = v >> 12;
    const uint8_t *tiles = n->names + table(n, v), *const *chr = n->chr + ((n->ctrl & 16) >> 2);
    dots_t *out = (dots_t *)n->line;
    const shades_t *c = shades;
    uint8_t *solid = n->solid, *end = solid + NES_WIDTH / 8 + 1;
    for (bool fresh = true; solid < end; out += 2) {
        if (fresh || !(v & 1)) {
            unsigned attr = tiles[960 + ((v >> 4) & 56) + ((v >> 2) & 7)];
            c = &shades[(attr >> (((v >> 4) & 4) | (v & 2))) & 3];
            fresh = false;
        }
        const uint8_t *tile = pattern(chr, tiles, v, fine);
        unsigned lo = tile[0], hi = tile[8];
        *solid++ = (uint8_t)(lo | hi);
        if (lo | hi) {
            out[0] = dots(backdrop, c, lo >> 4, hi >> 4);
            out[1] = dots(backdrop, c, lo & 15, hi & 15);
        } else
            out[0] = out[1] = backdrop;
        if ((v & 31) == 31) {
            v ^= 0x41f;
            tiles = n->names + table(n, v);
        } else
            v++;
    }
}

/* Nobody sees this line. Only the two tiles below a sprite matter. */
static void below(nes_t *n, unsigned at)
{
    unsigned v = n->v & 0x7fff;
    const uint8_t *const *chr = n->chr + ((n->ctrl & 16) >> 2);
    for (unsigned end = at + 2; at < end; at++) {
        unsigned column = (v & 31) + at;
        unsigned w = (v & ~31u) | (column & 31);
        if (column & 32)
            w ^= 0x400;
        const uint8_t *tile = pattern(chr, n->names + table(n, w), w, v >> 12);
        n->solid[at] = tile[0] | tile[8];
    }
}

/* Whether any sprite touches line y. The lines are marked once for each
 * change of the sprites or of their height. */
bool nes_covered(nes_t *n, int y)
{
    unsigned height = n->ctrl & 32 ? 16 : 8;
    if (n->marked != height) {
        memset(n->covered, 0, sizeof n->covered);
        for (int i = 0; i < 256; i += 4) {
            unsigned first = n->sprites[i] + 1u;
            if (first >= NES_HEIGHT)
                continue;
            unsigned shift = first & 31;
            uint32_t rows = (1u << height) - 1;
            n->covered[first >> 5] |= rows << shift;
            if (shift + height > 32)
                n->covered[(first >> 5) + 1] |= rows >> (32 - shift);
        }
        n->marked = (uint8_t)height;
    }
    return n->covered[y >> 5] >> (y & 31) & 1;
}

static inline unsigned mirrored(unsigned bits)
{
    static const uint8_t reverse[16] = {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
    return reverse[bits & 15] << 4 | reverse[bits >> 4];
}

/* Eight bits that start anywhere in a row of bits, the leftmost dot highest. */
static inline unsigned eight(const uint8_t *bits, unsigned at)
{
    return ((bits[at >> 3] << 8 | bits[(at >> 3) + 1]) >> (8 - (at & 7))) & 255;
}

/* The sprites of a line. pixels is NULL when nobody sees it: then only the
 * hit of sprite 0 and the overflow flag are found. */
static void objects(nes_t *n, int y, uint8_t *pixels, unsigned grey)
{
    unsigned height = n->ctrl & 32 ? 16 : 8;
    int count = 0;
    bool behind = n->mask & 8;
    if (pixels)
        memset(n->taken, 0, sizeof n->taken);
    for (int i = 0; i < 256; i += 4) {
        const uint8_t *s = n->sprites + i;
        unsigned row = (unsigned)(y - 1 - s[0]);
        if (row >= height)
            continue;
        if (++count == 9) {
            n->status |= 32;
            break;
        }
        if (!pixels && (i || !behind || (n->status & 64))) {
            if (n->status & 32)
                break;
            continue;
        }
        unsigned attr = s[2], x = s[3];
        if (attr & 128)
            row = height - 1 - row;
        unsigned tile = height == 16 ? (s[1] & 254) + (row >> 3) : s[1];
        unsigned page = height == 16 ? s[1] & 1 : (n->ctrl >> 3) & 1;
        const uint8_t *data = n->chr[page * 4 + (tile >> 6)] + (tile & 63) * 16 + (row & 7);
        unsigned lo = data[0], hi = data[8];
        if (attr & 64) {
            lo = mirrored(lo);
            hi = mirrored(hi);
        }
        unsigned dot = lo | hi, at = x + n->fine_x;
        if (x > NES_WIDTH - 8)
            dot &= 255u << (x - (NES_WIDTH - 8));
        if (x < 8 && !(n->mask & 4))
            dot &= 255u >> (8 - x);
        if (!dot)
            continue;
        unsigned under = 0;
        if (behind) {
            if (!pixels) {
                below(n, at >> 3);
                if (!(n->mask & 2)) { /* the first eight dots show no background */
                    unsigned end = n->fine_x + 8u;
                    if (at < end)
                        dot &= 255u >> (end - at);
                }
            }
            under = eight(n->solid, at);
        }
        if (!i) {
            unsigned both = dot & under;
            int hit = both ? (int)x + 1 + __builtin_clz(both) - 24 : 0;
            if (hit < NES_WIDTH)
                n->hit = hit;
        }
        if (!pixels)
            continue;
        /* An earlier sprite wins even when it is behind the background. */
        dot &= ~eight(n->taken, at);
        n->taken[at >> 3] |= (uint8_t)(dot >> (at & 7));
        n->taken[(at >> 3) + 1] |= (uint8_t)(dot << (8 - (at & 7)));
        if (attr & 32)
            dot &= ~under;
        const uint8_t *colours = n->palette + 16 + (attr & 3) * 4;
        for (uint8_t *p = pixels + x; dot; p++, lo <<= 1, hi <<= 1, dot = (dot << 1) & 255)
            if (dot & 128)
                *p = colours[(lo >> 7 & 1) | (hi >> 6 & 2)] & grey;
    }
}

void nes_picture(nes_t *n, int y, nes_scanline_t line, void *user)
{
    bool sprites = (n->mask & 16) && nes_covered(n, y);
    if (!line) {
        if (sprites)
            objects(n, y, NULL, 0);
        return;
    }
    unsigned grey = n->mask & 1 ? 0x30 : 0x3f;
    uint8_t *pixels = n->line + n->fine_x;
    if (n->mask & 8) {
        background(n, grey);
        if (!(n->mask & 2)) {
            memset(pixels, n->palette[0] & grey, 8);
            n->solid[0] = 0;
            n->solid[1] &= 255u >> n->fine_x;
        }
    } else
        memset(pixels, n->palette[0] & grey, NES_WIDTH);
    if (sprites)
        objects(n, y, pixels, grey);
    line(user, y, pixels);
}
