/* High-level BIOS services, following SolOS's ARM7 implementation. */
#include "internal.h"
static int sine(unsigned a)
{
    static const int16_t quarter[] = {
        0,     402,   803,   1205,  1605,  2005,  2404,  2801,  3196,  3589,  3980,  4369,  4756,
        5139,  5519,  5896,  6269,  6639,  7005,  7366,  7723,  8075,  8423,  8765,  9102,  9434,
        9759,  10079, 10393, 10701, 11002, 11297, 11585, 11866, 12139, 12406, 12665, 12916, 13159,
        13395, 13622, 13842, 14053, 14255, 14449, 14634, 14810, 14978, 15136, 15286, 15426, 15557,
        15678, 15790, 15892, 15985, 16069, 16142, 16206, 16260, 16305, 16339, 16364, 16379, 16384};
    unsigned i = a & 63;
    int v = quarter[a & 64 ? 64 - i : i];
    return a & 128 ? -v : v;
}
static int angle(unsigned x)
{
    static const unsigned k[] = {0x390, 0x91c, 0xfb6, 0x16aa, 0x2081, 0x3651, 0xa2f9};
    unsigned a = -((int32_t)(x * x) >> 14), b = 0xa9;
    for (unsigned i = 0; i < 7; i++)
        b = ((int32_t)(a * b) >> 14) + k[i];
    return (int32_t)(x * b) >> 16;
}
static unsigned direction(int x, int y)
{
    if (!y)
        return x < 0 ? 32768 : 0;
    if ((x < 0 ? -x : x) >= (y < 0 ? -y : y))
        return (angle(y * 16384 / x) + (x < 0 ? 32768 : 0)) & 65535;
    return ((y < 0 ? 49152 : 16384) - angle(x * 16384 / y)) & 65535;
}
static void affine(gba_t *g, unsigned src, unsigned dst, unsigned n, unsigned stride, bool bg)
{
    if (n > 4096) {
        gba_fail(g, GBA_UNSUPPORTED);
        return;
    }
    while (n-- && !g->error) {
        unsigned m = src + (bg ? 12 : 0);
        int sx = (int16_t)gba_read(g, m, 2), sy = (int16_t)gba_read(g, m + 2, 2);
        unsigned a = gba_read(g, m + 4, 2) >> 8;
        int s = sine(a), c = sine(a + 64);
        int mat[] = {sx * c >> 14, -(sx * s >> 14), sy * s >> 14, sy * c >> 14};
        for (unsigned i = 0; i < 4; i++) {
            gba_write(g, dst, mat[i], 2);
            dst += bg ? 2 : stride;
        }
        if (bg) {
            int x = (int16_t)gba_read(g, src + 8, 2), y = (int16_t)gba_read(g, src + 10, 2);
            for (unsigned i = 0; i < 2; i++) {
                unsigned r = gba_read(g, src + 4 * i, 4);
                gba_write(g, dst, r - x * mat[i * 2] - y * mat[i * 2 + 1], 4);
                dst += 4;
            }
        }
        src += bg ? 20 : 8;
    }
}
static void bit_unpack(gba_t *g, unsigned src, unsigned dst, unsigned info)
{
    unsigned length = gba_read(g, info, 2), from = gba_read(g, info + 2, 1),
             to = gba_read(g, info + 3, 1);
    unsigned offset = gba_read(g, info + 4, 4);
    if (!from || from > 8 || (from & (from - 1)) || !to || to > 32 || (to & (to - 1)))
        return;
    if (length * to / from > 262144) {
        gba_fail(g, GBA_UNSUPPORTED);
        return;
    }
    unsigned word = 0, bits = 0;
    while (length-- && !g->error) {
        unsigned v = gba_read(g, src++, 1);
        for (unsigned i = 0; i < 8; i += from) {
            unsigned n = (v >> i) & ((1u << from) - 1);
            if (n || (offset & NEG))
                n += offset & ~NEG;
            word |= (n & (~0u >> (32 - to))) << bits;
            bits += to;
            if (bits == 32) {
                gba_write(g, dst, word, 4);
                dst += 4;
                bits = word = 0;
            }
        }
    }
}
static void huffman(gba_t *g, unsigned src, unsigned dst)
{
    unsigned header = gba_read(g, src, 4), width = header & 15, bytes = header >> 8;
    if ((width != 4 && width != 8) || bytes > 262144) {
        gba_fail(g, GBA_UNSUPPORTED);
        return;
    }
    unsigned root = src + 5, end = src + 4 + 2 * (gba_read(g, src + 4, 1) + 1);
    unsigned node = root, in = end, bits = 0, word = 0, out = 0, filled = 0;
    unsigned budget = 1u << 21;
    for (unsigned written = 0; written < bytes && !g->error;) {
        if (!bits) {
            word = gba_read(g, in, 4);
            in += 4;
            bits = 32;
        }
        unsigned right = (word >> --bits) & 1, code = gba_read(g, node, 1);
        node = (node & ~1u) + 2 * ((code & 63) + 1) + right;
        if (node >= end || node < root || !--budget) {
            gba_fail(g, GBA_UNSUPPORTED);
            return;
        }
        if (!(code & (128 >> right)))
            continue;
        out |= (gba_read(g, node, 1) & ((1u << width) - 1)) << filled;
        node = root;
        filled += width;
        if (filled == 32) {
            gba_write(g, dst + written, out, 4);
            written += 4;
            filled = out = 0;
        }
    }
}

/* A byte of a page that is linked, or the general way. */
static inline unsigned byte_at(gba_t *g, uint32_t a)
{
    const gba_link_t *l = &g->link[0][(a >> PAGE_BITS) & (GBA_LINKS - 1)];
    if (l->tag != a >> PAGE_BITS)
        return gba_read(g, a, 1);
    g->penalty += cost(g, a, 1, false);
    return *(const uint8_t *)(l->base + a);
}
static void unpack(gba_t *g, unsigned src, unsigned dst, unsigned fn)
{
    unsigned left = gba_read(g, src, 4) >> 8;
    src += 4;
    if (!(src & 0x0e000000)) /* The BIOS refuses to read itself. */
        return;
    if (left > 262144) {
        gba_fail(g, GBA_UNSUPPORTED);
        return;
    }
    unsigned flags = 0, bits = 0, run = 0, back = 0, value = 0;
    bool repeat = false;
    while (left && !g->error) {
        if (fn < 0x13) {
            if (!run) {
                if (!bits) {
                    flags = byte_at(g, src++);
                    bits = 8;
                }
                if (flags & 128) {
                    unsigned a = byte_at(g, src++);
                    run = (a >> 4) + 3;
                    back = 1 + ((a & 15) << 8) + byte_at(g, src++);
                } else
                    run = 1, back = 0;
                flags <<= 1;
                bits--;
            }
            /* A VRAM match within two pages needs one source lookup.
             * Keep the read link and charge every byte. Forward stores
             * are visible to later bytes of an overlapping match. */
            if (back && !g->error && (dst >> 24) == 6 && ((dst - back) >> 24) == 6 &&
                run <= left && (dst & INSIDE) + run <= GBA_PAGE &&
                ((dst - back) & INSIDE) + run <= GBA_PAGE) {
                unsigned from = dst - back;
                const uint8_t *in = gba_link(g, from, false) + (from & INSIDE);
                uint8_t *out = g->vram + vaddr(dst);
                for (unsigned i = 0; i < run; i++)
                    out[i] = in[i];
                g->penalty += run * cost(g, from, 1, false);
                left -= run;
                dst += run;
                run = 0;
                continue;
            }
            value = byte_at(g, back ? dst - back : src++);
            run--;
        } else if (fn <= 0x15) {
            if (!run) {
                unsigned ctl = gba_read(g, src++, 1);
                repeat = ctl & 128;
                run = (ctl & 127) + (repeat ? 3 : 1);
                if (repeat)
                    value = gba_read(g, src++, 1);
            }
            if (!repeat)
                value = gba_read(g, src++, 1);
            run--;
        } else if (fn == 0x18) {
            if (left < 2)
                break;
            value += gba_read(g, src, 2);
            gba_write(g, dst, value, 2);
            src += 2;
            dst += 2;
            left -= 2;
            continue;
        } else
            value += gba_read(g, src++, 1);
        /* BIOS VRAM routines pack bytes into halfwords. Keep history visible
         * to the next LZ match without triggering VRAM byte duplication. */
        if ((dst >> 24) == 6)
            g->vram[vaddr(dst)] = value;
        else
            gba_write(g, dst, value, 1);
        dst++;
        left--;
    }
}
void gba_swi(gba_t *g, unsigned fn)
{
    if (g->queued)
        gba_flush_rows(g);
    gba_cpu_t *c = &g->cpu;
    uint32_t *r = c->r, a = r[0], b = r[1], cnt = r[2];
    g->penalty += 20;
    g->latch = 0xe3a02004;
    if (fn < 6)
        g->limit = 0; /* These reset or halt the machine. */
    switch (fn) {
    case 0: {
        bool ram = g->iwram[0x7ffa];
        memset(g->iwram + 0x7e00, 0, 512);
        memset(c, 0, sizeof *c);
        c->psr = 31;
        c->zero = 1;
        c->r[13] = 0x03007f00;
        c->bank[2][0] = 0x03007fa0;
        c->bank[3][0] = 0x03007fe0;
        c->pc = ram ? 0x02000000 : 0x08000000;
        break;
    }
    case 1:
        REG(0) = 128;
        if (a & 1)
            gba_fill(g, 0x02000000, 262144, 0);
        if (a & 2)
            memset(g->iwram, 0, 0x7e00);
        if (a & 4)
            memset(g->palette, 0, sizeof g->palette);
        if (a & 8)
            memset(g->vram, 0, sizeof g->vram);
        if (a & 16)
            memset(g->oam, 0, sizeof g->oam);
        if (a & 128) {
            gba_sync(g);
            memset(g->io + 4, 0, 0x58);
            REG(0x20) = REG(0x26) = REG(0x30) = REG(0x36) = 256;
            memset(g->io + 0x58, 0, 0x60);
            g->timers = g->dma_ready = 0;
            REG(0x200) = REG(0x202) = REG(0x208) = 0;
        }
        break;
    case 2:
    case 3:
        c->halted = true;
        break;
    case 4:
    case 5: {
        REG(0x208) = 1;
        unsigned flags = fn == 5 ? 1 : b, marked = rd16(g->iwram + 0x7ff8);
        wr16(g->iwram + 0x7ff8, marked & ~flags);
        if ((c->waiting || (!a && fn == 4)) && (marked & flags)) {
            c->waiting = false;
            break;
        }
        c->waiting = c->halted = true;
        c->pc -= c->psr & THUMB ? 2 : 4;
        break;
    }
    case 6:
    case 7: {
        int x = fn == 6 ? a : b, y = fn == 6 ? b : a;
        if (!y) {
            r[0] = x < 0 ? -1 : 1;
            r[1] = x;
        } else if (y == -1) {
            r[0] = 0u - x;
            r[1] = 0;
        } else {
            r[0] = x / y;
            r[1] = x % y;
        }
        r[3] = r[0] & NEG ? 0u - r[0] : r[0];
        g->penalty += 50;
        break;
    }
    case 8: {
        unsigned root = 0;
        for (unsigned step = 32768; step; step >>= 1)
            if ((root + step) * (root + step) <= a)
                root += step;
        r[0] = root;
        break;
    }
    case 9:
        r[0] = angle(a);
        break;
    case 10:
        r[0] = direction((int16_t)a, (int16_t)b);
        break;
    case 11:
    case 12: {
        unsigned w = fn == 12 || (cnt & (1 << 26)) ? 4 : 2, n = cnt & 0x1fffff;
        if (fn == 12)
            n = (n + 7) & ~7u;
        if (n * w > 524288) {
            gba_fail(g, GBA_UNSUPPORTED);
            break;
        }
        if (cnt & (1 << 24)) {
            unsigned v = gba_read(g, a, w);
            if (w == 4 || (!(b & 3) && !(n & 1)))
                gba_fill(g, b, n * w, w == 4 ? v : v * 65537u);
            else
                while (n-- && !g->error) {
                    gba_write(g, b, v, w);
                    b += w;
                }
        } else
            for (unsigned done; n && !g->error; n -= done) {
                done = gba_copy(g, a, b, n, w);
                if (!done) {
                    gba_write(g, b, gba_read(g, a, w), w);
                    done = 1;
                }
                a += done * w;
                b += done * w;
            }
        break;
    }
    case 13:
        r[0] = 0xbaae187f;
        break;
    case 14:
    case 15:
        affine(g, a, b, cnt, r[3], fn == 14);
        break;
    case 0x11:
    case 0x12:
    case 0x14:
    case 0x15:
    case 0x16:
    case 0x17:
    case 0x18:
        unpack(g, a, b, fn);
        break;
    case 0x10:
        bit_unpack(g, a, b, cnt);
        break;
    case 0x13:
        huffman(g, a, b);
        break;
    case 0x19:
        REG(0x88) = a ? 512 : 0;
        break;
    }
}
