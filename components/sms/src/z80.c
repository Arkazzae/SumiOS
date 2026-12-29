/* Z80. Opcodes use the x/y/z fields of the instruction, including the
 * IX/IY forms of the base and CB pages. See Sol OS emu/z80. */
#include "internal.h"
enum { C = 1, N = 2, P = 4, F3 = 8, H = 16, F5 = 32, Z = 64, S = 128, XY = F3 | F5 };
enum { BREG, CREG, DREG, EREG, HREG, LREG, FREG, AREG };
/* The registers in the order of the opcodes lie in pairs with the low byte first. */
#define REG(i) (((uint8_t *)c->pair)[(i) ^ 1])
#define A REG(AREG)
#define F REG(FREG)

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
    return c->pair[p == 2 && index ? 3 + index : p];
}
static void setpair(sms_cpu_t *c, unsigned p, unsigned index, uint16_t v)
{
    if (p == 3)
        c->sp = v;
    else
        c->pair[p == 2 && index ? 3 + index : p] = v;
}
static uint8_t get8(sms_t *s, unsigned r, unsigned index, uint16_t addr)
{
    if (r == 6)
        return sms_read(s, addr);
    if ((r == 4 || r == 5) && index)
        return pair(&s->cpu, 2, index) >> (r == 4 ? 8 : 0);
    sms_cpu_t *c = &s->cpu;
    return REG(r);
}
static void set8(sms_t *s, unsigned r, unsigned index, uint16_t addr, uint8_t v)
{
    if (r == 6)
        sms_write(s, addr, v);
    else if ((r == 4 || r == 5) && index) {
        unsigned a = pair(&s->cpu, 2, index);
        setpair(&s->cpu, 2, index, r == 4 ? (a & 255) | (v << 8) : (a & 65280) | v);
    } else {
        sms_cpu_t *c = &s->cpu;
        REG(r) = v;
    }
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
        v = sms_in(s, REG(1));
        if (y != 6)
            REG(y) = v;
        F = (F & C) | flags(v);
        return 12;
    case 1:
        sms_out(s, REG(1), y == 6 ? 0 : REG(y));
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
static void swap(uint16_t *a, uint16_t *b)
{
    uint16_t v = *a;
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
        s->idle = s->polls = 0;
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
                swap(&c->pair[3], &c->alt[3]);
                return 4;
            }
            v = fetch(s);
            if (y == 3 || (y == 2 ? --REG(0) != 0 : cond(c, y - 4))) {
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
            for (unsigned i = 0; i < 3; i++)
                swap(c->pair + i, c->alt + i);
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

/* Loops that only wait read a place in memory or a port, compare and jump back.
 * Returns the cycles of one pass with the jump, which takes last, plus STEP for
 * each instruction, plus PORT or STATUS for what is read. 0 if the loop does
 * more. The status is the same from the second read on, until the line ends. */
enum { STEP = 256, PORT = 65536, STATUS = 131072 };
static __attribute__((noinline)) unsigned waiting(const uint8_t *p, const uint8_t *end,
                                                  unsigned last)
{
    unsigned pass = last + STEP;
    while (p < end) {
        unsigned op = *p++, cycles;
        if (op == 0)
            cycles = 4;
        else if (op == 0x3a) {
            cycles = 13;
            p += 2;
        } else if (op == 0x0a || op == 0x1a)
            cycles = 7;
        else if ((op & 0xf8) == 0x78 || (op & 0xc0) == 0x80) /* LD A and the ALU */
            cycles = (op & 7) == 6 ? 7 : 4;
        else if ((op & 0xc7) == 0xc6) {
            cycles = 7;
            p++;
        } else if (op == 0xdb && *p >= 64 && (*p & 0xc1) != 0x80) {
            cycles = 11;
            pass |= *p >= 128 && *p < 192 ? STATUS : PORT;
            p++;
        } else if ((op == 0xdd || op == 0xfd) && p[0] == 0xcb && (p[2] & 0xc0) == 0x40) {
            cycles = 20;
            pass += STEP;
            p += 3;
        } else if (op == 0xcb && (*p & 0xc0) == 0x40) {
            cycles = (*p & 7) == 6 ? 12 : 8;
            pass += STEP;
            p++;
        } else
            return 0;
        pass += cycles + STEP;
    }
    return p == end ? pass : 0;
}

/* The flags of a result, and those after a step up to it or down to it. */
#define FLAGS4(f, v) f(v), f((v) + 1), f((v) + 2), f((v) + 3)
#define FLAGS16(f, v) FLAGS4(f, v), FLAGS4(f, (v) + 4), FLAGS4(f, (v) + 8), FLAGS4(f, (v) + 12)
#define FLAGS64(f, v)                                                               \
    FLAGS16(f, v), FLAGS16(f, (v) + 16), FLAGS16(f, (v) + 32), FLAGS16(f, (v) + 48)
#define FLAGS256(f) {FLAGS64(f, 0), FLAGS64(f, 64), FLAGS64(f, 128), FLAGS64(f, 192)}
#define SIGN(v) (((v) & (S | XY)) | ((v) ? 0 : Z))
#define EVEN(v) (0x9669 >> (((v) ^ (v) >> 4) & 15) & 1 ? P : 0)
#define PLAIN(v) (SIGN(v) | EVEN(v))
#define UP(v) (SIGN(v) | ((v) & 15 ? 0 : H) | ((v) == 128 ? P : 0))
#define DOWN(v) (SIGN(v) | N | (((v) & 15) == 15 ? H : 0) | ((v) == 127 ? P : 0))
static const uint8_t plain[256] = FLAGS256(PLAIN), up[256] = FLAGS256(UP),
                     down[256] = FLAGS256(DOWN);

#define R(i) (((uint8_t *)c->pair)[(i) ^ 1])
#define HERE() ((uint16_t)((uintptr_t)p - origin))
#define SYNC()                                                                      \
    (REG(AREG) = (uint8_t)a, REG(FREG) = (uint8_t)f, c->pc = HERE(),                \
     c->r = (uint8_t)((c->r & 128) | ((c->r + steps) & 127)), s->cycles = to - (unsigned)left)
#define NEXT()                                                                      \
    do {                                                                            \
        if (__builtin_expect(left <= 0, 0))                                         \
            goto leave;                                                             \
        if (__builtin_expect(p >= limit, 0))                                        \
            goto land;                                                              \
        code = *p++;                                                                \
        steps++;                                                                    \
        goto *start[code];                                                          \
    } while (0)
#define END(cost)                                                                   \
    do {                                                                            \
        left -= (cost);                                                             \
        NEXT();                                                                     \
    } while (0)
#define READ(to_, at)                                                               \
    do {                                                                            \
        unsigned at_ = (at);                                                        \
        const uint8_t *page_ = s->map[at_ >> 13];                                   \
        if (__builtin_expect(page_ != NULL, 1))                                     \
            to_ = page_[at_ & 8191];                                                \
        else {                                                                      \
            to_ = sms_read(s, (uint16_t)at_);                                       \
            if (s->error)                                                           \
                goto leave;                                                         \
        }                                                                           \
    } while (0)
/* A write below $c000 or at the top may move a bank. Then the code is looked
 * up again. */
#define WRITE(at, value)                                                            \
    do {                                                                            \
        unsigned at_ = (at);                                                        \
        if (at_ - 0xc000 < 0x3ffc && s->map[at_ >> 13])                             \
            s->ram[at_ & 8191] = (uint8_t)(value);                                  \
        else {                                                                      \
            sms_write(s, (uint16_t)at_, (uint8_t)(value));                          \
            limit = NULL;                                                           \
        }                                                                           \
    } while (0)
#define WORD() (p += 2, p[-2] | (unsigned)p[-1] << 8)
#define MEETS() (!(f & conditions[code >> 4 & 3]) == !(code & 8))

/* The common instructions, until the clock reaches to or something happens that
 * sms_run has to look at. Everything else is one call of sms_step. Code is
 * read through p, a pointer into the page. limit is two bytes before its end. */
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("no-crossjumping", "no-gcse", "no-tree-pre")))
#endif
static void fast(sms_t *s, unsigned to)
{
    static const uint8_t conditions[] = {Z, C, P, S};
    static const void *const start[256] = {
        &&nop, &&ld_16, &&st_bc, &&inc_16, &&inc_r, &&dec_r, &&ld_n, &&turn_a,
        &&ex_af, &&add_16, &&ld_a_bc, &&dec_16, &&inc_r, &&dec_r, &&ld_n, &&turn_a,
        &&djnz, &&ld_16, &&st_de, &&inc_16, &&inc_r, &&dec_r, &&ld_n, &&turn_a,
        &&jr, &&add_16, &&ld_a_de, &&dec_16, &&inc_r, &&dec_r, &&ld_n, &&turn_a,
        &&jr_nz, &&ld_16, &&st_hl_nn, &&inc_16, &&inc_r, &&dec_r, &&ld_n, &&slow,
        &&jr_z, &&add_16, &&ld_hl_nn, &&dec_16, &&inc_r, &&dec_r, &&ld_n, &&cpl,
        &&jr_nc, &&ld_sp, &&st_a_nn, &&inc_sp, &&inc_m, &&dec_m, &&st_n, &&scf,
        &&jr_c, &&add_sp, &&ld_a_nn, &&dec_sp, &&inc_a, &&dec_a, &&ld_a_n, &&ccf,
        &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rm, &&ld_ra,
        &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rm, &&ld_ra,
        &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rm, &&ld_ra,
        &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rm, &&ld_ra,
        &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rm, &&ld_ra,
        &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rr, &&ld_rm, &&ld_ra,
        &&st_r, &&st_r, &&st_r, &&st_r, &&st_r, &&st_r, &&slow, &&st_a,
        &&ld_ar, &&ld_ar, &&ld_ar, &&ld_ar, &&ld_ar, &&ld_ar, &&ld_am, &&nop,
        &&add_r, &&add_r, &&add_r, &&add_r, &&add_r, &&add_r, &&alu_m, &&alu_a,
        &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_m, &&alu_a,
        &&sub_r, &&sub_r, &&sub_r, &&sub_r, &&sub_r, &&sub_r, &&alu_m, &&alu_a,
        &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_m, &&alu_a,
        &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_m, &&and_a,
        &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_r, &&alu_m, &&xor_a,
        &&or_r, &&or_r, &&or_r, &&or_r, &&or_r, &&or_r, &&alu_m, &&or_a,
        &&cp_r, &&cp_r, &&cp_r, &&cp_r, &&cp_r, &&cp_r, &&alu_m, &&alu_a,
        &&ret_cc, &&pop, &&jp_cc, &&jp, &&call_cc, &&push, &&alu_n, &&rst,
        &&ret_cc, &&ret, &&jp_cc, &&bits, &&call_cc, &&call, &&alu_n, &&rst,
        &&ret_cc, &&pop, &&jp_cc, &&out_n, &&call_cc, &&push, &&alu_n, &&rst,
        &&ret_cc, &&exx, &&jp_cc, &&in_n, &&call_cc, &&index_x, &&alu_n, &&rst,
        &&ret_cc, &&pop, &&jp_cc, &&slow, &&call_cc, &&push, &&alu_n, &&rst,
        &&ret_cc, &&jp_hl, &&jp_cc, &&ex_de, &&call_cc, &&extended, &&alu_n, &&rst,
        &&ret_cc, &&pop_af, &&jp_cc, &&di, &&call_cc, &&push_af, &&alu_n, &&rst,
        &&ret_cc, &&ld_sp_hl, &&jp_cc, &&slow, &&call_cc, &&index_y, &&alu_n, &&rst,
    };
    static const void *const alu[8] = {
        &&add, &&adc, &&sub, &&sbc, &&and, &&xor, &&or, &&cp,
    };
    sms_cpu_t *c = &s->cpu;
    const uint8_t *p, *limit, *tail, *seen = NULL, *dull = NULL;
    uintptr_t origin;
    unsigned a = REG(AREG), f = REG(FREG), pc = c->pc, code = 0, v = 0, t = 0, addr = 0;
    unsigned steps = 0, pass = 0, seen_a = 0, seen_f = 0, size = 0, last = 0;
    int left = (int)(to - s->cycles), seen_left = 0, jump;
    if (s->polls && (s->status || s->hint))
        s->idle = s->polls = 0;
    if (s->idle) { /* nothing but an interrupt or the status ends the wait */
        unsigned rounds = (unsigned)(left - 1) / s->idle;
        left -= (int)(rounds * s->idle);
        steps = rounds * s->idle_steps;
    }
    c->delay = false;
    goto find;

land: /* The end of a page, or another bank. */
    pc = HERE();
find:
    p = s->map[pc >> 13];
    if (!p) {
        sms_read(s, (uint16_t)pc);
        p = s->map[pc >> 13];
    }
    if (!p || (pc & 8191) > 8189 || s->error) {
        /* Two pages, or no memory to point at. */
        origin = 0;
        p = (const uint8_t *)(uintptr_t)pc;
        if (s->error)
            goto leave;
        goto step;
    }
    limit = p + 8190;
    p += pc & 8191;
    origin = (uintptr_t)p - pc;
    code = *p++;
    steps++;
    goto *start[code];

slow: /* p is after the first byte */
    p--;
    steps--;
step:
    SYNC();
    steps = sms_step(s, false);
    s->cycles += steps;
    return;
leave:
    SYNC();
    return;

nop: END(4);
ld_16: c->pair[code >> 4] = (uint16_t)WORD(); END(10);
ld_sp: c->sp = (uint16_t)WORD(); END(10);
ld_sp_hl: c->sp = c->pair[2]; END(6);
inc_16: c->pair[code >> 4]++; END(6);
dec_16: c->pair[code >> 4]--; END(6);
inc_sp: c->sp++; END(6);
dec_sp: c->sp--; END(6);
add_sp: v = c->sp; goto add_hl;
add_16: v = c->pair[code >> 4];
add_hl:
    addr = c->pair[2];
    t = addr + v;
    c->pair[2] = (uint16_t)t;
    f = (f & (S | Z | P)) | t >> 16 | (t >> 8 & XY) | ((t ^ addr ^ v) >> 8 & H);
    END(11);
inc_r:
    v = (R(code >> 3) + 1) & 255;
    R(code >> 3) = (uint8_t)v;
    f = (f & C) | up[v];
    END(4);
dec_r:
    v = (R(code >> 3) - 1) & 255;
    R(code >> 3) = (uint8_t)v;
    f = (f & C) | down[v];
    END(4);
inc_a: a = (a + 1) & 255; f = (f & C) | up[a]; END(4);
dec_a: a = (a - 1) & 255; f = (f & C) | down[a]; END(4);
inc_m:
    addr = c->pair[2];
    READ(v, addr);
    v = (v + 1) & 255;
    f = (f & C) | up[v];
    left -= 11;
    goto store;
dec_m:
    addr = c->pair[2];
    READ(v, addr);
    v = (v - 1) & 255;
    f = (f & C) | down[v];
    left -= 11;
store:
    WRITE(addr, v);
    NEXT();
ld_n: R(code >> 3) = *p++; END(7);
ld_a_n: a = *p++; END(7);
st_n: v = *p++; addr = c->pair[2]; left -= 10; goto store;
st_r: v = R(code & 7); addr = c->pair[2]; left -= 7; goto store;
st_a: v = a; addr = c->pair[2]; left -= 7; goto store;
st_bc: v = a; addr = c->pair[0]; left -= 7; goto store;
st_de: v = a; addr = c->pair[1]; left -= 7; goto store;
st_a_nn: v = a; addr = WORD(); left -= 13; goto store;
ld_a_nn: addr = WORD(); left -= 13; goto load_a;
ld_a_bc: addr = c->pair[0]; left -= 7; goto load_a;
ld_a_de: addr = c->pair[1]; left -= 7; goto load_a;
ld_am: addr = c->pair[2]; left -= 7;
load_a: READ(a, addr); NEXT();
ld_rm: READ(v, c->pair[2]); R(code >> 3 & 7) = (uint8_t)v; END(7);
ld_rr: v = R(code & 7); R(code >> 3 & 7) = (uint8_t)v; END(4);
ld_ra: R(code >> 3 & 7) = (uint8_t)a; END(4);
ld_ar: a = R(code & 7); END(4);
st_hl_nn: addr = WORD(); t = c->pair[2]; left -= 16; goto store_16;
store_16:
    WRITE(addr, t & 255);
    addr = (addr + 1) & 0xffff;
    WRITE(addr, t >> 8);
    NEXT();
ld_hl_nn: addr = WORD(); left -= 16; size = 2;
load_16:
    READ(v, addr);
    READ(t, (addr + 1) & 0xffff);
    c->pair[size] = (uint16_t)(t << 8 | v);
    NEXT();

add_r: v = R(code & 7); left -= 4; goto add;
sub_r: v = R(code & 7); left -= 4; goto sub;
or_r: v = R(code & 7); left -= 4; goto or;
cp_r: v = R(code & 7); left -= 4; goto cp;
alu_r: v = R(code & 7); left -= 4; goto *alu[code >> 3 & 7];
alu_a: v = a; left -= 4; goto *alu[code >> 3 & 7];
alu_m: READ(v, c->pair[2]); left -= 7; goto *alu[code >> 3 & 7];
alu_n: v = *p++; left -= 7; goto *alu[code >> 3 & 7];
and_a: f = plain[a] | H; END(4);
or_a: f = plain[a]; END(4);
xor_a: a = 0; f = Z | P; END(4);
and: a &= v; f = plain[a] | H; NEXT();
xor: a ^= v; f = plain[a]; NEXT();
or: a |= v; f = plain[a]; NEXT();
adc: t = a + v + (f & C); goto added;
add: t = a + v;
added:
    f = (plain[t & 255] & ~(unsigned)P) | t >> 8 | ((a ^ v ^ t) & H) |
        ((a ^ t) & (v ^ t) & 128) >> 5;
    a = t & 255;
    NEXT();
sbc: t = a - v - (f & C); goto taken_off;
sub: t = a - v;
taken_off:
    f = (plain[t & 255] & ~(unsigned)P) | N | (t >> 8 & 1) | ((a ^ v ^ t) & H) |
        ((a ^ v) & (a ^ t) & 128) >> 5;
    a = t & 255;
    NEXT();
cp:
    t = a - v;
    f = (plain[t & 255] & (S | Z)) | (v & XY) | N | (t >> 8 & 1) | ((a ^ v ^ t) & H) |
        ((a ^ v) & (a ^ t) & 128) >> 5;
    NEXT();

turn_a: /* RLCA, RRCA, RLA, RRA */
    v = a << 1;
    t = code & 16 ? f & C : code & 8 ? a & 1 : a >> 7;
    f = (f & (S | Z | P)) | (code & 8 ? a & 1 : a >> 7);
    a = code & 8 ? a >> 1 | t << 7 : (v | t) & 255;
    f |= a & XY;
    END(4);
cpl: a ^= 255; f = (f & (S | Z | P | C)) | H | N | (a & XY); END(4);
scf: f = (f & (S | Z | P)) | (a & XY) | C; END(4);
ccf: f = (f & (S | Z | P)) | (a & XY) | (f & C ? H : C); END(4);

djnz:
    v = (R(BREG) - 1) & 255;
    R(BREG) = (uint8_t)v;
    if (!v) {
        p++;
        END(8);
    }
    if (*p == 0xfe && left > 13) { /* a delay: DJNZ to itself */
        unsigned rounds = (unsigned)(left - 1) / 13;
        if (rounds > v)
            rounds = v;
        /* The jump below still has to be made, or the one that falls through. */
        if (rounds == v)
            rounds--;
        R(BREG) = (uint8_t)(v - rounds);
        left -= (int)rounds * 13;
        steps += rounds;
    }
    jump = (int8_t)*p++;
    left -= 13;
    last = 0;
    goto hop;
jr_nz: if (f & Z) goto stay; goto jr;
jr_z: if (f & Z) goto jr; goto stay;
jr_nc: if (f & C) goto stay; goto jr;
jr_c: if (f & C) goto jr;
stay: p++; END(7);
jr:
    jump = (int8_t)*p++;
    left -= 12;
    last = 12;
    size = 2;
hop:
    tail = p;
    p += jump;
    if (jump < 0) {
        if (p < limit - 8190)
            limit = NULL; /* it leads to the page before */
        else if (last && jump >= -12)
            goto wait;
    }
    NEXT();
wait: /* A short way back. If the pass before began and ended the same, so do all. */
    if (tail == dull)
        NEXT();
    if (tail != seen) {
        pass = waiting(p, tail - size, last);
        if (!pass) {
            dull = tail;
            NEXT();
        }
        seen = tail;
    } else if (seen_left - left == (int)(pass & 255) && seen_a == a && seen_f == f && left > 0) {
        unsigned cycles = pass & 255, rounds = (unsigned)(left - 1) / cycles;
        left -= (int)(rounds * cycles);
        steps += rounds * (pass >> 8 & 255);
        if (!(pass & PORT)) {
            s->idle = (uint8_t)cycles;
            s->idle_steps = (uint8_t)(pass >> 8);
            s->polls = (pass & STATUS) != 0;
        }
    }
    seen_left = left;
    seen_a = a;
    seen_f = f;
    NEXT();
jp_cc:
    if (MEETS())
        goto jp;
    p += 2;
    END(10);
jp:
    addr = WORD();
    left -= 10;
    t = HERE() - addr;
    if (t >= 3 && t <= 13 && (addr ^ (HERE() - 1u)) >> 13 == 0) {
        tail = p;
        p -= t;
        last = 10;
        size = 3;
        goto wait;
    }
    pc = addr;
jumped: /* to pc */
    if (left <= 0) {
        origin = 0;
        p = (const uint8_t *)(uintptr_t)pc;
        goto leave;
    }
    goto find;
jp_hl: pc = c->pair[2]; left -= 4; goto jumped;
call_cc:
    if (MEETS())
        goto call;
    p += 2;
    END(10);
call:
    pc = WORD();
    left -= 17;
    t = HERE();
    goto enter;
rst:
    pc = code & 56;
    left -= 11;
    t = HERE();
enter:
    addr = c->sp = (uint16_t)(c->sp - 2);
    WRITE((addr + 1) & 0xffff, t >> 8);
    WRITE(addr, t & 255);
    goto jumped;
ret_cc:
    if (!MEETS())
        END(5);
    left -= 1;
ret:
    left -= 10;
    addr = c->sp;
    READ(v, addr);
    READ(t, (addr + 1) & 0xffff);
    c->sp = (uint16_t)(addr + 2);
    pc = t << 8 | v;
    goto jumped;
push_af: t = a << 8 | f; left -= 11; goto push_t;
push: t = c->pair[code >> 4 & 3]; left -= 11;
push_t:
    addr = c->sp = (uint16_t)(c->sp - 2);
    WRITE((addr + 1) & 0xffff, t >> 8);
    WRITE(addr, t & 255);
    NEXT();
pop_af:
    addr = c->sp;
    c->sp = (uint16_t)(addr + 2);
    READ(f, addr);
    READ(a, (addr + 1) & 0xffff);
    END(10);
pop: size = code >> 4 & 3; left -= 10;
pop_size:
    addr = c->sp;
    c->sp = (uint16_t)(addr + 2);
    goto load_16;

ex_de: t = c->pair[1]; c->pair[1] = c->pair[2]; c->pair[2] = (uint16_t)t; END(4);
ex_af:
    t = c->alt[3];
    c->alt[3] = (uint16_t)(f << 8 | a);
    a = t & 255;
    f = t >> 8;
    END(4);
exx:
    for (int i = 0; i < 3; i++) {
        t = c->pair[i];
        c->pair[i] = c->alt[i];
        c->alt[i] = (uint16_t)t;
    }
    END(4);
di: c->iff = c->iff2 = false; END(4);

out_n: /* A control port may raise an interrupt or move the memory. */
    v = *p;
    if (v < 64 || (v >= 128 && v < 192 && (v & 1)))
        goto slow;
    p++;
    sms_out(s, (uint8_t)v, (uint8_t)a);
    END(11);
in_n:
    v = *p;
    p++;
    s->cycles = to - (unsigned)left;
    a = sms_in(s, (uint8_t)v);
    left -= 11;
    if (left > 0 && !s->status && !s->hint)
        s->irq = false; /* the status was read, which takes the interrupt back */
    NEXT();

bits: /* The CB page on a register or (HL) */
    code = *p++;
    steps++;
    size = code & 7;
    left -= 8;
    if (size == 7)
        v = a;
    else if (size == 6) {
        addr = c->pair[2];
        READ(v, addr);
        left -= code >> 6 == 1 ? 4 : 7;
    } else
        v = R(size);
    if (code >> 6 == 1) {
        t = v & 1u << (code >> 3 & 7);
        f = (f & C) | H | (t ? t & S : Z | P) | (v & XY);
        NEXT();
    }
    if (code < 64) {
        REG(FREG) = (uint8_t)f;
        v = rotate(c, code >> 3, (uint8_t)v);
        f = REG(FREG) | plain[v];
    } else if (code < 128 + 64)
        v &= ~(1u << (code >> 3 & 7));
    else
        v |= 1u << (code >> 3 & 7);
    if (size == 6)
        goto store;
    if (size == 7)
        a = v;
    else
        R(size) = (uint8_t)v;
    NEXT();

extended:
    code = *p;
    switch (code) {
    case 0x42: case 0x52: case 0x62: case 0x72: /* SBC HL */
    case 0x4a: case 0x5a: case 0x6a: case 0x7a: /* ADC HL */
        p++;
        steps++;
        v = (code & 0x30) == 0x30 ? c->sp : c->pair[code >> 4 & 3];
        REG(FREG) = (uint8_t)f;
        c->pair[2] = add16(c, c->pair[2], v, !(code & 8), true);
        f = REG(FREG);
        END(15);
    case 0x43: case 0x53: case 0x63: /* LD (nn),rr */
        if (p + 1 >= limit)
            goto slow;
        p++;
        steps++;
        addr = WORD();
        t = c->pair[code >> 4 & 3];
        left -= 20;
        goto store_16;
    case 0x4b: case 0x5b: case 0x6b: /* LD rr,(nn) */
        if (p + 1 >= limit)
            goto slow;
        p++;
        steps++;
        addr = WORD();
        size = code >> 4 & 3;
        left -= 20;
        goto load_16;
    case 0x44:
        p++;
        steps++;
        v = a;
        a = 0;
        left -= 8;
        goto sub;
    case 0xa0: case 0xa8: case 0xb0: case 0xb8: { /* LDI, LDD, LDIR, LDDR */
        if (HERE() >= 0xc000) /* it may write over itself */
            goto slow;
        unsigned hl = c->pair[2], de = c->pair[1], bc = c->pair[0];
        unsigned by = code & 8 ? 0xffff : 1;
        p++;
        steps--;
        do {
            READ(v, hl);
            WRITE(de, v);
            hl = (hl + by) & 0xffff;
            de = (de + by) & 0xffff;
            bc = (bc - 1) & 0xffff;
            steps += 2;
            left -= bc && (code & 16) ? 21 : 16;
        } while ((code & 16) && bc && left > 0 && limit);
        c->pair[2] = (uint16_t)hl;
        c->pair[1] = (uint16_t)de;
        c->pair[0] = (uint16_t)bc;
        v += a;
        f = (f & (S | Z | C)) | (bc ? P : 0) | (v & F3) | (v & 2) << 4;
        if ((code & 16) && bc)
            p -= 2;
        NEXT();
    }
    case 0xa3: case 0xb3: { /* OUTI, OTIR to a port that only takes data */
        unsigned hl = c->pair[2], b = R(BREG), port = R(CREG);
        if (port < 64 || (port & 0xc1) == 0x81)
            goto slow;
        p++;
        steps--;
        do {
            READ(v, hl);
            sms_out(s, (uint8_t)port, (uint8_t)v);
            hl = (hl + 1) & 0xffff;
            b = (b - 1) & 255;
            steps += 2;
            left -= b && (code & 16) ? 21 : 16;
        } while ((code & 16) && b && left > 0);
        c->pair[2] = (uint16_t)hl;
        R(BREG) = (uint8_t)b;
        t = v + (hl & 255);
        f = (plain[b] & (S | Z | XY)) | (v & 128 ? N : 0) | (t > 255 ? H | C : 0) |
            (plain[(t & 7) ^ b] & P);
        if ((code & 16) && b)
            p -= 2;
        NEXT();
    }
    default:
        goto slow;
    }

index_x: size = 4; goto indexed;
index_y: size = 5;
indexed: /* The prefix is four cycles of its own, the clock may stop after it. */
    left -= 4;
    if (left <= 0 || p >= limit) {
        c->prefix = (uint8_t)(size - 3);
        if (left <= 0)
            goto leave;
        goto step;
    }
    code = *p;
    if (((code & 0xc7) == 0x46 || (code & 0xc7) == 0x86 || (code & 0xf8) == 0x70) && code != 0x76) {
        addr = (c->pair[size] + (unsigned)(int8_t)p[1]) & 0xffff;
        p += 2;
        steps++;
        left -= 15;
        if ((code & 0xf8) == 0x70) {
            v = (code & 7) == 7 ? a : R(code & 7);
            goto store;
        }
        READ(v, addr);
        if (code >= 0x80)
            goto *alu[code >> 3 & 7];
        if (code == 0x7e)
            a = v;
        else
            R(code >> 3 & 7) = (uint8_t)v;
        NEXT();
    }
    switch (code) {
    case 0x34: case 0x35: /* INC, DEC (IX+d) */
        addr = (c->pair[size] + (unsigned)(int8_t)p[1]) & 0xffff;
        p += 2;
        steps++;
        left -= 19;
        READ(v, addr);
        v = (code & 1 ? v - 1 : v + 1) & 255;
        f = (f & C) | (code & 1 ? down : up)[v];
        goto store;
    case 0x36: /* LD (IX+d),n */
        if (p + 1 >= limit)
            break;
        addr = (c->pair[size] + (unsigned)(int8_t)p[1]) & 0xffff;
        v = p[2];
        p += 3;
        steps++;
        left -= 15;
        goto store;
    case 0xcb: /* BIT, RES, SET (IX+d) */
        if (p + 1 >= limit || p[2] < 64 || (p[2] & 7) != 6)
            break;
        addr = (c->pair[size] + (unsigned)(int8_t)p[1]) & 0xffff;
        code = p[2];
        p += 3;
        steps++;
        READ(v, addr);
        t = 1u << (code >> 3 & 7);
        if (code < 128) {
            f = (f & C) | H | (v & t ? t & S : Z | P) | (addr >> 8 & XY);
            END(16);
        }
        v = code < 192 ? v & ~t : v | t;
        left -= 19;
        goto store;
    case 0x21: p++; steps++; c->pair[size] = (uint16_t)WORD(); END(10);
    case 0x23: p++; steps++; c->pair[size]++; END(6);
    case 0x2b: p++; steps++; c->pair[size]--; END(6);
    case 0xe1: p++; steps++; left -= 10; goto pop_size;
    case 0xe5: p++; steps++; left -= 11; t = c->pair[size]; goto push_t;
    case 0xe9: steps++; left -= 4; pc = c->pair[size]; goto jumped;
    case 0x09: case 0x19: case 0x29: case 0x39:
        p++;
        steps++;
        v = code == 0x39 ? c->sp : code == 0x29 ? c->pair[size] : c->pair[code >> 4];
        REG(FREG) = (uint8_t)f;
        c->pair[size] = add16(c, c->pair[size], v, false, false);
        f = REG(FREG);
        END(11);
    }
    c->prefix = (uint8_t)(size - 3);
    goto step;
}

/* Runs until the clock of the line reaches to. */
void sms_run(sms_t *s, unsigned to)
{
    sms_cpu_t *c = &s->cpu;
    while (s->cycles < to && !s->error) {
        bool irq = (s->hint && (s->vr[0] & 16)) || ((s->status & 128) && (s->vr[1] & 32));
        if (irq && !s->irq)
            s->wait = 12;
        s->irq = irq;
        /* One at a time while an interrupt is near. */
        if (c->nmi || c->prefix || s->wait || (irq && c->iff)) {
            if (s->polls) /* this step may read the status and leave the loop */
                s->idle = s->polls = 0;
            unsigned clocks = sms_step(s, irq && !s->wait);
            s->cycles += clocks;
            s->wait = s->wait > clocks ? s->wait - clocks : 0;
        } else if (c->halt) {
            unsigned steps = (to - s->cycles + 3) / 4;
            c->r = (uint8_t)((c->r & 128) | ((c->r + steps) & 127));
            s->cycles += steps * 4;
        } else
            fast(s, to);
    }
}
