/* Pages of 512 bytes. Uniform work RAM (including the BIOS clear) needs only
 * a 32-bit pattern. The ROM and work RAM share every other free byte. */
#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("Os")
#endif
#include "internal.h"

/* The low bits of back are a one-based sector number. A temporary
 * sector may hold two compressed pages. For such pages fill holds
 * the other tag and a checksum of this half, never a pointer. */
enum { SLOT = 0xfff, BOTH = 0x2000, SECOND = 0x1000 };
_Static_assert(GBA_WRITABLE <= (int)SLOT, "one sector per writable page fits");
static bool io_page(gba_t *g, unsigned slot, uint8_t *page, bool write)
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
    if (g->swap(g->user, (slot - 1) * GBA_PAGE, page, write))
        return true;
    gba_fail(g, GBA_IO);
    return false;
}
static bool transfer(gba_t *g, unsigned tag, uint8_t *page, bool write)
{
    unsigned slot = g->back[tag];
    if (!io_page(g, slot ? slot : g->swapped + 1, page, write))
        return false;
    if (!slot)
        g->back[tag] = ++g->swapped;
    return true;
}
/* What a slot holds. */
enum { WRITABLE = 1, CHANGED = 2, REUSED = 4 };
/* A packed record is a tag and a byte count (16 bits each), then groups
 * of up to eight tokens. A set bit in the group header selects a two-byte
 * match (distance minus one, length minus three). The last record has a fixed
 * address. It holds a page waiting for a second half of a sector.
 * Each packed page keeps its old file slot, if any, in the low bits of
 * back. While PACKED is set, fill is a byte offset instead of a pattern. */
enum { PACKED = 0x4000, MAX_PACK = GBA_PAGE / 2,
       PENDING = GBA_PACK_PENDING };

static unsigned encode(const uint8_t *in, uint8_t *dst)
{
    uint16_t last[128];
    memset(last, 255, sizeof last);
    unsigned at = 0;
    for (unsigned i = 0; i < GBA_PAGE;) {
        if (at >= MAX_PACK)
            return 0;
        unsigned ctrl = at++;
        dst[ctrl] = 0;
        for (unsigned k = 1; k < 256 && i < GBA_PAGE; k <<= 1) {
            unsigned n = 0, distance = 0;
            if (i <= GBA_PAGE - 3) {
                unsigned h = (in[i] * 53 + in[i + 1] * 19 + in[i + 2]) & 127;
                unsigned p = last[h];
                last[h] = i;
                distance = i - p;
                if (distance <= 256) {
                    unsigned end = GBA_PAGE - i;
                    if (end > 258)
                        end = 258;
                    while (n < end && in[i + n] == in[p + n])
                        n++;
                }
            }
            if (n >= 3) {
                dst[ctrl] |= k;
                dst[at++] = distance - 1;
                dst[at++] = n - 3;
                i += n;
            } else
                dst[at++] = in[i++];
        }
    }
    while (at & 3)
        dst[at++] = 0;
    return at <= MAX_PACK ? at : 0;
}
/* Data from the scratch file has to stay inside its half even if
 * the medium fails. Check match distance and length before copying. */
static bool decode(const uint8_t *p, const uint8_t *end, uint8_t *out)
{
    for (unsigned i = 0; i < GBA_PAGE;) {
        if (p == end)
            return false;
        unsigned mask = *p++;
        for (unsigned k = 1; k < 256 && i < GBA_PAGE; k <<= 1) {
            if (mask & k) {
                if (end - p < 2)
                    return false;
                unsigned d = *p++ + 1, n = *p++ + 3;
                if (d > i || n > GBA_PAGE - i)
                    return false;
                for (unsigned t = 0; t < n; t++, i++)
                    out[i] = out[i - d];
            } else {
                if (p == end)
                    return false;
                out[i++] = *p++;
            }
        }
    }
    return true;
}
void gba_unpack_page(const gba_t *g, unsigned tag, uint8_t *out)
{
    const uint8_t *p = g->pack + g->fill[tag];
    decode(p + 4, p + rd16(p + 2), out);
}
static uint16_t page_check(const uint8_t *p)
{
    unsigned v = 1;
    for (unsigned i = 0; i < MAX_PACK; ++i)
        v = (v * 31 + p[i]) & 65535;
    return v;
}
bool gba_unpack_half(const gba_t *g, unsigned tag, const uint8_t *block, uint8_t *out)
{
    const uint8_t *p = block + ((g->back[tag] & SECOND) ? MAX_PACK : 0);
    return page_check(p) == (g->fill[tag] >> 16) && decode(p, p + MAX_PACK, out);
}
static bool reload(gba_t *g, unsigned tag, uint8_t *page)
{
    unsigned back = g->back[tag];
    if (!(back & BOTH))
        return transfer(g, tag, page, false);
    uint8_t data[GBA_PAGE];
    if (!io_page(g, back & SLOT, data, false))
        return false;
    if (gba_unpack_half(g, tag, data, page))
        return true;
    gba_fail(g, GBA_IO);
    return false;
}
static void forget(gba_t *g, unsigned tag)
{
    if (g->back[tag] & BOTH) {
        /* Leave a shared sector to its other owner. The last to
         * detach can reuse the sector for a later write. */
        unsigned buddy = g->fill[tag] & 65535;
        unsigned slot = g->back[tag] & SLOT;
        g->back[tag] = (g->back[buddy] & (BOTH | SLOT)) == (BOTH | slot) ? 0 : slot;
    }
    if (!(g->back[tag] & PACKED))
        return;
    unsigned at = g->fill[tag];
    unsigned n = rd16(g->pack + at + 2);
    if (at == PENDING) {
        wr16(g->pack + at + 2, 0);
        g->back[tag] &= ~PACKED;
        return;
    }
    g->pack_end -= n;
    memmove(g->pack + at, g->pack + at + n, g->pack_end - at);
    g->back[tag] &= ~PACKED;
    for (; at < g->pack_end; at += rd16(g->pack + at + 2))
        g->fill[rd16(g->pack + at)] = at;
}
/* Only a page with no reserved sector can wait here. Its partner
 * may have one already. Publish both halves only after a successful
 * write so the pending copy survives an error. */
static bool spill_pair(gba_t *g, unsigned tag, uint8_t *page, const uint8_t *bytes, unsigned n)
{
    uint8_t *pending = g->pack + PENDING;
    unsigned old = rd16(pending + 2);
    if (!old) {
        if (g->back[tag])
            return transfer(g, tag, page, true);
        wr16(pending, tag);
        wr16(pending + 2, n);
        memcpy(pending + 4, bytes, n - 4);
        g->back[tag] = PACKED;
        g->fill[tag] = PENDING;
        return true;
    }
    unsigned mate = rd16(pending);
    uint8_t block[GBA_PAGE] = {0};
    memcpy(block, bytes, n - 4);
    memcpy(block + MAX_PACK, pending + 4, old - 4);
    unsigned number = g->back[tag];
    if (!io_page(g, number ? number : g->swapped + 1, block, true))
        return false;
    if (!number)
        number = ++g->swapped;
    forget(g, mate);
    g->back[tag] = BOTH | number;
    g->back[mate] = BOTH | SECOND | number;
    g->fill[tag] = (unsigned)page_check(block) << 16 | mate;
    g->fill[mate] = (unsigned)page_check(block + MAX_PACK) << 16 | tag;
    return true;
}

/* Make room with at most one write. Keep the smaller pages. */
static bool packed_write(gba_t *g, unsigned tag, uint8_t *page)
{
    /* Finish the current group even if it crosses the compression limit. */
    uint8_t bytes[MAX_PACK + 20];
    unsigned n = encode(page, bytes);
    if (!n)
        return transfer(g, tag, page, true);
    n += 4;
    if (g->pack_end + n > PENDING) {
        unsigned biggest = n, victim = ~0u;
        for (unsigned at = 0; at < g->pack_end;) {
            unsigned len = rd16(g->pack + at + 2);
            if (len > biggest) {
                biggest = len;
                victim = rd16(g->pack + at);
            }
            at += len;
        }
        if (victim == ~0u)
            return spill_pair(g, tag, page, bytes, n);
        /* A resident copy already has the latest bytes. Mark it dirty
         * because its packed backing is about to disappear. */
        if (g->resident[victim])
            g->kind[g->resident[victim] - 1] |= CHANGED;
        else {
            uint8_t data[GBA_PAGE];
            gba_unpack_page(g, victim, data);
            g->back[victim] &= ~PACKED;
            bool ok = transfer(g, victim, data, true);
            g->back[victim] |= PACKED;
            if (!ok)
                return false;
        }
        forget(g, victim);
    }
    uint8_t *p = g->pack + g->pack_end;
    wr16(p, tag);
    wr16(p + 2, n);
    memcpy(p + 4, bytes, n - 4);
    g->back[tag] |= PACKED;
    g->fill[tag] = g->pack_end;
    g->pack_end += n;
    return true;
}
static bool evict(gba_t *g, unsigned i)
{
    unsigned tag = g->tag[i];
    if (g->kind[i] & CHANGED) {
        uint8_t *p = g->pool + i * GBA_PAGE;
        uint32_t first = rd32(p);
        unsigned n = 4;
        while (n < GBA_PAGE && rd32(p + n) == first)
            n += 4;
        forget(g, tag);
        if (n == GBA_PAGE) {
            g->fill[tag] = first;
            /* Keep its disk slot reserved, but mark it stale. */
            g->back[tag] |= 0x8000;
        } else {
            g->back[tag] &= 0x7fff;
            if (!(g->pack ? packed_write(g, tag, p) : transfer(g, tag, p, true)))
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
/* Let a stream pass through a small part of the cache. After 28 misses
 * prefer to recycle a page seen only once. A repeated hit buys 128 misses
 * of protection, so even a formerly busy page eventually gives way.
 * In a frame that has already read heavily, break up cyclic evictions
 * with a clean page that is neither linked nor executing. */
static unsigned victim(gba_t *g)
{
    unsigned most = 0, slot = 0;
    refresh(g);
    unsigned any = g->clock * 0x9e3779b1u >> 8;
    unsigned threshold = g->read_burst ? 2 : 48;
    if (g->reads > 64 || (g->reads > threshold && !g->writes)) {
        /* Repeated ROM walks may touch more pages than the pool holds.
         * On read-only bursts look a little farther for a clean page
         * seen just once. Keep the first clean choice as a fallback. */
        unsigned first = ~0u;
        for (unsigned i = 0, at = any % g->used; i < g->used; i++, at++) {
            if (at == g->used)
                at = 0;
            if (g->stamp[at] == g->clock || (g->kind[at] & CHANGED))
                continue;
            if (first == ~0u)
                first = at;
            if (!(g->kind[at] & REUSED))
                return at;
            if (g->writes || i >= 48)
                return first;
        }
        if (first != ~0u)
            return first;
    }
    for (unsigned i = 0; i < g->used; i++) {
        unsigned age = (uint16_t)(g->clock - g->stamp[i]);
        if (age >= 28 && !(g->kind[i] & REUSED))
            age += 128;
        age = age * 2 + !(g->kind[i] & CHANGED) + 1;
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
                if (g->back[tag] & PACKED)
                    gba_unpack_page(g, tag, p);
                else if (!reload(g, tag, p))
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
    } else if (g->stamp[slot] != g->clock)
        g->kind[slot] |= REUSED;
    g->stamp[slot] = g->clock;
    if (write)
        g->kind[slot] |= WRITABLE | CHANGED;
    return g->pool + slot * GBA_PAGE;
}
/* Make a page of one repeated word. It needs no slot unless it has one already. */
void gba_uniform(gba_t *g, unsigned tag, uint32_t v)
{
    forget(g, tag);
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
    } else if (!g->resident[tag] && g->back[tag] && !(g->back[tag] & 0x8000)) {
        /* A save reads the backing directly and leaves the pool alone. */
        if (!(g->back[tag] & PACKED))
            return reload(g, tag, data);
        gba_unpack_page(g, tag, data);
    } else {
        const uint8_t *p = gba_page(g, tag, false);
        if (p)
            memcpy(data, p, GBA_PAGE);
        else
            for (n = 0; n < GBA_PAGE; n += 4)
                wr32((uint8_t *)data + n, g->fill[tag]);
    }
    return !g->error;
}
