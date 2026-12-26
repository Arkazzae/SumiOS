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

static void background(nes_t *n)
{
    unsigned page = (n->ctrl & 16) >> 2;
    unsigned v = n->v;
    int fine = (v >> 12) & 7;
    const uint8_t *tiles = n->names + table(n, v);
    for (int x = 0; x < NES_WIDTH + 8; x += 8) {
        unsigned index = tiles[v & 1023];
        const uint8_t *tile = n->chr[page + (index >> 6)] + 16 * (index & 63) + fine;
        uint8_t lo = tile[0], hi = tile[8];
        unsigned attr = tiles[960 + ((v >> 4) & 56) + ((v >> 2) & 7)];
        unsigned base = ((attr >> (((v >> 4) & 4) | (v & 2))) & 3) * 4;
        for (int i = 0; i < 8; i++) {
            unsigned pixel = ((lo >> (7 - i)) & 1) | (((hi >> (7 - i)) & 1) << 1);
            n->line[x + i] = pixel ? (uint8_t)(base + pixel) : 0;
        }
        if ((v & 31) == 31) {
            v ^= 0x41f;
            tiles = n->names + table(n, v);
        } else
            v++;
    }
}

static void objects(nes_t *n, int y, uint8_t *pixels)
{
    int height = n->ctrl & 32 ? 16 : 8;
    int count = 0, first = n->mask & 4 ? 0 : 8;
    for (int i = 0; i < 256; i += 4) {
        const uint8_t *s = n->sprites + i;
        int row = y - s[0] - 1;
        if ((unsigned)row >= (unsigned)height)
            continue;
        if (++count == 9) {
            n->status |= 32;
            break;
        }
        unsigned attr = s[2];
        if (attr & 128)
            row = height - 1 - row;
        int tile = height == 16 ? (s[1] & 254) + row / 8 : s[1];
        int page = height == 16 ? s[1] & 1 : (n->ctrl >> 3) & 1;
        const uint8_t *data = n->chr[page * 4 + (tile >> 6)] + (tile & 63) * 16 + (row & 7);
        for (int j = 0; j < 8; j++) {
            int x = s[3] + j;
            if (x < first || x >= NES_WIDTH || (pixels[x] & 128))
                continue;
            int shift = attr & 64 ? j : 7 - j;
            unsigned colour = ((data[0] >> shift) & 1) | (((data[8] >> shift) & 1) << 1);
            if (!colour)
                continue;
            if (!i && pixels[x] && x < 255 && !n->hit)
                n->hit = x + 1;
            /* An earlier sprite wins even when it is behind the background. */
            if (!(attr & 32) || !pixels[x])
                pixels[x] = (uint8_t)(16 + (attr & 3) * 4 + colour);
            pixels[x] |= 128;
        }
    }
}

void nes_picture(nes_t *n, int y, nes_scanline_t line, void *user)
{
    uint8_t *pixels = n->line + n->fine_x;
    if (n->mask & 8) {
        background(n);
        if (!(n->mask & 2))
            memset(pixels, 0, 8);
    } else
        memset(pixels, 0, NES_WIDTH);
    if (n->mask & 16)
        objects(n, y, pixels);
    if (line) {
        unsigned mask = n->mask & 1 ? 0x30 : 0x3f;
        for (int x = 0; x < NES_WIDTH; x++)
            pixels[x] = (uint8_t)(n->palette[pixels[x] & 31] & mask);
        line(user, y, pixels);
    }
}
