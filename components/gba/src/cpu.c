/* ARM7TDMI interpreter, based on the SolOS ARM and Thumb decoders.
 * pc is the next fetch, r15 the pipelined PC seen by the instruction. */
#include "internal.h"
static unsigned bank(unsigned psr)
{
    switch (psr & 31) {
    case 17:
        return 1;
    case 18:
        return 2;
    case 19:
        return 3;
    case 23:
        return 4;
    case 27:
        return 5;
    default:
        return 0;
    }
}
static void status(gba_cpu_t *c, uint32_t psr)
{
    unsigned a = bank(c->psr), b = bank(psr);
    if (a != b) {
        if (a == 1 || b == 1)
            for (unsigned j = 0; j < 5; j++) {
                uint32_t v = c->r[8 + j];
                c->r[8 + j] = c->fiq[j];
                c->fiq[j] = v;
            }
        for (unsigned i = 0; i < 2; i++) {
            c->bank[a][i] = c->r[13 + i];
            c->r[13 + i] = c->bank[b][i];
        }
    }
    c->psr = psr;
}
static void restore(gba_cpu_t *c)
{
    unsigned b = bank(c->psr);
    if (b)
        status(c, c->spsr[b]);
}
static inline bool cond(unsigned p, unsigned n)
{
    bool z = p & ZERO, carry = p & CARRY, neg = p & NEG, over = p & OVER, pass;
    switch (n >> 1) {
    case 0:
        pass = z;
        break;
    case 1:
        pass = carry;
        break;
    case 2:
        pass = neg;
        break;
    case 3:
        pass = over;
        break;
    case 4:
        pass = carry && !z;
        break;
    case 5:
        pass = neg == over;
        break;
    case 6:
        pass = !z && neg == over;
        break;
    default:
        pass = true;
        break;
    }
    return pass ^ (n & 1);
}
static inline void nz(gba_cpu_t *c, uint32_t v)
{
    c->psr = (c->psr & ~(NEG | ZERO)) | (v & NEG) | (v ? 0 : ZERO);
}
static uint32_t sum(gba_cpu_t *c, uint32_t a, uint32_t b, unsigned carry, bool set)
{
    uint32_t v = a + b + carry;
    if (set) {
        c->psr = (c->psr & 0x0fffffff) | (v & NEG) | (v ? 0 : ZERO) |
                 ((v < a || (carry && v == a)) ? CARRY : 0) | ((~(a ^ b) & (a ^ v) & NEG) >> 3);
    }
    return v;
}
static uint32_t shift(gba_cpu_t *c, uint32_t v, unsigned kind, unsigned n, bool immediate, bool set)
{
    unsigned carry = !!(c->psr & CARRY), out = carry;
    if (!n && (!immediate || !kind))
        return v;
    switch (kind) {
    case 0:
        out = n > 32 ? 0 : (v >> (32 - n)) & 1;
        v = n >= 32 ? 0 : v << n;
        break;
    case 1:
        if (!n)
            n = 32;
        out = n > 32 ? 0 : (v >> (n - 1)) & 1;
        v = n >= 32 ? 0 : v >> n;
        break;
    case 2:
        if (!n || n > 32)
            n = 32;
        out = (v >> (n - 1)) & 1;
        v = (int32_t)v >> (n == 32 ? 31 : n);
        break;
    default:
        if (!n) {
            out = v & 1;
            v = (v >> 1) | (carry << 31);
        } else {
            v = rotate(v, n);
            out = v >> 31;
        }
        break;
    }
    if (set)
        c->psr = (c->psr & ~CARRY) | (out << 29);
    return v;
}
static void multiple(gba_t *g, uint32_t base, unsigned rn, unsigned list, bool load, bool up,
                     bool pre, bool write, bool user)
{
    gba_cpu_t *c = &g->cpu;
    unsigned count = 0;
    for (unsigned bits = list; bits; bits &= bits - 1)
        count += 4;
    if (!list) {
        list = 1 << 15;
        count = 64;
    }
    uint32_t end = up ? base + count : base - count;
    uint32_t a = (up ? base : end) + (pre == up ? 4 : 0);
    unsigned before = c->psr;
    bool exception = load && (list & 0x8000);
    if (load)
        g->penalty++;
    if (user && !exception)
        status(c, (before & ~31u) | 31);
    bool first = true;
    for (unsigned i = 0; list; i++, list >>= 1) {
        if (!(list & 1))
            continue;
        if (load) {
            uint32_t v = gba_read(g, a, 4);
            if (!first)
                g->penalty += cost(g, a, 4, true) - cost(g, a, 4, false);
            if (i == 15) {
                if (user)
                    restore(c);
                jump(c, v);
            } else
                c->r[i] = v;
        } else {
            uint32_t v = write && i == rn && !first ? end : c->r[i];
            if (i == 15)
                v += (c->psr & THUMB) ? 2 : 4;
            gba_write(g, a, v, 4);
        }
        first = false;
        a += 4;
    }
    if (user && !exception)
        status(c, before);
    if (write)
        c->r[rn] = end;
}
static void thumb(gba_t *g, unsigned op)
{
    gba_cpu_t *c = &g->cpu;
    uint32_t *r = c->r;
    unsigned d = op & 7, s = (op >> 3) & 7, i = (op >> 6) & 7, rd = (op >> 8) & 7, n = op & 255;
    uint32_t a = r[d], b = r[s], v = 0;
    bool load = op & 2048;
    if (op < 0x1800) {
        r[d] = shift(c, b, op >> 11, (op >> 6) & 31, true, true);
        nz(c, r[d]);
    } else if (op < 0x2000) {
        a = op & 1024 ? i : r[i];
        r[d] = sum(c, b, op & 512 ? ~a : a, !!(op & 512), true);
    } else if (op < 0x4000) {
        switch ((op >> 11) & 3) {
        case 0:
            r[rd] = n;
            nz(c, n);
            break;
        case 1:
            sum(c, r[rd], ~n, 1, true);
            break;
        case 2:
            r[rd] = sum(c, r[rd], n, 0, true);
            break;
        default:
            r[rd] = sum(c, r[rd], ~n, 1, true);
            break;
        }
    } else if (op < 0x4400) {
        unsigned k = (op >> 6) & 15;
        switch (k) {
        case 0:
            v = a & b;
            break;
        case 1:
            v = a ^ b;
            break;
        case 2:
        case 3:
        case 4:
        case 7:
            v = shift(c, a, k == 7 ? 3 : k - 2, b & 255, false, true);
            break;
        case 5:
            v = sum(c, a, b, !!(c->psr & CARRY), true);
            break;
        case 6:
            v = sum(c, a, ~b, !!(c->psr & CARRY), true);
            break;
        case 8:
            nz(c, a & b);
            return;
        case 9:
            v = sum(c, 0, ~b, 1, true);
            break;
        case 10:
            sum(c, a, ~b, 1, true);
            return;
        case 11:
            sum(c, a, b, 0, true);
            return;
        case 12:
            v = a | b;
            break;
        case 13:
            v = a * b;
            g->penalty++;
            break;
        case 14:
            v = a & ~b;
            break;
        default:
            v = ~b;
            break;
        }
        r[d] = v;
        nz(c, v);
    } else if (op < 0x4800) {
        d |= (op >> 4) & 8;
        b = r[(op >> 3) & 15];
        switch (rd & 3) {
        case 0:
            b += r[d];
            break;
        case 1:
            sum(c, r[d], ~b, 1, true);
            return;
        case 3:
            exchange(c, b);
            return;
        }
        if (d == 15)
            jump(c, b);
        else
            r[d] = b;
    } else if (op < 0x5000) {
        g->penalty++;
        r[rd] = gba_read(g, aligned(r[15]) + n * 4, 4);
    } else if (op < 0x6000) {
        unsigned k = (op >> 9) & 7;
        if (k >= 3)
            g->penalty++;
        a = b + r[i];
        switch (k) {
        case 0:
        case 1:
        case 2:
            gba_write(g, a, r[d], 4 >> k);
            break;
        case 3:
            r[d] = sign_ext(gba_read(g, a, 1), 8);
            break;
        case 4:
            r[d] = read_word(g, a);
            break;
        case 5:
        case 7:
            r[d] = read_half(g, a, k == 7);
            break;
        default:
            r[d] = gba_read(g, a, 1);
            break;
        }
    } else if (op < 0xa000) {
        unsigned width = op >= 0x9000 ? 4 : op >= 0x8000 ? 2 : op & 4096 ? 1 : 4;
        if (op >= 0x9000) {
            a = r[13] + n * 4;
            d = rd;
        } else
            a = b + ((op >> 6) & 31) * width;
        if (load) {
            g->penalty++;
            r[d] = width == 4   ? read_word(g, a)
                   : width == 2 ? read_half(g, a, false)
                                : gba_read(g, a, 1);
        } else
            gba_write(g, a, r[d], width);
    } else if (op < 0xb000)
        r[rd] = (load ? r[13] : aligned(r[15])) + n * 4;
    else if ((op >> 8) == 0xb0)
        r[13] += n & 128 ? 0u - (n & 127) * 4 : n * 4;
    else if ((op & 0xf600) == 0xb400) {
        if (op & 256)
            n |= 1 << (load ? 15 : 14);
        multiple(g, r[13], 13, n, load, load, !load, true, false);
    } else if ((op >> 12) == 12) {
        multiple(g, r[rd], rd, n, load, true, false, !load || !(n & (1 << rd)), false);
    } else if ((op >> 8) == 0xdf)
        gba_swi(g, n);
    else if ((op >> 12) == 13) {
        if (cond(c->psr, (op >> 8) & 15))
            jump(c, r[15] + sign_ext(n, 8) * 2);
    } else if (op < 0xe800 && op >= 0xe000)
        jump(c, r[15] + sign_ext(op & 2047, 11) * 2);
    else if (op >= 0xf800) {
        a = r[14] + (op & 2047) * 2;
        r[14] = c->pc | 1;
        jump(c, a);
    } else if (op >= 0xf000)
        r[14] = r[15] + (sign_ext(op & 2047, 11) << 12);
    else
        g->error = GBA_UNSUPPORTED;
}
static uint32_t operand(gba_cpu_t *c, uint32_t op, bool flags)
{
    if (op & (1 << 25)) {
        unsigned n = (op >> 7) & 30;
        uint32_t v = rotate(op & 255, n);
        if (n && flags)
            c->psr = (c->psr & ~CARRY) | ((v & NEG) >> 2);
        return v;
    }
    unsigned m = op & 15;
    bool reg = op & 16;
    uint32_t v = c->r[m] + (reg && m == 15 ? 4 : 0);
    return shift(c, v, (op >> 5) & 3, reg ? c->r[(op >> 8) & 15] & 255 : (op >> 7) & 31, !reg,
                 flags);
}
static void data(gba_cpu_t *c, uint32_t op)
{
    unsigned k = (op >> 21) & 15, d = (op >> 12) & 15, n = (op >> 16) & 15;
    bool flags = op & (1 << 20);
    unsigned carry = !!(c->psr & CARRY);
    uint32_t a = c->r[n] + (n == 15 && (op & 0x2000010) == 16 ? 4 : 0), b = operand(c, op, flags),
             v;
    switch (k) {
    case 0:
    case 8:
        v = a & b;
        break;
    case 1:
    case 9:
        v = a ^ b;
        break;
    case 2:
    case 10:
        v = sum(c, a, ~b, 1, flags);
        break;
    case 3:
        v = sum(c, b, ~a, 1, flags);
        break;
    case 4:
    case 11:
        v = sum(c, a, b, 0, flags);
        break;
    case 5:
        v = sum(c, a, b, carry, flags);
        break;
    case 6:
        v = sum(c, a, ~b, carry, flags);
        break;
    case 7:
        v = sum(c, b, ~a, carry, flags);
        break;
    case 12:
        v = a | b;
        break;
    case 13:
        v = b;
        break;
    case 14:
        v = a & ~b;
        break;
    default:
        v = ~b;
        break;
    }
    if (flags)
        nz(c, v);
    if (k >= 8 && k <= 11) {
        if (d == 15 && flags)
            restore(c);
        return;
    }
    if (d == 15) {
        if (flags)
            restore(c);
        jump(c, v);
    } else
        c->r[d] = v;
}
static void arm(gba_t *g, uint32_t op)
{
    gba_cpu_t *c = &g->cpu;
    uint32_t *r = c->r;
    if (!cond(c->psr, op >> 28))
        return;
    unsigned group = (op >> 25) & 7, n = (op >> 16) & 15, d = (op >> 12) & 15, s = (op >> 8) & 15,
             m = op & 15;
    bool load = op & (1 << 20), wb = op & (1 << 21), flag = op & (1 << 22), up = op & (1 << 23),
         pre = op & (1 << 24);
    if (group == 5) {
        if (pre)
            r[14] = c->pc;
        jump(c, r[15] + (sign_ext(op & 0xffffff, 24) << 2));
        return;
    }
    if (group == 4) {
        unsigned list = op & 65535;
        multiple(g, r[n], n, list, load, up, pre, wb && (!load || !(list & (1 << n))), flag);
        return;
    }
    if (group >= 6) {
        if ((op >> 24 & 15) == 15)
            gba_swi(g, (op >> 16) & 255);
        else
            g->error = GBA_UNSUPPORTED;
        return;
    }
    if ((op & 0x0ffffff0) == 0x012fff10) {
        exchange(c, r[m]);
        return;
    }
    bool half = !group && (op & 0x90) == 0x90;
    if (half && !(op & 96)) {
        if (pre) {
            unsigned width = flag ? 1 : 4;
            uint32_t a = r[n], v = flag ? gba_read(g, a, 1) : read_word(g, a);
            gba_write(g, a, r[m], width);
            r[d] = v;
        } else if (up) {
            uint64_t v =
                flag ? (uint64_t)((int64_t)(int32_t)r[m] * (int32_t)r[s]) : (uint64_t)r[m] * r[s];
            if (wb)
                v += ((uint64_t)r[n] << 32) | r[d];
            r[n] = v >> 32;
            r[d] = v;
            if (load)
                c->psr = (c->psr & ~(ZERO | NEG)) | (r[n] & NEG) | (v ? 0 : ZERO);
        } else {
            r[n] = r[m] * r[s] + (wb ? r[d] : 0);
            if (load)
                nz(c, r[n]);
        }
        g->penalty += 2;
        return;
    }
    if (group <= 1 && !half) {
        if ((op & 0x01900000) == 0x01000000) {
            unsigned id = bank(c->psr);
            if (wb) {
                uint32_t bits = operand(c, op, false);
                uint32_t mask = (n & 8 ? 0xf0000000u : 0) | (n & 1 ? 255u : 0);
                if (flag && id)
                    c->spsr[id] = (c->spsr[id] & ~mask) | (bits & mask);
                else {
                    if ((c->psr & 31) == 16)
                        mask &= ~255u;
                    status(c, (c->psr & ~mask) | (bits & mask));
                }
            } else
                r[d] = flag && id ? c->spsr[id] : c->psr;
        } else
            data(c, op);
        return;
    }
    unsigned offset = half         ? (flag ? ((op >> 4) & 240) | m : r[m])
                      : group == 2 ? op & 4095
                                   : shift(c, r[m], (op >> 5) & 3, (op >> 7) & 31, true, false);
    unsigned post = r[n] + (up ? offset : 0u - offset), addr = pre ? post : r[n];
    unsigned size = half ? 2 : flag ? 1 : 4;
    if (load) {
        g->penalty++;
        uint32_t v;
        if (half)
            v = (op & 96) == 64 ? sign_ext(gba_read(g, addr, 1), 8) : read_half(g, addr, op & 64);
        else
            v = size == 4 ? read_word(g, addr) : gba_read(g, addr, 1);
        if (d == 15)
            jump(c, v);
        else
            r[d] = v;
    } else
        gba_write(g, addr, r[d] + (d == 15 ? 4 : 0), size);
    if ((!pre || wb) && (!load || n != d))
        r[n] = post;
}
/* BIOS IRQ prologue and epilogue, without a BIOS dump. */
void gba_irq(gba_t *g)
{
    gba_cpu_t *c = &g->cpu;
    g->latch = 0xe25ef004;
    c->spsr[2] = c->psr;
    status(c, (c->psr & ~63u) | 18 | DISABLE);
    c->r[14] = c->pc + 4;
    multiple(g, c->r[13], 13, 0x500f, false, false, true, true, false);
    c->r[0] = 0x04000000;
    c->r[14] = 0x138;
    jump(c, rd32(g->iwram + 0x7ffc));
    g->penalty += 12;
}
/* ARM/Thumb program counters and the two executable buffers are aligned.
 * GCC for LX7 otherwise emits four byte loads and shifts per ARM fetch.
 * Bus reads keep the portable, unaligned path. */
_Static_assert(offsetof(gba_t, iwram) % 4 == 0, "aligned IWRAM");
static inline unsigned fetch(const uint8_t *p, bool small)
{
#ifdef __XTENSA__
    unsigned op;
    if (small)
        __asm__("l16ui %0, %1, 0" : "=a"(op) : "a"(p), "m"(*(const uint8_t (*)[2])p));
    else
        __asm__("l32i %0, %1, 0" : "=a"(op) : "a"(p), "m"(*(const uint8_t (*)[4])p));
    return op;
#else
    return small ? rd16(p) : rd32(p);
#endif
}

/* The familiar LDRH / CMP immediate / Bcc back to LDRH loop. The
 * destination cannot be the base. Allow only display status and VCOUNT,
 * both stable until the next display event. Avoid speculative bus reads. */
static bool polling(const gba_cpu_t *c, const uint8_t *branch)
{
    unsigned load = fetch(branch - 4, true), compare = fetch(branch - 2, true);
    unsigned d = load & 7, s = (load >> 3) & 7;
    if ((load & 0xf800) != 0x8800 || s == d || (compare >> 8) != (40 + d))
        return false;
    unsigned addr = c->r[s] + 2 * ((load >> 6) & 31);
    return addr == 0x4000006 || addr == 0x4000004;
}
/* Executable RAM can overwrite the next two instructions. Preserve
 * the pipeline across a store, invalidating it on control transfers.
 * ROM is immutable and needs no lookahead (or extra SD reads). */
static unsigned ram_fetch(gba_t *g, unsigned addr, bool small)
{
    if ((addr >> 24) == 3)
        return fetch(g->iwram + (addr & 32767), small);
    if ((addr >> 24) == 6)
        return fetch(g->vram + vaddr(addr), small);
    unsigned v = gba_read(g, addr, small ? 2 : 4);
    g->penalty = 0;
    g->cpu.data_bus = false;
    return v;
}
unsigned gba_step(gba_t *g)
{
    gba_cpu_t *c = &g->cpu;
    uint32_t a = c->pc;
    if (a == 0x138 && (c->psr & 31) == 18) {
        multiple(g, c->r[13], 13, 0x500f, true, true, false, true, false);
        g->latch = 0xe55ec002;
        unsigned back = c->r[14] - 4;
        restore(c);
        jump(c, back);
        return 15;
    }
    bool small = c->psr & THUMB;
    unsigned size = small ? 2 : 4;
    c->r[15] = a + 2 * size;
    c->pc = a + size;
    unsigned clocks = cost(g, a, size, !c->data_bus);
    c->data_bus = false;
    uint32_t op;
    const uint8_t *p = NULL;
    if ((a >> 24) >= 8 && (a >> 24) <= 13 && (a & 0x1ffffff) < g->size) {
        const uint8_t *base = cartridge(g, a);
        if (!base)
            return 1;
        /* The prefetch buffer of the cartridge hides the waits of straight-line
         * code. An approximation: a real one runs dry after data accesses. */
        if (REG(0x204) & 0x4000)
            clocks = small ? 1 : 2;
        p = base + (a & 1023);
        op = fetch(p, small);
    } else if ((a >> 24) == 3 || (a >> 24) == 2 || (a >> 24) == 6) {
        if (c->pipe_pc != a) {
            c->pipe[0] = ram_fetch(g, a, small);
            c->pipe[1] = ram_fetch(g, a + size, small);
        }
        op = c->pipe[0];
        c->pipe[0] = c->pipe[1];
        c->pipe[1] = ram_fetch(g, a + 2 * size, small);
        c->pipe_pc = a + size;
    } else {
        g->error = GBA_UNSUPPORTED;
        return 1;
    }
    if (small)
        thumb(g, op);
    else
        arm(g, op);
    if (!g->timers && c->pc <= a) {
        if (small && (op & 0xf0ff) == 0xd0fc && c->pc == a - 4 && (a & 1023) >= 4 && p &&
            polling(c, p))
            return 0;
        if (c->pc == a && (small ? op == 0xe7fe : op == 0xeafffffe))
            return 0;
    }
    if (c->pc != a + size) {
        unsigned next = c->psr & THUMB ? 2 : 4;
        clocks += cost(g, c->pc, next, false) + cost(g, c->pc, next, true);
        c->data_bus = false;
    }
    return clocks;
}
