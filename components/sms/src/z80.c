/* Z80. Opcodes use the x/y/z fields of the instruction, including the
 * IX/IY forms of the base and CB pages. See Sol OS emu/z80. */
#include "internal.h"
enum { C = 1, N = 2, P = 4, F3 = 8, H = 16, F5 = 32, Z = 64, S = 128, XY = F3 | F5 };
enum { BREG, CREG, DREG, EREG, HREG, LREG, FREG, AREG };
#define A c->reg[AREG]
#define F c->reg[FREG]

static unsigned sz(uint8_t v)
{
    return (v & (S | XY)) | (v ? 0 : Z);
}
static unsigned parity(uint8_t v)
{
    return (0x9669u >> ((v ^ (v >> 4)) & 15) & 1) * P;
}
static unsigned flags(uint8_t v)
{
    return sz(v) | parity(v);
}
static uint8_t fetch(sms_t *s)
{
    return sms_read(s, s->cpu.pc++);
}
static uint16_t next(sms_t *s)
{
    unsigned lo = fetch(s);
    return lo | (fetch(s) << 8);
}
static uint16_t word(sms_t *s, uint16_t a)
{
    unsigned lo = sms_read(s, a);
    return lo | (sms_read(s, a + 1) << 8);
}
static void put(sms_t *s, uint16_t a, uint16_t v)
{
    sms_write(s, a, v);
    sms_write(s, a + 1, v >> 8);
}
static void push(sms_t *s, uint16_t v)
{
    sms_write(s, --s->cpu.sp, v >> 8);
    sms_write(s, --s->cpu.sp, v);
}
static uint16_t pop(sms_t *s)
{
    uint16_t v = word(s, s->cpu.sp);
    s->cpu.sp += 2;
    return v;
}
static void refresh(sms_cpu_t *c)
{
    c->r = (c->r & 128) | ((c->r + 1) & 127);
}
static uint16_t pair(sms_cpu_t *c, unsigned p, unsigned index)
{
    if (p == 3)
        return c->sp;
    if (p == 2 && index)
        return index == 1 ? c->ix : c->iy;
    return (c->reg[p * 2] << 8) | c->reg[p * 2 + 1];
}
static void setpair(sms_cpu_t *c, unsigned p, unsigned index, uint16_t v)
{
    if (p == 3)
        c->sp = v;
    else if (p == 2 && index) {
        if (index == 1)
            c->ix = v;
        else
            c->iy = v;
    } else {
        c->reg[p * 2] = v >> 8;
        c->reg[p * 2 + 1] = v;
    }
}
static uint8_t get8(sms_t *s, unsigned r, unsigned index, uint16_t addr)
{
    if (r == 6)
        return sms_read(s, addr);
    if ((r == 4 || r == 5) && index)
        return pair(&s->cpu, 2, index) >> (r == 4 ? 8 : 0);
    return s->cpu.reg[r];
}
static void set8(sms_t *s, unsigned r, unsigned index, uint16_t addr, uint8_t v)
{
    if (r == 6)
        sms_write(s, addr, v);
    else if ((r == 4 || r == 5) && index) {
        unsigned a = pair(&s->cpu, 2, index);
        setpair(&s->cpu, 2, index, r == 4 ? (a & 255) | (v << 8) : (a & 65280) | v);
    } else
        s->cpu.reg[r] = v;
}
static bool cond(sms_cpu_t *c, unsigned y)
{
    static const uint8_t bits[] = {Z, C, P, S};
    return !!(F & bits[y / 2]) == (y & 1);
}
static void alu(sms_cpu_t *c, unsigned op, unsigned b)
{
    unsigned a = A;
    if (op >= 4 && op < 7) {
        A = op == 4 ? a & b : op == 5 ? a ^ b : a | b;
        F = flags(A) | (op == 4 ? H : 0);
    } else {
        unsigned carry = (op == 1 || op == 3) ? (F & C) : 0;
        bool sub = op >= 2;
        unsigned v = sub ? a - b - carry : a + b + carry;
        F = sz(v) | ((v >> 8) & 1) | ((a ^ b ^ v) & H) | (sub ? N : 0) |
            (((a ^ v) & (sub ? (a ^ b) : ~(a ^ b)) & 128) ? P : 0);
        if (op == 7)
            F = (F & ~XY) | (b & XY);
        else
            A = v;
    }
}
static uint16_t add16(sms_cpu_t *c, unsigned a, unsigned b, bool sub, bool full)
{
    unsigned carry = full ? (F & C) : 0;
    unsigned v = sub ? a - b - carry : a + b + carry;
    unsigned f = (v >> 16 & 1) | ((v >> 8) & XY) | (((v ^ a ^ b) >> 8) & H);
    if (full)
        f |= (sub ? N : 0) | ((v >> 8) & S) | ((v & 65535) ? 0 : Z) |
             (((a ^ v) & (sub ? a ^ b : ~(a ^ b)) & 32768) ? P : 0);
    else
        f |= F & (S | Z | P);
    F = f;
    return v;
}
static uint8_t rotate(sms_cpu_t *c, unsigned op, uint8_t v)
{
    unsigned carry = (op & 1) ? v & 1 : v >> 7;
    unsigned bit = op < 2 ? carry : op < 4 ? F & C : op == 5 ? v >> 7 : op == 6;
    F = carry;
    return op & 1 ? (v >> 1) | (bit << 7) : (v << 1) | bit;
}
static unsigned cb(sms_t *s, unsigned idx)
{
    sms_cpu_t *c = &s->cpu;
    uint16_t addr = pair(c, 2, idx);
    if (idx)
        addr += (int8_t)fetch(s);
    else
        refresh(c);
    unsigned op = fetch(s), x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    bool mem = idx || z == 6;
    unsigned v = get8(s, mem ? 6 : z, 0, addr);
    if (x == 1) {
        unsigned mask = 1 << y;
        F = (F & C) | H | ((v & mask) ? (mask & S) : Z | P) | ((idx ? addr >> 8 : v) & XY);
        return idx ? 16 : mem ? 12 : 8;
    }
    if (!x) {
        v = rotate(c, y, v);
        F |= flags(v);
    } else
        v = x == 2 ? v & ~(1u << y) : v | (1u << y);
    if (idx)
        sms_write(s, addr, v);
    if (!idx || z != 6)
        set8(s, z, 0, addr, v);
    return idx ? 19 : mem ? 15 : 8;
}
static unsigned block(sms_t *s, unsigned op)
{
    sms_cpu_t *c = &s->cpu;
    unsigned bc = pair(c, 0, 0), de = pair(c, 1, 0), hl = pair(c, 2, 0), kind = op & 3;
    int d = op & 8 ? -1 : 1;
    unsigned v = kind == 2 ? sms_in(s, bc) : sms_read(s, hl);
    bool more;
    if (kind == 0) {
        sms_write(s, de, v);
        setpair(c, 1, 0, de + d);
        more = --bc != 0;
        unsigned t = v + A;
        F = (F & (S | Z | C)) | (more ? P : 0) | (t & 8) | ((t & 2) << 4);
    } else if (kind == 1) {
        uint8_t diff = A - v;
        unsigned half = (A ^ v ^ diff) & H;
        unsigned t = diff - !!half;
        F = (F & C) | N | half | (sz(diff) & (Z | S)) | (--bc ? P : 0) | (t & 8) | ((t & 2) << 4);
        more = bc && diff;
    } else {
        if (kind == 2)
            sms_write(s, hl, v);
        else
            sms_out(s, bc, v);
        bc -= 256;
        unsigned t = v + (uint8_t)((kind == 2 ? bc : hl) + d);
        more = (uint8_t)(bc >> 8) != 0;
        F = sz(bc >> 8) | ((v & 128) ? N : 0) | (t > 255 ? H | C : 0) | parity((t & 7) ^ (bc >> 8));
    }
    setpair(c, 0, 0, bc);
    setpair(c, 2, 0, hl + d);
    if ((op & 16) && more) {
        c->pc -= 2;
        return 21;
    }
    return 16;
}
static unsigned ed(sms_t *s)
{
    sms_cpu_t *c = &s->cpu;
    refresh(c);
    unsigned op = fetch(s), y = op >> 3 & 7, p = y >> 1, v, addr;
    if ((op & 0xe4) == 0xa0)
        return block(s, op);
    if ((op & 0xc0) != 0x40)
        return 8;
    unsigned hl = pair(c, 2, 0);
    switch (op & 7) {
    case 0:
        v = sms_in(s, c->reg[1]);
        if (y != 6)
            c->reg[y] = v;
        F = (F & C) | flags(v);
        return 12;
    case 1:
        sms_out(s, c->reg[1], y == 6 ? 0 : c->reg[y]);
        return 12;
    case 2:
        setpair(c, 2, 0, add16(c, hl, pair(c, p, 0), !(y & 1), true));
        return 15;
    case 3:
        addr = next(s);
        if (y & 1)
            setpair(c, p, 0, word(s, addr));
        else
            put(s, addr, pair(c, p, 0));
        return 20;
    case 4:
        v = A;
        A = 0;
        alu(c, 2, v);
        return 8;
    case 5:
        c->pc = pop(s);
        c->iff = c->iff2;
        return 14;
    case 6:
        c->im = (y & 2) ? (y & 3) - 1 : 0;
        return 8;
    default:
        switch (y) {
        case 0:
            c->i = A;
            return 9;
        case 1:
            c->r = A;
            return 9;
        case 2:
        case 3:
            A = y == 2 ? c->i : c->r;
            F = (F & C) | sz(A) | (c->iff2 ? P : 0);
            return 9;
        case 4:
        case 5:
            v = sms_read(s, hl);
            sms_write(s, hl, y == 4 ? (A << 4) | (v >> 4) : (v << 4) | (A & 15));
            A = (A & 240) | (y == 4 ? v & 15 : v >> 4);
            F = (F & C) | flags(A);
            return 18;
        default:
            return 8;
        }
    }
}
static void misc(sms_cpu_t *c, unsigned y)
{
    unsigned old = F, a = A;
    if (y < 4) {
        A = rotate(c, y, A);
        F |= (old & (S | Z | P)) | (A & XY);
        return;
    }
    if (y == 4) {
        unsigned carry = (old & C) || a > 0x99;
        unsigned correction = ((old & H) || (a & 15) > 9 ? 6 : 0) | (carry ? 96 : 0);
        A = old & N ? a - correction : a + correction;
        F = flags(A) | (old & N) | ((A ^ a) & H) | carry;
    } else if (y == 5) {
        A = ~A;
        F = (F & ~XY) | H | N | (A & XY);
    } else
        F = (F & (S | Z | P)) | (A & XY) | (y == 6 ? C : (F & C) ? H : C);
}
static void swap(uint8_t *a, uint8_t *b)
{
    uint8_t v = *a;
    *a = *b;
    *b = v;
}
/* A prefix is a separate four-cycle slice. A ROM filled with DD or FD
 * cannot keep the interpreter inside one instruction indefinitely. */
unsigned sms_step(sms_t *s, bool irq)
{
    sms_cpu_t *c = &s->cpu;
    unsigned idx = c->prefix;
    refresh(c);
    if (!idx && (c->nmi || (irq && c->iff && !c->delay))) {
        c->halt = false;
        push(s, c->pc);
        if (c->nmi) {
            c->nmi = false;
            c->iff2 = c->iff;
            c->iff = false;
            c->pc = 0x66;
            return 11;
        }
        c->iff = c->iff2 = false;
        c->pc = c->im == 2 ? word(s, (c->i << 8) | 255) : 0x38;
        return c->im == 2 ? 19 : 13;
    }
    if (c->halt)
        return 4;
    c->delay = false;
    c->prefix = 0;
    unsigned op = fetch(s), x = op >> 6, y = op >> 3 & 7, z = op & 7, p = y / 2, q = y & 1;
    if (op == 0xdd || op == 0xfd) {
        c->prefix = op == 0xdd ? 1 : 2;
        return 4;
    }
    if (op == 0xcb)
        return cb(s, idx);
    if (op == 0xed)
        return ed(s);
    uint16_t hl = pair(c, 2, idx), addr = hl;
    unsigned v, t;
    if (x == 1) {
        if (op == 0x76) {
            c->halt = true;
            return 4;
        }
        bool mem = y == 6 || z == 6;
        if (mem && idx)
            addr += (int8_t)fetch(s);
        v = get8(s, z, mem ? 0 : idx, addr);
        set8(s, y, mem ? 0 : idx, addr, v);
        return mem ? (idx ? 15 : 7) : 4;
    }
    if (x == 2) {
        if (z == 6 && idx)
            addr += (int8_t)fetch(s);
        alu(c, y, get8(s, z, idx, addr));
        return z == 6 ? (idx ? 15 : 7) : 4;
    }
    if (x == 0)
        switch (z) {
        case 0:
            if (!y)
                return 4;
            if (y == 1) {
                swap(&A, &c->alt[7]);
                swap(&F, &c->alt[6]);
                return 4;
            }
            v = fetch(s);
            if (y == 3 || (y == 2 ? --c->reg[0] != 0 : cond(c, y - 4))) {
                c->pc += (int8_t)v;
                return y == 2 ? 13 : 12;
            }
            return y == 2 ? 8 : 7;
        case 1:
            if (!q) {
                setpair(c, p, idx, next(s));
                return 10;
            }
            setpair(c, 2, idx, add16(c, hl, pair(c, p, idx), false, false));
            return 11;
        case 2:
            addr = p < 2 ? pair(c, p, 0) : next(s);
            if (p == 2) {
                if (q)
                    setpair(c, 2, idx, word(s, addr));
                else
                    put(s, addr, hl);
                return 16;
            }
            if (q)
                A = sms_read(s, addr);
            else
                sms_write(s, addr, A);
            return p == 3 ? 13 : 7;
        case 3:
            setpair(c, p, idx, pair(c, p, idx) + (q ? -1 : 1));
            return 6;
        case 4:
        case 5:
        case 6:
            if (y == 6 && idx)
                addr += (int8_t)fetch(s);
            if (z == 6)
                v = fetch(s);
            else {
                unsigned a = get8(s, y, idx, addr);
                v = a + (z == 4 ? 1 : -1);
                F = (F & C) | sz(v) | ((a ^ v) & H) | (z == 5 ? N : 0) |
                    (a == (z == 4 ? 127 : 128) ? P : 0);
            }
            set8(s, y, idx, addr, v);
            if (z == 6)
                return y == 6 ? (idx ? 15 : 10) : 7;
            return y == 6 ? (idx ? 19 : 11) : 4;
        default:
            misc(c, y);
            return 4;
        }
    switch (z) {
    case 0:
        if (!cond(c, y))
            return 5;
        c->pc = pop(s);
        return 11;
    case 1:
        if (!q) {
            v = pop(s);
            if (p == 3) {
                A = v >> 8;
                F = v;
            } else
                setpair(c, p, idx, v);
            return 10;
        }
        if (!p) {
            c->pc = pop(s);
            return 10;
        }
        if (p == 1) {
            for (unsigned i = 0; i < 6; i++)
                swap(c->reg + i, c->alt + i);
            return 4;
        }
        if (p == 2) {
            c->pc = hl;
            return 4;
        }
        c->sp = hl;
        return 6;
    case 2:
        addr = next(s);
        if (cond(c, y))
            c->pc = addr;
        return 10;
    case 3:
        switch (y) {
        case 0:
            c->pc = next(s);
            return 10;
        case 2:
            sms_out(s, fetch(s), A);
            return 11;
        case 3:
            A = sms_in(s, fetch(s));
            return 11;
        case 4:
            v = word(s, c->sp);
            put(s, c->sp, hl);
            setpair(c, 2, idx, v);
            return 19;
        case 5:
            t = pair(c, 1, 0);
            setpair(c, 1, 0, pair(c, 2, 0));
            setpair(c, 2, 0, t);
            return 4;
        default:
            c->iff = c->iff2 = c->delay = y == 7;
            return 4;
        }
    case 4:
    case 5:
        if (z == 5 && !q) {
            push(s, p == 3 ? (A << 8) | F : pair(c, p, idx));
            return 11;
        }
        addr = next(s);
        if (z == 4 && !cond(c, y))
            return 10;
        push(s, c->pc);
        c->pc = addr;
        return 17;
    default:
        if (z == 6) {
            alu(c, y, fetch(s));
            return 7;
        }
        push(s, c->pc);
        c->pc = y * 8;
        return 11;
    }
}
