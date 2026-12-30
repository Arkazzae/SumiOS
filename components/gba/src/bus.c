/* Pages of 512 bytes. Uniform work RAM (including the BIOS clear) needs only
 * a 32-bit pattern. The ROM and work RAM share every other free byte. */
#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("Os")
#endif
#include "internal.h"

static bool transfer(gba_t *g, unsigned tag, uint8_t *page, bool write)
{
    if (!g->swap) {
        gba_fail(g, GBA_MEMORY);
        return false;
    }
    if (write)
        g->writes++;
    else
        g->reads++;
    if (g->reads + g->writes > GBA_IO_LIMIT) {
        gba_fail(g, GBA_BUSY);
        return false;
    }
    if (!g->back[tag])
        g->back[tag] = ++g->swapped;
    if (g->swap(g->user, (g->back[tag] - 1) * GBA_PAGE, page, write))
        return true;
    gba_fail(g, GBA_IO);
    return false;
}
/* What a slot holds. */
enum { WRITABLE = 1, CHANGED = 2 };
static bool evict(gba_t *g, unsigned i)
{
    unsigned tag = g->tag[i];
    if (g->kind[i] & CHANGED) {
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
    if (g->kind[i] & WRITABLE)
        g->resident[tag] = 0;
    else {
        /* An empty slot, after an error, is in no chain. */
        uint8_t *at = &g->chain[tag & 255];
        while (*at && *at != i + 1)
            at = &g->after[*at - 1];
        if (*at)
            *at = g->after[i];
    }
    g->kind[i] = 0;
    return true;
}
/* Forget the pages in use. While they are linked, nobody counts their use: so each
 * miss marks the linked ones as fresh and lets them be linked again. */
void gba_unlink(gba_t *g)
{
    /* A link is usable only on a tag match. Leave the base alone
     * instead of clearing both arrays one byte at a time. */
    for (unsigned i = 0; i < GBA_LINKS; i++)
        g->link[0][i].tag = g->link[1][i].tag = ~0u;
}
static void refresh(gba_t *g)
{
    g->clock++;
    for (unsigned write = 0; write < 2; write++)
        for (unsigned i = 0; i < GBA_LINKS; i++) {
            const gba_link_t *l = &g->link[write][i];
            uintptr_t at = l->base + (l->tag << PAGE_BITS) - (uintptr_t)g->pool;
            if (l->tag != ~0u && at < g->used * GBA_PAGE)
                g->stamp[at / GBA_PAGE] = g->clock;
        }
    uintptr_t at = (uintptr_t)g->code - (uintptr_t)g->pool;
    if (at < g->used * GBA_PAGE)
        g->stamp[at / GBA_PAGE] = g->clock;
    gba_unlink(g);
}
/* The page used longest ago makes room, one of the cartridge before one that was
 * written. A frame that needs a little more than there is would throw each page out
 * just before its next use. So once a frame has read some, any page may go. */
static unsigned victim(gba_t *g)
{
    unsigned most = 0, slot = 0;
    refresh(g);
    unsigned any = g->clock * 0x9e3779b1u >> 8;
    if (g->reads > 64)
        for (unsigned i = 0, at = any % g->used; i < g->used; i++, at++) {
            if (at == g->used)
                at = 0;
            if (g->stamp[at] != g->clock && !(g->kind[at] & CHANGED))
                return at;
        }
    for (unsigned i = 0; i < g->used; i++) {
        unsigned age = (uint16_t)(g->clock - g->stamp[i]) * 2 + !(g->kind[i] & CHANGED) + 1;
        if (age > most && g->pool + i * GBA_PAGE != g->code) {
            most = age;
            slot = i;
        }
    }
    return slot;
}
uint8_t *gba_page(gba_t *g, unsigned tag, bool write)
{
    if (g->error)
        return NULL;
    unsigned slot = 0;
    bool cart = tag >= CART_BASE;
    if (!cart) {
        slot = g->resident[tag];
        if (!slot && !write && (!g->back[tag] || (g->back[tag] & 0x8000)))
            return NULL;
    } else {
        tag -= CART_BASE;
        slot = g->chain[tag & 255];
        while (slot && g->tag[slot - 1] != tag)
            slot = g->after[slot - 1];
    }
    if (!slot--) {
        if (g->used < g->slots)
            slot = g->used++;
        else {
            slot = victim(g);
            if (!evict(g, slot))
                return NULL;
        }
        uint8_t *p = g->pool + slot * GBA_PAGE;
        if (cart) {
            unsigned offset = tag * GBA_PAGE, bytes = g->size - offset;
            if (bytes > GBA_PAGE)
                bytes = GBA_PAGE;
            else
                memset(p, 0xff, GBA_PAGE);
            if (++g->reads + g->writes > GBA_IO_LIMIT) {
                gba_fail(g, GBA_BUSY);
                return NULL;
            }
            if (!g->rom(g->user, offset, p, bytes)) {
                gba_fail(g, GBA_IO);
                return NULL;
            }
            g->after[slot] = g->chain[tag & 255];
            g->chain[tag & 255] = slot + 1;
        } else {
            if (g->back[tag] && !(g->back[tag] & 0x8000)) {
                if (!transfer(g, tag, p, false))
                    return NULL;
            } else {
                uint32_t v = g->fill[tag];
                for (unsigned j = 0; j < GBA_PAGE; j += 4)
                    wr32(p + j, v);
            }
            g->resident[tag] = slot + 1;
            g->kind[slot] = WRITABLE;
        }
        g->tag[slot] = tag;
    }
    g->stamp[slot] = g->clock;
    if (write)
        g->kind[slot] = WRITABLE | CHANGED;
    return g->pool + slot * GBA_PAGE;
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
        g->kind[i] = WRITABLE;
        gba_unlink(g);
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
static uint32_t get(const uint8_t *p, unsigned width)
{
    return width == 4 ? *(const word_t *)p : width == 2 ? *(const half_t *)p : *p;
}
static void put(uint8_t *p, uint32_t v, unsigned width)
{
    if (width == 4)
        *(word_t *)p = v;
    else if (width == 2)
        *(half_t *)p = v;
    else
        *p = v;
}
static unsigned mask(unsigned width)
{
    return width == 4 ? ~0u : width == 2 ? 65535 : 255;
}
uint8_t *gba_link(gba_t *g, uint32_t a, bool write)
{
    if (write)
        video_write(g, a >> 24);
    gba_link_t *l = &g->link[write][(a >> PAGE_BITS) & (GBA_LINKS - 1)];
    uint8_t *p = NULL;
    if (l->tag == a >> PAGE_BITS)
        return (uint8_t *)(l->base + (a & ~INSIDE));
    unsigned region = a >> 24, tag = (a >> PAGE_BITS) & (WORK_PAGES - 1);
    switch (region) {
    case 2:
        p = gba_page(g, tag, write);
        break;
    case 3:
        p = g->iwram + (a & 0x7fff & ~INSIDE);
        break;
    case 5:
        p = (uint8_t *)g->palette + (a & 1023 & ~INSIDE);
        break;
    case 6:
        p = g->vram + vaddr(a & ~INSIDE);
        break;
    case 7:
        p = (uint8_t *)g->oam + (a & 1023 & ~INSIDE);
        break;
    case 8 ... 13:
        if (write || (region == 13 && g->chip == GBA_EEPROM) ||
            (a & 0x1ffffff & ~INSIDE) + GBA_PAGE > g->size)
            return NULL;
        p = gba_page(g, rom_tag(a), false);
        break;
    }
    if (p) {
        l->tag = a >> PAGE_BITS;
        l->base = (uintptr_t)p - (a & ~INSIDE);
    }
    return p;
}
uint32_t gba_look(gba_t *g, uint32_t a, unsigned w)
{
    const uint8_t *p = a >> 24 == 4 ? NULL : gba_link(g, a, false);
    return p ? get(p + (a & (GBA_PAGE - w)), w) : gba_data(g, a, w);
}
uint32_t gba_data(gba_t *g, uint32_t a, unsigned w)
{
    unsigned high = a >> 24;
    if (high >= 14 && high < 16) {
        gba_drop(g);
        return (gba_chip_read(g, a) * 0x01010101u) & mask(w);
    }
    if (serial(g, a)) {
        gba_drop(g);
        return gba_serial_read(g);
    }
    a &= ~(w - 1);
    switch (high) {
    case 0:
        if (a < 16384)
            return rotate(g->latch, (a & 3) * 8) & mask(w);
        break;
    case 2: {
        unsigned tag = (a >> PAGE_BITS) & (WORK_PAGES - 1);
        uint8_t *p = gba_page(g, tag, false);
        return p ? get(p + (a & INSIDE), w) : (g->fill[tag] >> ((a & 3) * 8)) & mask(w);
    }
    case 3:
        return get(g->iwram + (a & 32767), w);
    case 4:
        if (a >= 0x4000400)
            break;
        if ((a & 0x3f0) == 0x100) {
            gba_sync(g);
            gba_drop(g);
        }
        /* An event changes these: the line and the interrupts that wait. The buttons
         * change only between two frames, where no loop is asleep. */
        if ((a & ~3u) == 0x4000004 || (a & ~3u) == 0x4000200)
            g->loop.looks = true;
        return get((uint8_t *)g->io + (a & 1023), w);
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
        return p ? get(p + (a & INSIDE), w) : 0;
    }
    }
    return 0;
}
uint32_t gba_read(gba_t *g, uint32_t a, unsigned w)
{
    g->penalty += cost(g, a, w, false);
    g->cpu.data_bus = true;
    return gba_look(g, a, w);
}
void gba_write(gba_t *g, uint32_t a, uint32_t v, unsigned w)
{
    g->penalty += cost(g, a, w, false);
    g->cpu.data_bus = true;
    gba_store(g, a, v, w);
}
/* A store while a loop is watched. True when it changes nothing. */
static bool watched(gba_t *g, uint32_t a, uint32_t v, unsigned w)
{
    gba_loop_t *l = &g->loop;
    unsigned shift = (a & 3 & (0u - w)) * 8;
    a &= a >> 24 == 3 ? 0x03007ffc : 0x0203fffc;
    uint32_t old = gba_data(g, a, 4);
    if (((old >> shift ^ v) & mask(w)) == 0)
        return true;
    unsigned i = 0;
    while (i < l->words && l->word[i].at != a)
        i++;
    if (i == GBA_WORDS)
        gba_drop(g);
    else if (i == l->words) {
        l->word[i].at = a;
        l->word[i].old = old;
        l->words++;
    }
    return false;
}
void gba_store(gba_t *g, uint32_t a, uint32_t v, unsigned w)
{
    unsigned high = a >> 24;
    if (w == 1)
        video_write(g, high);
    if (g->loop.watch) {
        if (high != 2 && high != 3)
            gba_drop(g);
        else if (watched(g, a, v, w))
            return;
    }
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
        unsigned tag = (a >> PAGE_BITS) & (WORK_PAGES - 1);
        if (!g->resident[tag] && (!g->back[tag] || (g->back[tag] & 0x8000)) &&
            ((v ^ (g->fill[tag] >> ((a & 3) * 8))) & mask(w)) == 0)
            return;
        uint8_t *p = g->loop.watch ? gba_page(g, tag, true) : gba_link(g, a, true);
        if (p)
            put(p + (a & INSIDE), v, w);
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
            put(gba_link(g, a, true) + (a & INSIDE), v, w);
        break;
    case 6: {
        unsigned off = vaddr(a);
        if (w == 1) {
            if (off < ((REG(0) & 7) >= 3 ? 0x14000u : 0x10000u))
                wr16(g->vram + (off & ~1u), (v & 255) * 257);
        } else
            put(gba_link(g, a, true) + (a & INSIDE), v, w);
        break;
    }
    case 7:
        if (w != 1)
            put(gba_link(g, a, true) + (a & INSIDE), v, w);
        break;
    }
}
/* Units that lie on one page of the source and on one of the target, with their clocks.
 * 0 when they have to go one by one: from or to I/O, or on a page that a uniform value
 * stands for as long as only that value is written. */
unsigned gba_copy(gba_t *g, uint32_t from, uint32_t to, unsigned count, unsigned w)
{
    unsigned tag = (to >> PAGE_BITS) & (WORK_PAGES - 1);
    unsigned in = from & (GBA_PAGE - w), out = to & (GBA_PAGE - w);
    unsigned room = (GBA_PAGE - (in > out ? in : out)) / w, n = count < room ? count : room;
    if (n < 2 || from >> 24 == 4 || g->loop.watch || (to >> 24 == 2 && !g->resident[tag]))
        return 0;
    const uint8_t *source = gba_link(g, from, false);
    uint8_t *target = source ? gba_link(g, to, true) : NULL;
    if (!target)
        return 0;
    if (w == 4)
        for (unsigned i = 0; i < n; i++)
            ((word_t *)(target + out))[i] = ((const word_t *)(source + in))[i];
    else
        for (unsigned i = 0; i < n; i++)
            ((half_t *)(target + out))[i] = ((const half_t *)(source + in))[i];
    g->penalty += n * (cost(g, from, w, false) + cost(g, to, w, false));
    g->cpu.data_bus = true;
    return n;
}
/* Coalesce complete fills instead of evicting every page on reset. Whole KiB cost
 * no clocks here: that is part of the timing, whatever the size of a page is. */
void gba_fill(gba_t *g, unsigned a, unsigned bytes, uint32_t v)
{
    while (bytes >= 4 && !g->error) {
        if ((a >> 24) == 2 && !(a & 1023) && bytes >= 1024) {
            for (unsigned end = a + 1024; a < end; a += GBA_PAGE)
                gba_uniform(g, (a >> PAGE_BITS) & (WORK_PAGES - 1), v);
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
    /* The links and the code keep up to 33 pages, so one more can always go. The word
     * after the last page is for the processor, which reads ahead of the end of its page. */
    enum { AFTER = 4 };
    if (!g || bytes < sizeof(*g) + (2 * GBA_LINKS + 2) * GBA_PAGE + AFTER)
        return GBA_MEMORY;
    memset(g, 0, sizeof *g);
    if (size < 192 || size > GBA_MAX || !rom)
        return GBA_BAD;
#if GBA_JIT
    bytes = gba_jit_init(g, bytes);
#endif
    g->slots = (bytes - sizeof *g - AFTER) / GBA_PAGE;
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
    g->cpu.zero = 1;
    g->cpu.r[13] = 0x03007f00;
    g->cpu.bank[2][0] = 0x03007fa0;
    g->cpu.bank[3][0] = 0x03007fe0;
    g->latch = 0xe129f000;
    g->loop.left = g->loop.wait = GBA_WAIT;
    gba_unlink(g);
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
