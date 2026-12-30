/* Keep these specialized paths in flash. Only the branch checks need to
 * share internal SRAM with the interpreters and the cartridge cache. */
#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("Os")
#endif
#include "internal.h"
#include "flags.h"

/* A copy must run forward byte by byte, including when a previously
 * written byte is the next source. Stay inside each page.
 * Leave the last iteration, the next loop observation and any instruction
 * crossing the event boundary to the interpreter. IWRAM contains the code,
 * so the EWRAM store cannot affect a pending instruction. */
static unsigned copy_run(gba_t *g, uint32_t from, uint32_t to, unsigned count, int *left,
                         unsigned core, uint32_t *last)
{
    if (to >> 24 != 2 || count < 3 || g->loop.watch || g->loop.left < 3)
        return 0;
    /* The caller counts fetches, refills and interlocks. Add both data waits. */
    unsigned clocks = core + cost(g, from, 1, false) + 3;
    unsigned n = (*left - 1) / clocks;
    if (n >= count)
        n = count - 1;
    if (n >= g->loop.left)
        n = g->loop.left - 1;
    if (n > GBA_PAGE - (from & INSIDE))
        n = GBA_PAGE - (from & INSIDE);
    if (n > GBA_PAGE - (to & INSIDE))
        n = GBA_PAGE - (to & INSIDE);
    if (n < 2)
        return 0;
    const gba_link_t *out = &g->link[1][(to >> PAGE_BITS) & (GBA_LINKS - 1)];
    if (out->tag != to >> PAGE_BITS) {
        /* A back reference within a uniform page often copies zeroes
         * into zeroes. If the distance preserves its repeating word,
         * no load or store would allocate a slot or change the page. */
        unsigned tag = (to >> PAGE_BITS) & (WORK_PAGES - 1);
        uint32_t v = g->fill[tag];
        if (((from ^ to) >> PAGE_BITS) || g->resident[tag] ||
            (g->back[tag] && !(g->back[tag] & 0x8000)) || rotate(v, (to - from) * 8) != v)
            return 0;
        *last = (v >> (((from + n - 1) & 3) * 8)) & 255;
        g->loop.left -= n;
        *left -= n * clocks;
        return n;
    }
    const uint8_t *read;
    uint32_t pattern = ~0u;
    unsigned src = from >> 24;
    if (src == 14 || src == 15) {
        if (g->identify || g->chip == GBA_EEPROM)
            return 0;
        unsigned offset = g->chip == GBA_SRAM ? from & 32767 : (from & 65535) + 65536 * g->bank;
        unsigned tag = SAVE_BASE + (offset >> PAGE_BITS);
        unsigned slot = g->resident[tag];
        if (slot) {
            read = g->pool + (slot - 1) * GBA_PAGE + (offset & INSIDE);
            g->stamp[slot - 1] = g->clock;
        } else {
            if (g->back[tag] && !(g->back[tag] & 0x8000))
                return 0;
            pattern = g->fill[tag];
            read = NULL;
        }
    } else {
        const gba_link_t *in = &g->link[0][(from >> PAGE_BITS) & (GBA_LINKS - 1)];
        if (src != 2 || in->tag != from >> PAGE_BITS)
            return 0;
        read = (const uint8_t *)(in->base + from);
    }
    uint8_t *write = (uint8_t *)(out->base + to);
    if (read)
        for (unsigned i = 0; i < n; i++)
            write[i] = read[i];
    else
        for (unsigned i = 0; i < n; i++)
            write[i] = pattern >> (((from + i) & 3) * 8);
    *last = write[n - 1];
    g->loop.left -= n;
    *left -= n * clocks;
    return n;
}

/* LDRB [address, -distance], STRB [address], #1, SUBS #1, BNE */
int gba_arm_copy(gba_t *g, const uint8_t *ip, int left)
{
    const word_t *p = (const word_t *)ip;
    unsigned src = p[0], sub = p[2];
    unsigned a = src >> 16 & 15, t = src >> 12 & 15, d = src & 15, n = sub >> 12 & 15;
    if ((src & 0xfff00ff0) != 0xe7500000 || p[1] != (0xe4c00001 | (src & 0xff000)) ||
        sub != (0xe2500001 | n << 16 | n << 12) || a == 15 || t == 15 || d == 15 || n == 15 ||
        a == t || a == d || a == n || t == d || t == n || d == n)
        return left;
    uint32_t *r = g->cpu.r;
    unsigned k = copy_run(g, r[a] - r[d], r[a], r[n], &left, 7, &r[t]);
    if (k) {
        r[a] += k;
        r[n] = minus(&g->cpu, r[n] - k + 1, 1);
    }
    return left;
}

/* Two back-reference bytes per branch, with a pre-incrementing STRB.
 * The countdown is per pair or per byte. In the latter form a BEQ after
 * the first byte can exit the loop. Leave that exit to the interpreter. */
int gba_arm_pairs(gba_t *g, const uint8_t *ip, int left, bool each)
{
    const word_t *p = (const word_t *)ip;
    unsigned src = p[0], sub = p[each ? 6 : 4], pair = each ? 4 : 2;
    unsigned a = src >> 16 & 15, t = src >> 12 & 15, d = src & 15, n = sub >> 12 & 15;
    if ((src & 0xfff00ff0) != 0xe7500000 || p[1] != (0xe5e00001 | (src & 0xff000)) ||
        p[pair] != src || p[pair + 1] != p[1] || sub != (0xe2500001 | n << 16 | n << 12) ||
        (each && (p[2] != sub || p[3] >> 24 != 0x0a)) ||
        a == 15 || t == 15 || d == 15 || n == 15 || a == t || a == d || a == n || t == d ||
        t == n || d == n || g->loop.watch)
        return left;
    uint32_t *r = g->cpu.r;
    unsigned from = r[a] - r[d], to = r[a] + 1;
    unsigned region = to >> 24;
    if ((region != 2 && region != 3) || from >> 24 != region || r[n] < 3)
        return left;
    /* Six or eight fetches, one refill, two load interlocks, four data accesses. */
    unsigned clocks = 10 + 2 * each + (region == 2 ? 12 : 4);
    unsigned k = (left - 1) / clocks;
    if (k >= g->loop.left)
        k = g->loop.left - 1;
    if (k > ((r[n] - 1) >> each))
        k = (r[n] - 1) >> each;
    const uint8_t *read;
    uint8_t *write;
    if (region == 3) {
        unsigned src_at = from & 32767, at = to & 32767;
        if (at + 2 * k > 32768 || src_at + 2 * k > 32768)
            return left;
        write = g->iwram + at;
        read = g->iwram + src_at;
        if (write < ip + (each ? 32 : 24) && write + 2 * k > ip)
            return left;
    } else {
        const gba_link_t *in = &g->link[0][(from >> PAGE_BITS) & (GBA_LINKS - 1)];
        const gba_link_t *out = &g->link[1][(to >> PAGE_BITS) & (GBA_LINKS - 1)];
        if (in->tag != from >> PAGE_BITS || out->tag != to >> PAGE_BITS ||
            (from & INSIDE) + 2 * k > GBA_PAGE || (to & INSIDE) + 2 * k > GBA_PAGE)
            return left;
        read = (const uint8_t *)(in->base + from);
        write = (uint8_t *)(out->base + to);
    }
    if (k < 2)
        return left;
    for (unsigned i = 0; i < 2 * k; i++)
        write[i] = read[i];
    r[a] += 2 * k;
    r[t] = write[2 * k - 1];
    r[n] = minus(&g->cpu, r[n] - (k << each) + 1, 1);
    g->loop.left -= k;
    return left - k * clocks;
}

/* LDRB, STRB, ADDS #1 to both pointers, SUBS #1, CMP, BNE */
int gba_thumb_copy(gba_t *g, const uint8_t *ip, int left)
{
    const half_t *p = (const half_t *)ip;
    unsigned t = p[0] & 7, a = p[0] >> 3 & 7, b = p[1] >> 3 & 7;
    unsigned n = p[4] >> 8 & 7, end = p[5] >> 3 & 7;
    if ((p[0] & 0xffc0) != 0x7800 || (p[1] & 0xffc7) != (0x7000 | t) ||
        p[2] != (0x3001 | a << 8) || p[3] != (0x3001 | b << 8) ||
        p[4] != (0x3801 | n << 8) || (p[5] & 0xffc7) != (0x4280 | n) ||
        a == b || a == t || a == n || a == end || b == t || b == n || b == end ||
        t == n || t == end || n == end)
        return left;
    uint32_t *r = g->cpu.r;
    unsigned k = copy_run(g, r[a], r[b], r[n] - r[end], &left, 10, &r[t]);
    if (k) {
        r[a] += k;
        r[b] += k;
        r[n] -= k;
        minus(&g->cpu, r[n], r[end]);
    }
    return left;
}

/* A Thumb byte copy with the source, destination and countdown spilled
 * to three consecutive words on the stack. The internal BNE passes the
 * exit while the old count is nonzero. Neither stack nor destination may
 * change the instruction stream. Recheck all executed halfwords at entry. */
int gba_stack_copy(gba_t *g, const uint8_t *ip, int left)
{
    const half_t *p = (const half_t *)ip;
    unsigned base = p[0] >> 3 & 7;
    if (base < 4 || p[0] != (0x6880 | base << 3) || p[1] != 0x1e41 || p[2] != 0x1c08 ||
        p[3] != (0x6080 | base << 3) || p[4] != 0x2101 || p[5] != 0x42c8 || p[6] != 0xd100 ||
        p[8] != (0x1d00 | base << 3) || p[9] != 0x6801 || p[10] != (0x6802 | base << 3) ||
        p[11] != 0x7813 || p[12] != 0x700b || p[13] != 0x3201 || p[14] != (0x6002 | base << 3) ||
        p[15] != 0x3101 || p[16] != 0x6001)
        return left;
    uint32_t *r = g->cpu.r;
    unsigned frame = r[base], at = frame & 32767;
    if (frame >> 24 != 3 || (at & 3) || at > 32768 - 12)
        return left;
    word_t *args = (word_t *)(g->iwram + at);
    if ((uintptr_t)args + 12 > (uintptr_t)ip && (uintptr_t)args < (uintptr_t)ip + 36)
        return left;
    unsigned from = args[0], to = args[1];
    /* 17 fetches, two refills, four interlocks and six IWRAM accesses. */
    unsigned k = copy_run(g, from, to, args[2], &left, 31, &r[3]);
    if (k) {
        args[0] = r[2] = from + k;
        args[1] = r[1] = plus_small(&g->cpu, to + k - 1, 1);
        args[2] -= k;
        r[0] = frame + 4;
    }
    return left;
}

/* LDRH post #2, CMP against a shifted field, BNE to STRH, conditional
 * adjustment of the index and its bias, STRH post #4, SUBS, BNE.
 * Both the halfword and the word stride can overlap earlier writes. */
int gba_arm_weave(gba_t *g, const uint8_t *ip, int left)
{
    const word_t *p = (const word_t *)ip;
    unsigned a = p[0] >> 16 & 15, t = p[0] >> 12 & 15;
    unsigned b = p[6] >> 16 & 15, n = p[7] >> 12 & 15;
    unsigned key = p[1] >> 16 & 15, shift = p[1] >> 7 & 31, bias = p[3] & 15;
    if (p[0] != (0xe0d000b2 | a << 16 | t << 12) ||
        p[1] != (0xe1500000 | key << 16 | shift << 7 | t) || p[2] != 0x1a000002 ||
        p[3] != (0xe0800000 | t << 16 | t << 12 | bias) ||
        p[4] != (0xe3500000 | bias << 16) ||
        p[5] != (0x12800001 | bias << 16 | bias << 12) ||
        p[6] != (0xe0c000b4 | b << 16 | t << 12) ||
        p[7] != (0xe2500001 | n << 16 | n << 12) || g->loop.watch)
        return left;
    unsigned regs = (1u << a) | (1u << b) | (1u << t) | (1u << n) | (1u << key) | (1u << bias);
    unsigned bits = regs;
    for (unsigned j = 0; j < 5; j++)
        bits &= bits - 1;
    if ((regs & 0x8000) || !bits)
        return left;
    uint32_t *r = g->cpu.r;
    unsigned from = r[a], to = r[b];
    if (((from | to) & 1) || from >> 24 != 2 || to >> 24 != 2 || r[n] < 3)
        return left;
    const gba_link_t *in = &g->link[0][(from >> PAGE_BITS) & (GBA_LINKS - 1)];
    const gba_link_t *out = &g->link[1][(to >> PAGE_BITS) & (GBA_LINKS - 1)];
    if (in->tag != from >> PAGE_BITS || out->tag != to >> PAGE_BITS)
        return left;
    const half_t *read = (const half_t *)(in->base + from);
    half_t *write = (half_t *)(out->base + to);
    unsigned k = (GBA_PAGE - (from & INSIDE)) / 2;
    unsigned space = (GBA_PAGE + 2 - (to & INSIDE)) / 4;
    if (k > space)
        k = space;
    if (k >= g->loop.left)
        k = g->loop.left - 1;
    if (k >= r[n])
        k = r[n] - 1;
    uint32_t adjust = r[bias], field = r[key], v = 0;
    unsigned i = 0;
    /* Six fetches, two refills, an interlock and two data waits.
     * A match trades the first refill for three instructions. */
    while (i < k && left > 18) {
        v = read[i];
        if ((v << shift) == field) {
            v += adjust;
            adjust += adjust != 0;
            left--;
        }
        write[2 * i++] = v;
        left -= 17;
    }
    if (i) {
        r[a] += i * 2;
        r[b] += i * 4;
        r[t] = v;
        r[bias] = adjust;
        r[n] = minus(&g->cpu, r[n] - i + 1, 1);
        g->loop.left -= i;
    }
    return left;
}
