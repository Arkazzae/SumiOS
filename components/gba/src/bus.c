/* Memory accesses used by the interpreter. Page replacement runs in pages.c. */
#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("Os")
#endif
#include "internal.h"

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
