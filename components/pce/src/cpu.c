/* HuC6280, ported from the SolOS PC Engine core. Cycle counts exclude
 * wait states on the video bus. Block transfers yield between bytes. */
#include "internal.h"
enum { C = 1, Z = 2, I = 4, D = 8, B = 16, T = 32, V = 64, N = 128 };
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
static unsigned move(pce_t *p)
{
    pce_cpu_t *c = &p->cpu;
    pce_write(p, c->dst, pce_read(p, c->src));
    int inc = c->toggle ? -1 : 1;
    c->src += c->block == 0xc3 ? -1 : c->block == 0xf3 ? inc : 1;
    c->dst += c->block == 0xc3 ? -1 : c->block == 0xe3 ? inc : c->block == 0xd3 ? 0 : 1;
    c->toggle = !c->toggle;
    if (--c->count == 0) {
        c->block = 0;
        c->x = pull(p);
        c->a = pull(p);
        c->y = pull(p);
    }
    return 6;
}
static uint8_t shift(pce_cpu_t *c, unsigned kind, unsigned v)
{
    if (kind >= 6)
        return nz(c, v + (kind == 6 ? -1 : 1));
    unsigned bit = kind & 1 ? c->p & C : 0;
    c->p = (c->p & ~C) | (kind < 2 ? v >> 7 : v & 1);
    return nz(c, kind < 2 ? (v << 1) | bit : (v >> 1) | (bit << 7));
}
unsigned pce_step(pce_t *p)
{
    pce_cpu_t *c = &p->cpu;
    if (c->block)
        return move(p);
    unsigned irq = pending(p) & ~p->mask;
    if (!c->masked && irq)
        return interrupt(p, irq & 4 ? 0xfffa : 0xfff8);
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
                else
                    c->mpr[i] = c->a;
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
