/* 1 KiB pages. Uniform work RAM (including the BIOS clear) needs only
 * a 32-bit pattern. The ROM and work RAM share every other free byte. */
#include "internal.h"

static bool transfer(gba_t *g, unsigned tag, uint8_t *page, bool write)
{
    if (!g->swap) {
        g->error = GBA_MEMORY;
        return false;
    }
    if (write)
        g->writes++;
    else
        g->reads++;
    if (g->reads + g->writes > GBA_IO_LIMIT) {
        g->error = GBA_BUSY;
        return false;
    }
    if (!g->back[tag])
        g->back[tag] = ++g->swapped;
    if (g->swap(g->user, (g->back[tag] - 1) * GBA_PAGE, page, write))
        return true;
    g->error = GBA_IO;
    return false;
}
static bool evict(gba_t *g, unsigned i)
{
    unsigned tag = g->tag[i];
    if (g->last_tag == tag)
        g->last_tag = 0;
    if (tag < CART_BASE) {
        if (g->changed[i]) {
            uint8_t *p = g->pool + i * GBA_PAGE;
            uint32_t first = rd32(p);
            unsigned n = 4;
            while (n < GBA_PAGE && rd32(p + n) == first)
                n += 4;
            if (n == GBA_PAGE) {
                g->fill[tag] = first;
                /* Keep its disk slot reserved, but mark it stale. */
                g->back[tag] |= 0x8000;
            } else {
                g->back[tag] &= 0x7fff;
                if (!transfer(g, tag, p, true))
                    return false;
            }
        }
        g->resident[tag] = 0;
    }
    return true;
}
uint8_t *gba_page(gba_t *g, unsigned tag, bool write)
{
    if (g->error)
        return NULL;
    unsigned slot = g->slots;
    if (tag < CART_BASE) {
        if (g->resident[tag])
            slot = g->resident[tag] - 1;
        else if (!write && (!g->back[tag] || (g->back[tag] & 0x8000)))
            return NULL;
    } else {
        /* The last code page is usually revisited after a data read. A
         * direct-mapped hint avoids walking the pool on each such switch. */
        unsigned hint = g->rom_hint[tag & 255];
        if (hint < g->used && g->tag[hint] == tag)
            slot = hint;
        else
            for (unsigned i = 0; i < g->used; i++)
                if (g->tag[i] == tag) {
                    slot = i;
                    break;
                }
    }
    if (slot == g->slots) {
        if (g->used < g->slots)
            slot = g->used++;
        else {
            slot = 0;
            for (unsigned i = 1; i < g->used; i++) {
                /* Favour keeping recently written RAM over an equally hot ROM page. */
                unsigned age = g->clock - g->stamp[i], oldest = g->clock - g->stamp[slot];
                if (age + (g->changed[slot] ? g->slots / 2 : 0) >
                    oldest + (g->changed[i] ? g->slots / 2 : 0))
                    slot = i;
            }
            if (!evict(g, slot))
                return NULL;
        }
        uint8_t *p = g->pool + slot * GBA_PAGE;
        g->tag[slot] = tag;
        g->changed[slot] = false;
        if (tag < CART_BASE) {
            if (g->back[tag] && !(g->back[tag] & 0x8000)) {
                if (!transfer(g, tag, p, false)) {
                    g->tag[slot] = NO_PAGE;
                    return NULL;
                }
            } else {
                uint32_t v = g->fill[tag];
                for (unsigned j = 0; j < GBA_PAGE; j += 4)
                    wr32(p + j, v);
            }
            g->resident[tag] = slot + 1;
        } else {
            unsigned offset = (tag - CART_BASE) * GBA_PAGE;
            if (++g->reads + g->writes > GBA_IO_LIMIT) {
                g->tag[slot] = NO_PAGE;
                g->error = GBA_BUSY;
                return NULL;
            }
            unsigned bytes = g->size - offset;
            if (bytes > GBA_PAGE)
                bytes = GBA_PAGE;
            if (bytes < GBA_PAGE)
                memset(p, 0xff, GBA_PAGE);
            if (!g->rom(g->user, offset, p, bytes)) {
                g->tag[slot] = NO_PAGE;
                g->error = GBA_IO;
                return NULL;
            }
        }
    }
    g->stamp[slot] = ++g->clock;
    g->changed[slot] |= write;
    uint8_t *p = g->pool + slot * GBA_PAGE;
    if (tag >= CART_BASE) {
        g->rom_hint[tag & 255] = slot;
        g->last = p;
        g->last_tag = tag;
    }
    return p;
}
/* Make a page of one repeated word. It needs no slot unless it has one already. */
void gba_uniform(gba_t *g, unsigned tag, uint32_t v)
{
    g->fill[tag] = v;
    g->back[tag] |= 0x8000;
    if (g->resident[tag]) {
        unsigned i = g->resident[tag] - 1;
        uint8_t *p = g->pool + i * GBA_PAGE;
        for (unsigned j = 0; j < GBA_PAGE; j += 4)
            wr32(p + j, v);
        g->changed[i] = false;
    }
}
bool gba_save_page(gba_t *g, unsigned i, void *data, bool load)
{
    if (i >= gba_chip_bytes(g) / GBA_PAGE || !data)
        return false;
    unsigned tag = SAVE_BASE + i, n = 4;
    if (load) {
        while (n < GBA_PAGE && rd32((uint8_t *)data + n) == rd32(data))
            n += 4;
        if (n == GBA_PAGE)
            gba_uniform(g, tag, rd32(data));
        else {
            uint8_t *p = gba_page(g, tag, true);
            if (p)
                memcpy(p, data, GBA_PAGE);
        }
    } else if (!g->resident[tag] && g->back[tag] && !(g->back[tag] & 0x8000))
        return transfer(g, tag, data, false); /* Leave the pool alone. */
    else {
        const uint8_t *p = gba_page(g, tag, false);
        if (p)
            memcpy(data, p, GBA_PAGE);
        else
            for (n = 0; n < GBA_PAGE; n += 4)
                wr32((uint8_t *)data + n, g->fill[tag]);
    }
    return !g->error;
}
static unsigned get(const uint8_t *p, unsigned width)
{
    return width == 4 ? rd32(p) : width == 2 ? rd16(p) : *p;
}
static void put(uint8_t *p, uint32_t v, unsigned width)
{
    if (width == 4)
        wr32(p, v);
    else if (width == 2)
        wr16(p, v);
    else
        *p = v;
}
static unsigned mask(unsigned width)
{
    return width == 4 ? ~0u : width == 2 ? 65535 : 255;
}
static unsigned data_read(gba_t *g, uint32_t a, unsigned w)
{
    unsigned high = a >> 24;
    if (high == 14 || high == 15)
        return (gba_chip_read(g, a) * 0x01010101u) & mask(w);
    if (serial(g, a))
        return gba_serial_read(g);
    a &= ~(w - 1);
    switch (high) {
    case 0:
        if (a < 16384)
            return rotate(g->latch, (a & 3) * 8) & mask(w);
        break;
    case 2: {
        unsigned tag = (a >> 10) & 255;
        uint8_t *p = gba_page(g, tag, false);
        return p ? get(p + (a & 1023), w) : (g->fill[tag] >> ((a & 3) * 8)) & mask(w);
    }
    case 3:
        return get(g->iwram + (a & 32767), w);
    case 4:
        if (a < 0x4000400)
            return get((uint8_t *)g->io + (a & 1023), w);
        break;
    case 5:
        return get((uint8_t *)g->palette + (a & 1023), w);
    case 6:
        return get(g->vram + vaddr(a), w);
    case 7:
        return get((uint8_t *)g->oam + (a & 1023), w);
    case 8:
    case 9:
    case 10:
    case 11:
    case 12:
    case 13: {
        if ((a & 0x1ffffff) >= g->size) {
            unsigned v = (a >> 1) & 65535;
            return w == 4 ? v | ((v + 1) << 16) : w == 2 ? v : (v >> ((a & 1) * 8)) & 255;
        }
        const uint8_t *p = cartridge(g, a);
        return p ? get(p + (a & 1023), w) : 0;
    }
    }
    return 0;
}
uint32_t gba_read(gba_t *g, uint32_t a, unsigned w)
{
    g->penalty += cost(g, a, w, false);
    g->cpu.data_bus = true;
    return data_read(g, a, w);
}
void gba_write(gba_t *g, uint32_t a, uint32_t v, unsigned w)
{
    unsigned high = a >> 24;
    g->penalty += cost(g, a, w, false);
    g->cpu.data_bus = true;
    if (high == 14 || high == 15) {
        gba_chip_write(g, a, (v >> ((a & (w - 1)) * 8)) & 255);
        return;
    }
    if (serial(g, a)) {
        gba_serial_write(g, v);
        return;
    }
    a &= ~(w - 1);
    switch (high) {
    case 2: {
        unsigned tag = (a >> 10) & 255;
        if (!g->resident[tag] && (!g->back[tag] || (g->back[tag] & 0x8000)) &&
            ((v ^ (g->fill[tag] >> ((a & 3) * 8))) & mask(w)) == 0)
            return;
        uint8_t *p = gba_page(g, tag, true);
        if (p)
            put(p + (a & 1023), v, w);
        break;
    }
    case 3:
        put(g->iwram + (a & 32767), v, w);
        break;
    case 4:
        if (a >= 0x4000400)
            break;
        a &= 1023;
        if (w == 1)
            gba_io(g, a & ~1u, (v & 255) << ((a & 1) * 8), 255 << ((a & 1) * 8));
        else {
            gba_io(g, a, v & 65535, 65535);
            if (w == 4)
                gba_io(g, a + 2, v >> 16, 65535);
        }
        break;
    case 5:
        if (w == 1)
            g->palette[(a >> 1) & 511] = (v & 255) * 257;
        else
            put((uint8_t *)g->palette + (a & 1023), v, w);
        break;
    case 6: {
        unsigned off = vaddr(a);
        if (w == 1) {
            if (off < ((REG(0) & 7) >= 3 ? 0x14000u : 0x10000u))
                wr16(g->vram + (off & ~1u), (v & 255) * 257);
        } else
            put(g->vram + off, v, w);
        break;
    }
    case 7:
        if (w != 1)
            put((uint8_t *)g->oam + (a & 1023), v, w);
        break;
    }
}
/* Coalesce complete fills instead of evicting every page on reset. */
void gba_fill(gba_t *g, unsigned a, unsigned bytes, uint32_t v)
{
    while (bytes >= 4 && !g->error) {
        if ((a >> 24) == 2 && !(a & 1023) && bytes >= 1024) {
            gba_uniform(g, (a >> 10) & 255, v);
            a += 1024;
            bytes -= 1024;
        } else {
            gba_write(g, a, v, 4);
            a += 4;
            bytes -= 4;
        }
    }
}
gba_result_t gba_init(gba_t *g, size_t bytes, void *user, unsigned size, gba_rom_t rom,
                      gba_swap_t swap)
{
    if (!g || bytes < sizeof(*g) + 16 * GBA_PAGE)
        return GBA_MEMORY;
    memset(g, 0, sizeof *g);
    if (size < 192 || size > GBA_MAX || !rom)
        return GBA_BAD;
    g->slots = (bytes - sizeof *g) / GBA_PAGE;
    if (g->slots > GBA_SLOTS)
        g->slots = GBA_SLOTS;
    g->pool = (uint8_t *)(g + 1);
    g->rom = rom;
    g->swap = swap;
    g->user = user;
    g->size = size;
    for (unsigned i = SAVE_BASE; i < GBA_WRITABLE; i++)
        g->fill[i] = ~0u;
    g->cpu.pc = 0x08000000;
    g->cpu.psr = 31;
    g->cpu.r[13] = 0x03007f00;
    g->cpu.bank[2][0] = 0x03007fa0;
    g->cpu.bank[3][0] = 0x03007fe0;
    g->latch = 0xe129f000;
    gba_io(g, 0x204, 0, 65535);
    REG(0) = 128;
    REG(0x20) = REG(0x26) = REG(0x30) = REG(0x36) = 256;
    REG(0x130) = 1023;
    REG(0x300) = 1;
    REG(0x88) = 0x200;
    const uint8_t *header = cartridge(g, 0x08000000);
    if (!header)
        return g->error;
    if (header[0xb2] != 0x96 && (header[3] & 0xfe) != 0xea)
        return GBA_BAD;
    return GBA_OK;
}
