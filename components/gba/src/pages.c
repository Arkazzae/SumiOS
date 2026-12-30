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
enum { WRITABLE = 1, CHANGED = 2, REUSED = 4 };
/* A packed record is a tag and a byte count (16 bits each), then groups
 * of up to eight tokens. A set bit in the group header selects a two-byte
 * match (distance minus one, length minus three). Only our encoder writes
 * this private buffer. Neither the cartridge nor the card supplies tokens.
 * Each packed page keeps its old file slot, if any, in the low bits of
 * back. While PACKED is set, fill is a byte offset instead of a pattern. */
enum { PACKED = 0x4000, MAX_PACK = GBA_PAGE / 2 };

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
void gba_unpack_page(const gba_t *g, unsigned tag, uint8_t *out)
{
    const uint8_t *p = g->pack + g->fill[tag] + 4;
    for (unsigned i = 0; i < GBA_PAGE;) {
        unsigned mask = *p++;
        for (unsigned k = 1; k < 256 && i < GBA_PAGE; k <<= 1) {
            if (mask & k) {
                unsigned d = *p++ + 1, n = *p++ + 3;
                for (unsigned t = 0; t < n; t++, i++)
                    out[i] = out[i - d];
            } else
                out[i++] = *p++;
        }
    }
}
static void forget(gba_t *g, unsigned tag)
{
    if (!(g->back[tag] & PACKED))
        return;
    unsigned at = g->fill[tag];
    unsigned n = rd16(g->pack + at + 2);
    g->pack_end -= n;
    memmove(g->pack + at, g->pack + at + n, g->pack_end - at);
    g->back[tag] &= ~PACKED;
    for (; at < g->pack_end; at += rd16(g->pack + at + 2))
        g->fill[rd16(g->pack + at)] = at;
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
    if (g->pack_end + n > GBA_PACK_BYTES) {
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
            return transfer(g, tag, page, true);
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
                else if (!transfer(g, tag, p, false))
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
            return transfer(g, tag, data, false);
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
