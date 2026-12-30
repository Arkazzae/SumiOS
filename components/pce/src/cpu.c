/* HuC6280, ported from the SolOS PC Engine core. Cycle counts exclude
 * wait states on the video bus. Block transfers yield between bytes.
 *
 * pce_run() has the instructions that games use most, for programs and data in plain memory, and
 * keeps the registers in variables. Anything else goes through one(), which knows every
 * instruction and reads and writes byte by byte through pce_read() and pce_write(). */
#include "internal.h"
enum { C = 1, Z = 2, I = 4, D = 8, B = 16, T = 32, V = 64, N = 128 };
enum { LONGEST = 7 }; /* Bytes in an instruction, a block transfer. */
static uint8_t fetch(pce_t *p)
{
    return pce_read(p, p->cpu.pc++);
}
static uint16_t next(pce_t *p)
{
    unsigned v = fetch(p);
    return v | (fetch(p) << 8);
}
static uint16_t word(pce_t *p, uint16_t a)
{
    unsigned v = pce_read(p, a);
    return v | (pce_read(p, a + 1) << 8);
}
static unsigned zp(uint8_t v)
{
    return 0x2000 | v;
}
static void push(pce_t *p, uint8_t v)
{
    pce_write(p, 0x2100 | p->cpu.s--, v);
}
static uint8_t pull(pce_t *p)
{
    return pce_read(p, 0x2100 | ++p->cpu.s);
}
static void call(pce_t *p, uint16_t addr)
{
    push(p, addr >> 8);
    push(p, addr);
}
static unsigned interrupt(pce_t *p, unsigned vector)
{
    pce_cpu_t *c = &p->cpu;
    call(p, c->pc);
    push(p, c->p | (vector == 0xfff6 ? B : 0));
    c->p = (c->p & ~(D | T)) | I;
    c->masked = true;
    c->pc = word(p, vector);
    return 8;
}
static uint8_t nz(pce_cpu_t *c, uint8_t v)
{
    c->p = (c->p & ~(N | Z)) | (v & N) | (v ? 0 : Z);
    return v;
}
static void compare(pce_cpu_t *c, uint8_t a, uint8_t b)
{
    c->p = (c->p & ~C) | (a >= b);
    nz(c, a - b);
}
static uint8_t add(pce_cpu_t *c, uint8_t a, uint8_t b, bool sub)
{
    unsigned carry = c->p & C;
    int sum = a + (sub ? 255 - b : b) + carry;
    if (c->p & D) {
        int low = (a & 15) + (sub ? -(b & 15) - 1 : b & 15) + (int)carry;
        int high = (a >> 4) + (sub ? -(b >> 4) : b >> 4);
        if (sub) {
            if (low < 0) {
                low -= 6;
                high--;
            }
            if (high < 0)
                high -= 6;
        } else {
            if (low > 9)
                low += 6;
            if (low > 15)
                high++;
            if (high > 9)
                high += 6;
        }
        c->p = (c->p & ~C) | (sub ? high >= 0 : high > 15);
        return nz(c, (low & 15) + high * 16);
    }
    c->p = (c->p & ~(C | V)) | (sum >> 8) | (((a ^ sum) & (a ^ b ^ (sub ? 0 : 255)) & 128) >> 1);
    return nz(c, sum);
}
static void test(pce_cpu_t *c, unsigned v, unsigned mask)
{
    c->p = (c->p & ~(N | V | Z)) | (v & (N | V)) | ((v & mask) ? 0 : Z);
}
static unsigned branch(pce_t *p, bool yes)
{
    int8_t delta = fetch(p);
    if (yes)
        p->cpu.pc += delta;
    return yes ? 4 : 2;
}
/* The eight accumulator families share their addressing modes. */
static unsigned alu(pce_t *p, unsigned op, bool transfer)
{
    pce_cpu_t *c = &p->cpu;
    unsigned kind = op >> 5, time = 0;
    uint16_t addr = 0;
    uint8_t v = 0;
    switch (op & 31) {
    case 1:
    case 17:
    case 18: {
        uint8_t a = fetch(p) + ((op & 31) == 1 ? c->x : 0);
        addr = pce_read(p, zp(a));
        addr |= pce_read(p, zp(a + 1)) << 8;
        if ((op & 31) == 17)
            addr += c->y;
        time = 7;
        break;
    }
    case 5:
    case 21:
        addr = zp(fetch(p) + (op & 16 ? c->x : 0));
        time = 4;
        break;
    case 9:
        v = fetch(p);
        time = 2;
        break;
    default:
        addr = next(p);
        if (op & 16)
            addr += (op & 4) ? c->x : c->y;
        time = 5;
        break;
    }
    if (kind == 4) {
        pce_write(p, addr, c->a);
        return time;
    }
    if (time != 2)
        v = pce_read(p, addr);
    if (kind == 6) {
        compare(c, c->a, v);
        return time;
    }
    transfer = transfer && kind <= 3;
    uint8_t a = transfer ? pce_read(p, zp(c->x)) : c->a;
    switch (kind) {
    case 0:
        a |= v;
        break;
    case 1:
        a &= v;
        break;
    case 2:
        a ^= v;
        break;
    case 5:
        a = v;
        break;
    default:
        a = add(c, a, v, kind == 7);
        time += !!(c->p & D);
        break;
    }
    nz(c, a);
    if (transfer) {
        pce_write(p, zp(c->x), a);
        time += 3;
    } else
        c->a = a;
    return time;
}
static uint8_t shift(pce_cpu_t *c, unsigned kind, unsigned v)
{
    if (kind >= 6)
        return nz(c, v + (kind == 6 ? -1 : 1));
    unsigned bit = kind & 1 ? c->p & C : 0;
    c->p = (c->p & ~C) | (kind < 2 ? v >> 7 : v & 1);
    return nz(c, kind < 2 ? (v << 1) | bit : (v >> 1) | (bit << 7));
}
/* One instruction, whatever it is. Takes no interrupts. */
static unsigned one(pce_t *p)
{
    pce_cpu_t *c = &p->cpu;
    c->masked = c->p & I;
    bool t = c->p & T;
    c->p &= ~T;
    unsigned op = fetch(p), group = op >> 5;
    uint16_t a;
    uint8_t v;
    if (((op & 3) == 1 && op != 0x89) || (op & 31) == 18)
        return alu(p, op, t);
    if ((op & 7) == 7) {
        a = zp(fetch(p));
        v = pce_read(p, a);
        unsigned bit = 1 << ((op >> 4) & 7);
        if (op & 8)
            return 4 + branch(p, !!(v & bit) == !!(op & 128));
        pce_write(p, a, op & 128 ? v | bit : v & ~bit);
        return 7;
    }
    if ((op & 31) == 16) {
        static const uint8_t flags[] = {N, V, C, Z};
        return branch(p, !!(c->p & flags[group >> 1]) == !!(group & 1));
    }
    if ((op & 7) == 6 && (group < 4 || group >= 6)) {
        a = op & 8 ? next(p) : zp(fetch(p));
        if (op & 16)
            a = op & 8 ? a + c->x : zp(a + c->x);
        pce_write(p, a, shift(c, group, pce_read(p, a)));
        return op & 8 ? 7 : 6;
    }
    switch (op) {
    case 0x00:
        c->pc++;
        return interrupt(p, 0xfff6);
    case 0x02:
        v = c->x;
        c->x = c->y;
        c->y = v;
        return 3;
    case 0x22:
        v = c->x;
        c->x = c->a;
        c->a = v;
        return 3;
    case 0x42:
        v = c->y;
        c->y = c->a;
        c->a = v;
        return 3;
    case 0x03:
    case 0x13:
    case 0x23:
        v = fetch(p);
        pce_video_write(p, op == 3 ? 0 : op == 19 ? 2 : 3, v);
        return 5;
    case 0x04:
    case 0x0c:
    case 0x14:
    case 0x1c:
        a = op & 8 ? next(p) : zp(fetch(p));
        v = pce_read(p, a);
        test(c, v, c->a);
        pce_write(p, a, op & 16 ? v & ~c->a : v | c->a);
        return op & 8 ? 7 : 6;
    case 0x08:
        push(p, c->p | B);
        return 3;
    case 0x48:
        push(p, c->a);
        return 3;
    case 0x5a:
        push(p, c->y);
        return 3;
    case 0xda:
        push(p, c->x);
        return 3;
    case 0x28:
        c->p = pull(p) & ~B;
        return 4;
    case 0x68:
        c->a = nz(c, pull(p));
        return 4;
    case 0x7a:
        c->y = nz(c, pull(p));
        return 4;
    case 0xfa:
        c->x = nz(c, pull(p));
        return 4;
    case 0x0a:
    case 0x2a:
    case 0x4a:
    case 0x6a:
        c->a = shift(c, group, c->a);
        break;
    case 0x18:
        c->p &= ~C;
        break;
    case 0x38:
        c->p |= C;
        break;
    case 0x58:
        c->p &= ~I;
        break;
    case 0x78:
        c->p |= I;
        break;
    case 0xb8:
        c->p &= ~V;
        break;
    case 0xf4:
        c->p |= T;
        break;
    case 0xd8:
        c->p &= ~D;
        break;
    case 0xf8:
        c->p |= D;
        break;
    case 0x1a:
        c->a = nz(c, c->a + 1);
        break;
    case 0x3a:
        c->a = nz(c, c->a - 1);
        break;
    case 0x20:
        a = next(p);
        call(p, c->pc - 1);
        c->pc = a;
        return 7;
    case 0x24:
    case 0x2c:
    case 0x34:
    case 0x3c:
        a = op & 8 ? next(p) : zp(fetch(p));
        if (op & 16)
            a = op & 8 ? a + c->x : zp(a + c->x);
        test(c, pce_read(p, a), c->a);
        return op & 8 ? 5 : 4;
    case 0x89:
        test(c, fetch(p), c->a);
        break;
    case 0x40:
    case 0x60:
        if (op == 64) {
            c->p = pull(p) & ~B;
            c->masked = c->p & I;
        }
        a = pull(p);
        a |= pull(p) << 8;
        c->pc = a + (op == 96);
        return 7;
    case 0x43:
    case 0x53:
        v = fetch(p);
        if (v && op == 0x43)
            c->a = 0;
        for (unsigned i = 0; i < 8; i++)
            if (v & (1 << i)) {
                if (op == 0x43)
                    c->a |= c->mpr[i];
                else if (c->mpr[i] != c->a)
                    pce_map(p, i, c->a);
            }
        return op == 0x43 ? 4 : 5;
    case 0x44:
        v = fetch(p);
        call(p, c->pc - 1);
        c->pc += (int8_t)v;
        return 8;
    case 0x4c:
        c->pc = next(p);
        return 4;
    case 0x6c:
    case 0x7c:
        a = next(p);
        c->pc = word(p, a + (op & 16 ? c->x : 0));
        return 7;
    case 0x54:
    case 0xd4:
        c->speed = op & 128 ? 3 : 12;
        return 3;
    case 0x62:
        c->a = 0;
        break;
    case 0x82:
        c->x = 0;
        break;
    case 0xc2:
        c->y = 0;
        break;
    case 0x73:
    case 0xc3:
    case 0xd3:
    case 0xe3:
    case 0xf3:
        push(p, c->y);
        push(p, c->a);
        push(p, c->x);
        c->src = next(p);
        c->dst = next(p);
        c->count = next(p);
        c->toggle = false;
        c->block = op;
        return 17;
    case 0x80:
        return branch(p, true);
    case 0x83:
    case 0x93:
    case 0xa3:
    case 0xb3:
        v = fetch(p);
        a = op & 16 ? next(p) : zp(fetch(p));
        if (op & 32)
            a = op & 16 ? a + c->x : zp(a + c->x);
        test(c, pce_read(p, a), v);
        return op & 16 ? 8 : 7;
    case 0x88:
        c->y = nz(c, c->y - 1);
        break;
    case 0x8a:
        c->a = nz(c, c->x);
        break;
    case 0x98:
        c->a = nz(c, c->y);
        break;
    case 0x9a:
        c->s = c->x;
        break;
    case 0xa0:
        c->y = nz(c, fetch(p));
        break;
    case 0xa2:
        c->x = nz(c, fetch(p));
        break;
    case 0xa8:
        c->y = nz(c, c->a);
        break;
    case 0xaa:
        c->x = nz(c, c->a);
        break;
    case 0xba:
        c->x = nz(c, c->s);
        break;
    case 0xc0:
    case 0xe0:
        compare(c, op == 192 ? c->y : c->x, fetch(p));
        break;
    case 0xc8:
        c->y = nz(c, c->y + 1);
        break;
    case 0xca:
        c->x = nz(c, c->x - 1);
        break;
    case 0xe8:
        c->x = nz(c, c->x + 1);
        break;
    case 0x64:
    case 0x74:
    case 0x9c:
    case 0x9e:
        a = op & 8 ? next(p) + (op == 0x9e ? c->x : 0u) : zp(fetch(p) + (op & 16 ? c->x : 0));
        pce_write(p, a, 0);
        return op & 8 ? 5 : 4;
    case 0x84:
    case 0x86:
    case 0x8c:
    case 0x8e:
    case 0x94:
    case 0x96:
    case 0xa4:
    case 0xa6:
    case 0xac:
    case 0xae:
    case 0xb4:
    case 0xb6:
    case 0xbc:
    case 0xbe:
    case 0xc4:
    case 0xcc:
    case 0xe4:
    case 0xec: {
        uint8_t *reg = (op & 2) || group == 7 ? &c->x : &c->y;
        unsigned offset = op & 16 ? (op & 2 ? c->y : c->x) : 0;
        a = op & 8 ? next(p) + offset : zp(fetch(p) + offset);
        if (group == 4)
            pce_write(p, a, *reg);
        else if (group == 5)
            *reg = nz(c, pce_read(p, a));
        else
            compare(c, *reg, pce_read(p, a));
        return op & 8 ? 5 : 4;
    }
    default:
        break;
    }
    return 2;
}
/* The two transfers that games use for whole tables, as far as they need no care: from memory to
 * memory, and words from memory to the data port of the video memory. The last byte, which ends
 * the transfer, is never among them. */
static int many(pce_t *p, int left)
{
    pce_cpu_t *c = &p->cpu;
    const uint8_t *in = p->in[c->src >> 13];
    uint8_t *out = p->out[c->dst >> 13];
    unsigned src = c->src, n = c->count - 1u, page = 8192 - (src & 8191);
    if (!in)
        return 0;
    if (n > page)
        n = page;
    if (c->block == 0x73 && out) {
        unsigned time = (left + 5) / 6;
        page = 8192 - (c->dst & 8191);
        n = n > page ? page : n;
        n = n > time ? time : n;
        const uint8_t *from = in + src;
        uint8_t *to = out + c->dst;
        for (unsigned i = 0; i < n; i++)
            to[i] = from[i];
        c->toggle ^= n & 1;
        c->src += n;
        c->dst += n;
        c->count -= n;
        return n * 6;
    }
    if (c->block == 0xe3 && !c->toggle && p->index == 2 && (c->dst & 0x1c03) == 2 &&
        c->mpr[c->dst >> 13] == 255) {
        int each = c->speed == 3 ? 7 : 6;
        unsigned words = (left + each - 1) / each / 2;
        words = words > n / 2 ? n / 2 : words;
        pce_video_words(p, in + src, words);
        c->src += words * 2;
        c->count -= words * 2;
        return words * 2 * each;
    }
    return 0;
}
/* Bytes of a block transfer until `left` cycles have passed. Gives the cycles it took. A byte from
 * or to hardware that may change what happens next goes alone. */
static unsigned blocks(pce_t *p, int left)
{
    pce_cpu_t *c = &p->cpu;
    int spent = 0;
    bool more = true, tried = false;
    while (more && spent < left) {
        if (!tried && !c->toggle) {
            tried = true;
            spent += many(p, left - spent);
            if (spent >= left)
                break;
        }
        const uint8_t *in = p->in[c->src >> 13];
        uint8_t *out = p->out[c->dst >> 13];
        if (!in && spent)
            break;
        unsigned v = in ? in[c->src] : pce_read(p, c->src);
        int wait = 0;
        if (out)
            out[c->dst] = v;
        else if ((wait = pce_place(p, c->dst, v)) < 0) {
            if (spent)
                break;
            pce_write(p, c->dst, v);
            wait = 0;
            more = false;
        }
        spent += 6 + (wait >> 8) + p->wait;
        p->wait = 0;
        int inc = c->toggle ? -1 : 1;
        c->src += c->block == 0xc3 ? -1 : c->block == 0xf3 ? inc : 1;
        c->dst += c->block == 0xc3 ? -1 : c->block == 0xe3 ? inc : c->block == 0xd3 ? 0 : 1;
        c->toggle = !c->toggle;
        if (--c->count == 0) {
            c->block = 0;
            c->x = pull(p);
            c->a = pull(p);
            c->y = pull(p);
            more = false;
        }
    }
    return spent;
}
/* Time that has passed for the transfer and the timer. */
static void tick(pce_t *p, unsigned clocks)
{
    p->cycles += clocks;
    if (p->dma) {
        if (clocks >= p->dma) {
            pce_finish_dma(p);
            p->cpu.loop = NULL;
        } else
            p->dma -= clocks;
    }
    if (p->enabled) {
        p->elapsed += clocks;
        if (p->elapsed >= 3072) {
            p->elapsed -= 3072;
            p->cpu.loop = NULL;
            if (!p->timer) {
                p->timer = p->reload;
                p->fired = true;
            } else
                p->timer--;
        }
    }
}
/* Clocks to the next thing that happens without the program. */
static unsigned ahead(const pce_t *p, unsigned to)
{
    unsigned n = to - p->cycles;
    if (p->dma && p->dma < n)
        n = p->dma;
    if (p->enabled && 3072 - p->elapsed < n)
        n = 3072 - p->elapsed;
    return n;
}
static bool locate(pce_t *p)
{
    pce_cpu_t *c = &p->cpu;
    unsigned w = c->pc >> 13;
    if ((c->pc & 8191) > 8192 - LONGEST || (!p->in[w] && !pce_ask(p, w)))
        return false;
    c->base = p->in[w];
    c->at = c->base + c->pc;
    c->start = c->base + w * 8192;
    c->end = c->start + 8192 - LONGEST + 1;
    return true;
}
/* Everything between the instructions of pce_run(): what happens in the machine, interrupts and
 * instructions it does not have, the first of them now if `now`. Gives the cycles pce_run() may
 * go on for, or 0 at the end. `c->left` is what was left of them, after `clocks`. */
static int attend(pce_t *p, unsigned to, unsigned clocks, bool now)
{
    pce_cpu_t *c = &p->cpu;
    tick(p, clocks);
    while (p->cycles < to && !p->error) {
        unsigned cycles, speed = c->speed;
        unsigned irq = pending(p) & ~p->mask;
        if (c->block)
            cycles = blocks(p, (ahead(p, to) + speed - 1) / speed);
        else if (!now && irq && !c->masked)
            cycles = interrupt(p, irq & 4 ? 0xfffa : 0xfff8);
        else if (!now && !(c->p & T) && (!irq || c->p & I) && locate(p)) {
            c->masked = c->p & I;
            int left = (ahead(p, to) + speed - 1) / speed;
            if (c->loop)
                c->loop_left += left - c->left;
            c->left = left;
            return left;
        } else
            cycles = one(p);
        now = false;
        c->loop = NULL;
        cycles += p->wait;
        p->wait = 0;
        tick(p, cycles * speed);
    }
    return 0;
}
/* What the flags N and Z come from: Z is no bit in the low byte, N is bit 7 or 15. */
static unsigned pack(unsigned flags, unsigned carry, unsigned over, unsigned nz)
{
    return flags | carry | ((over >> 1) & V) | (nz & 255 ? 0 : Z) | ((nz | nz >> 8) & N);
}
#define ZERO(n)  (0x2000 | ((n) & 255))
#define WORD     (at[1] | at[2] << 8)
#define FAR(n)   ((WORD + (n)) & 0xffff)
/* The memory behind an address, or on to one() if there is none. */
#define SEE(addr)                                                                                  \
    do {                                                                                           \
        ea = (addr);                                                                               \
        in = p->in[ea >> 13];                                                                      \
        if (!in)                                                                                   \
            goto other;                                                                            \
    } while (0)
#define GET(addr)                                                                                  \
    do {                                                                                           \
        SEE(addr);                                                                                 \
        v = in[ea];                                                                                \
    } while (0)
/* An address in page zero. */
#define POINTER(n)                                                                                 \
    do {                                                                                           \
        unsigned n_ = (n);                                                                         \
        in = p->in[1];                                                                             \
        if (!in)                                                                                   \
            goto other;                                                                            \
        ea = in[ZERO(n_)] | in[ZERO(n_ + 1)] << 8;                                                 \
    } while (0)
#define PUSH(value)                                                                                \
    do {                                                                                           \
        out = p->out[1];                                                                           \
        if (!out)                                                                                  \
            goto other;                                                                            \
        out[0x2100 | s] = (value);                                                                 \
        s = (s - 1) & 255;                                                                         \
        c->loop = NULL;                                                                            \
    } while (0)
#define PULL(value)                                                                                \
    do {                                                                                           \
        in = p->in[1];                                                                             \
        if (!in)                                                                                   \
            goto other;                                                                            \
        s = (s + 1) & 255;                                                                         \
        value = in[0x2100 | s];                                                                    \
    } while (0)
#define END(length, cycles)                                                                        \
    {                                                                                              \
        at += (length);                                                                            \
        time = (cycles);                                                                           \
        goto next;                                                                                 \
    }
#define STORE(value, length, cycles)                                                               \
    {                                                                                              \
        v = (value);                                                                               \
        size = (length);                                                                           \
        time = (cycles);                                                                           \
        goto store;                                                                                \
    }
#define BRANCH(yes)                                                                                \
    {                                                                                              \
        if (yes)                                                                                   \
            goto taken;                                                                            \
        END(2, 2);                                                                                 \
    }
/* An addressing mode of the accumulator's instructions: loads and stores have their own code, the
 * others share it. */
#define EACH(low, ADDRESS, length, cycles)                                                         \
    case 0xa0 | low:                                                                               \
        ADDRESS;                                                                                   \
        in = p->in[ea >> 13];                                                                      \
        size = length;                                                                             \
        time = cycles;                                                                             \
        if (!in)                                                                                   \
            goto glance;                                                                           \
        nz = a = in[ea];                                                                           \
        at += length;                                                                              \
        goto next;                                                                                 \
    case 0x80 | low:                                                                               \
        ADDRESS;                                                                                   \
        STORE(a, length, cycles);                                                                  \
    case low:                                                                                      \
    case 0x20 | low:                                                                               \
    case 0x40 | low:                                                                               \
    case 0x60 | low:                                                                               \
    case 0xc0 | low:                                                                               \
    case 0xe0 | low:                                                                               \
        ADDRESS;                                                                                   \
        size = length;                                                                             \
        time = cycles;                                                                             \
        goto alu;

void pce_run(pce_t *p, unsigned to)
{
    pce_cpu_t *c = &p->cpu;
    if (p->cycles >= to || p->error)
        return;
    int budget = attend(p, to, 0, false), left;
    const uint8_t *at, *in;
    uint8_t *out;
    unsigned a, x, y, s, nz, carry, over, flags, ea, v, size, time, op;
resume:
    if (!budget)
        return;
    left = budget;
    at = c->at;
    a = c->a;
    x = c->x;
    y = c->y;
    s = c->s;
    flags = c->p & (D | I);
    carry = c->p & C;
    over = c->p << 1;
    nz = (c->p & N) << 8 | !(c->p & Z);
    for (;;) {
        op = *at;
        switch (op) {
            EACH(0x01, POINTER(at[1] + x), 2, 7)
            EACH(0x05, ea = ZERO(at[1]), 2, 4)
            EACH(0x0d, ea = WORD, 3, 5)
            EACH(0x11, POINTER(at[1]); ea = (ea + y) & 0xffff, 2, 7)
            EACH(0x12, POINTER(at[1]), 2, 7)
            EACH(0x15, ea = ZERO(at[1] + x), 2, 4)
            EACH(0x19, ea = FAR(y), 3, 5)
            EACH(0x1d, ea = FAR(x), 3, 5)
        case 0xa9:
            nz = a = at[1];
            END(2, 2);
        case 0x09:
        case 0x29:
        case 0x49:
        case 0x69:
        case 0xc9:
        case 0xe9:
            v = at[1];
            size = time = 2;
            goto apply;
        case 0x10:
            BRANCH(!(nz & 0x8080));
        case 0x30:
            BRANCH(nz & 0x8080);
        case 0x50:
            BRANCH(!(over & 128));
        case 0x70:
            BRANCH(over & 128);
        case 0x90:
            BRANCH(!carry);
        case 0xb0:
            BRANCH(carry);
        case 0xd0:
            BRANCH(nz & 255);
        case 0xf0:
            BRANCH(!(nz & 255));
        case 0x80:
            goto taken;
        case 0x0f:
        case 0x1f:
        case 0x2f:
        case 0x3f:
        case 0x4f:
        case 0x5f:
        case 0x6f:
        case 0x7f:
        case 0x8f:
        case 0x9f:
        case 0xaf:
        case 0xbf:
        case 0xcf:
        case 0xdf:
        case 0xef:
        case 0xff:
            GET(ZERO(at[1]));
            if (((v >> ((op >> 4) & 7)) ^ (op >> 7) ^ 1) & 1) {
                time = 8;
                ea = at - c->base + 3 + (int8_t)at[2];
                goto jump;
            }
            END(3, 6);
        case 0x07:
        case 0x17:
        case 0x27:
        case 0x37:
        case 0x47:
        case 0x57:
        case 0x67:
        case 0x77:
            GET(ZERO(at[1]));
            STORE(v & ~(1u << (op >> 4)), 2, 7);
        case 0x87:
        case 0x97:
        case 0xa7:
        case 0xb7:
        case 0xc7:
        case 0xd7:
        case 0xe7:
        case 0xf7:
            GET(ZERO(at[1]));
            STORE(v | 1u << ((op >> 4) & 7), 2, 7);
        case 0x06:
        case 0x26:
        case 0x46:
        case 0x66:
        case 0xc6:
        case 0xe6:
            GET(ZERO(at[1]));
            size = 2;
            time = 6;
            goto change;
        case 0x16:
        case 0x36:
        case 0x56:
        case 0x76:
        case 0xd6:
        case 0xf6:
            GET(ZERO(at[1] + x));
            size = 2;
            time = 6;
            goto change;
        case 0x0e:
        case 0x2e:
        case 0x4e:
        case 0x6e:
        case 0xce:
        case 0xee:
            GET(WORD);
            size = 3;
            time = 7;
            goto change;
        case 0x1e:
        case 0x3e:
        case 0x5e:
        case 0x7e:
        case 0xde:
        case 0xfe:
            GET(FAR(x));
            size = 3;
            time = 7;
        change:
            /* Memory that cannot be just stored to: nothing has changed so far. */
            if (!p->out[ea >> 13])
                goto other;
            switch (op >> 5) {
            case 0:
                carry = v >> 7;
                v = (v << 1) & 255;
                break;
            case 1:
                v = v << 1 | carry;
                carry = v >> 8;
                v &= 255;
                break;
            case 2:
                carry = v & 1;
                v >>= 1;
                break;
            case 3:
                v |= carry << 8;
                carry = v & 1;
                v >>= 1;
                break;
            case 6:
                v = (v - 1) & 255;
                break;
            default:
                v = (v + 1) & 255;
                break;
            }
            nz = v;
            goto store;
        case 0x0a:
            carry = a >> 7;
            nz = a = (a << 1) & 255;
            END(1, 2);
        case 0x2a:
            a = a << 1 | carry;
            carry = a >> 8;
            nz = a &= 255;
            END(1, 2);
        case 0x4a:
            carry = a & 1;
            nz = a >>= 1;
            END(1, 2);
        case 0x6a:
            a |= carry << 8;
            carry = a & 1;
            nz = a >>= 1;
            END(1, 2);
        case 0x04:
        case 0x14:
            GET(ZERO(at[1]));
            size = 2;
            time = 6;
            goto bits;
        case 0x0c:
        case 0x1c:
            GET(WORD);
            size = 3;
            time = 7;
        bits:
            if (!p->out[ea >> 13])
                goto other;
            nz = v << 8 | (v & a);
            over = v << 1;
            v = op & 16 ? v & ~a : v | a;
            goto store;
        case 0x24:
            GET(ZERO(at[1]));
            size = 2;
            time = 4;
            goto test;
        case 0x34:
            GET(ZERO(at[1] + x));
            size = 2;
            time = 4;
            goto test;
        case 0x2c:
            ea = WORD;
            goto bit;
        case 0x3c:
            ea = FAR(x);
        bit:
            size = 3;
            time = 5;
            in = p->in[ea >> 13];
            if (!in)
                goto glance;
            v = in[ea];
        test:
            nz = v << 8 | (v & a);
            over = v << 1;
            at += size;
            goto next;
        case 0x89:
            v = at[1];
            size = time = 2;
            goto test;
        case 0x83:
            ea = ZERO(at[2]);
            size = 3;
            time = 7;
            goto mask;
        case 0xa3:
            ea = ZERO(at[2] + x);
            size = 3;
            time = 7;
            goto mask;
        case 0x93:
            ea = at[2] | at[3] << 8;
            size = 4;
            time = 8;
            goto mask;
        case 0xb3:
            ea = ((at[2] | at[3] << 8) + x) & 0xffff;
            size = 4;
            time = 8;
        mask:
            in = p->in[ea >> 13];
            if (!in)
                goto glance;
            v = in[ea];
        masked:
            nz = v << 8 | (v & at[1]);
            over = v << 1;
            at += size;
            goto next;
        case 0xa2:
            nz = x = at[1];
            END(2, 2);
        case 0xa0:
            nz = y = at[1];
            END(2, 2);
        case 0xa6:
            GET(ZERO(at[1]));
            nz = x = v;
            END(2, 4);
        case 0xb6:
            GET(ZERO(at[1] + y));
            nz = x = v;
            END(2, 4);
        case 0xae:
            GET(WORD);
            nz = x = v;
            END(3, 5);
        case 0xbe:
            GET(FAR(y));
            nz = x = v;
            END(3, 5);
        case 0xa4:
            GET(ZERO(at[1]));
            nz = y = v;
            END(2, 4);
        case 0xb4:
            GET(ZERO(at[1] + x));
            nz = y = v;
            END(2, 4);
        case 0xac:
            GET(WORD);
            nz = y = v;
            END(3, 5);
        case 0xbc:
            GET(FAR(x));
            nz = y = v;
            END(3, 5);
        case 0x86:
            ea = ZERO(at[1]);
            STORE(x, 2, 4);
        case 0x96:
            ea = ZERO(at[1] + y);
            STORE(x, 2, 4);
        case 0x8e:
            ea = WORD;
            STORE(x, 3, 5);
        case 0x84:
            ea = ZERO(at[1]);
            STORE(y, 2, 4);
        case 0x94:
            ea = ZERO(at[1] + x);
            STORE(y, 2, 4);
        case 0x8c:
            ea = WORD;
            STORE(y, 3, 5);
        case 0x64:
            ea = ZERO(at[1]);
            STORE(0, 2, 4);
        case 0x74:
            ea = ZERO(at[1] + x);
            STORE(0, 2, 4);
        case 0x9c:
            ea = WORD;
            STORE(0, 3, 5);
        case 0x9e:
            ea = FAR(x);
            STORE(0, 3, 5);
        case 0xe0:
            carry = x >= at[1];
            nz = (x - at[1]) & 255;
            END(2, 2);
        case 0xe4:
            GET(ZERO(at[1]));
            carry = x >= v;
            nz = (x - v) & 255;
            END(2, 4);
        case 0xec:
            GET(WORD);
            carry = x >= v;
            nz = (x - v) & 255;
            END(3, 5);
        case 0xc0:
            carry = y >= at[1];
            nz = (y - at[1]) & 255;
            END(2, 2);
        case 0xc4:
            GET(ZERO(at[1]));
            carry = y >= v;
            nz = (y - v) & 255;
            END(2, 4);
        case 0xcc:
            GET(WORD);
            carry = y >= v;
            nz = (y - v) & 255;
            END(3, 5);
        case 0xe8:
            nz = x = (x + 1) & 255;
            END(1, 2);
        case 0xca:
            nz = x = (x - 1) & 255;
            END(1, 2);
        case 0xc8:
            nz = y = (y + 1) & 255;
            END(1, 2);
        case 0x88:
            nz = y = (y - 1) & 255;
            END(1, 2);
        case 0x1a:
            nz = a = (a + 1) & 255;
            END(1, 2);
        case 0x3a:
            nz = a = (a - 1) & 255;
            END(1, 2);
        case 0xaa:
            nz = x = a;
            END(1, 2);
        case 0x8a:
            nz = a = x;
            END(1, 2);
        case 0xa8:
            nz = y = a;
            END(1, 2);
        case 0x98:
            nz = a = y;
            END(1, 2);
        case 0x62:
            a = 0;
            END(1, 2);
        case 0x82:
            x = 0;
            END(1, 2);
        case 0xc2:
            y = 0;
            END(1, 2);
        case 0x02:
            v = x;
            x = y;
            y = v;
            END(1, 3);
        case 0x22:
            v = x;
            x = a;
            a = v;
            END(1, 3);
        case 0x42:
            v = y;
            y = a;
            a = v;
            END(1, 3);
        case 0x18:
            carry = 0;
            END(1, 2);
        case 0x38:
            carry = 1;
            END(1, 2);
        case 0xea:
            END(1, 2);
        case 0x48:
            PUSH(a);
            END(1, 3);
        case 0xda:
            PUSH(x);
            END(1, 3);
        case 0x5a:
            PUSH(y);
            END(1, 3);
        case 0x68:
            PULL(a);
            nz = a;
            END(1, 4);
        case 0xfa:
            PULL(x);
            nz = x;
            END(1, 4);
        case 0x7a:
            PULL(y);
            nz = y;
            END(1, 4);
        case 0x20:
            v = at - c->base + 2;
            ea = WORD;
            time = 7;
            goto call;
        case 0x44:
            v = at - c->base + 1;
            ea = v + 1 + (int8_t)at[1];
            time = 8;
        call:
            PUSH((v >> 8) & 255);
            out[0x2100 | s] = v;
            s = (s - 1) & 255;
            goto jump;
        case 0x60:
            PULL(ea);
            s = (s + 1) & 255;
            ea |= in[0x2100 | s] << 8;
            ea = (ea + 1) & 0xffff;
            time = 7;
            goto jump;
        case 0x4c:
            ea = WORD;
            time = 4;
            goto jump;
        case 0x6c:
            SEE(WORD);
            goto vector;
        case 0x7c:
            SEE(FAR(x));
        vector:
            if ((ea & 8191) == 8191)
                goto other;
            ea = in[ea] | in[ea + 1] << 8;
            time = 7;
            goto jump;
        case 0x03:
            p->index = at[1] & 31;
            c->loop = NULL;
            END(2, 5);
        case 0x13:
        case 0x23:
            if (p->index == 18)
                goto other;
            pce_video_write(p, op == 0x13 ? 2 : 3, at[1]);
            c->loop = NULL;
            END(2, 5);

        alu:
            in = p->in[ea >> 13];
            if (!in)
                goto other;
            v = in[ea];
        apply:
            switch (op >> 5) {
            case 0:
                nz = a |= v;
                break;
            case 1:
                nz = a &= v;
                break;
            case 2:
                nz = a ^= v;
                break;
            case 7:
                v ^= 255; /* fall through */
            case 3:
                if (flags & D)
                    goto other;
                ea = a + v + carry;
                over = (a ^ ea) & (v ^ ea);
                carry = ea >> 8;
                nz = a = ea & 255;
                break;
            default:
                carry = a >= v;
                nz = (a - v) & 255;
                break;
            }
            at += size;
            goto next;

        store:
            c->loop = NULL;
            out = p->out[ea >> 13];
            if (out)
                out[ea] = v;
            else {
                int wait = pce_place(p, ea, v);
                if (wait < 0)
                    goto other;
                time += wait >> 8;
            }
            at += size;
            goto next;

        /* The programs that wait read hardware with LDA, BIT and TST. */
        glance: {
            int seen = pce_glance(p, ea);
            if (seen < 0)
                goto other;
            time += seen >> 8;
            v = seen & 255;
            if ((op & 0xcf) == 0x83)
                goto masked;
            if (op < 0x80)
                goto test;
            nz = a = v;
            at += size;
            goto next;
        }

        taken: {
            int by = (int8_t)at[1];
            at += 2 + by;
            time = 4;
            if (by < 0)
                goto around;
            goto next;
        }
        jump: {
            const uint8_t *from = at;
            at = c->base + ea;
            if (at > from)
                goto next;
        }
        /* A jump backwards. A loop that comes here twice with the same registers has waited:
         * nothing it can read changes before `left` is used up, as every write, every read with a
         * consequence and everything in attend() clears `loop`. So leave out all but its last
         * round. Rare flags are compared as they are held, which at worst finds the loop later. */
        around: {
            if (at < c->start) {
                left -= time;
                goto leave;
            }
            unsigned regs = a | x << 8 | y << 16 | s << 24;
            if (at == c->loop && regs == c->loop_regs) {
                unsigned state = nz | p->io << 16 | p->status << 24, more = carry | flags << 8 | over << 16;
                int round = c->loop_left - left, rest = left - time - 1;
                if (state == c->loop_flags && more == c->loop_rest && rest >= round)
                    left -= rest / round * round;
                c->loop_flags = state;
                c->loop_rest = more;
            } else
                c->loop_flags = ~0u;
            c->loop = at;
            c->loop_regs = regs;
            c->loop_left = left;
            goto next;
        }

        default:
            goto other;
        }
    next:
        left -= time;
        if (left <= 0 || at >= c->end)
            goto leave;
    }
other:
    v = true;
    goto save;
leave:
    v = false;
save:
    c->pc = at - c->base;
    c->a = a;
    c->x = x;
    c->y = y;
    c->s = s;
    c->p = pack(flags, carry, over, nz);
    c->left = left;
    budget = attend(p, to, (budget - left) * c->speed, v);
    goto resume;
}
