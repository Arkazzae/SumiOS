/* 65C816 interpreter. Width changes take effect at the next instruction.
 * Timing uses nominal CPU cycles, with a separate charge for DMA. */
#include "internal.h"

// clang-format off
static const uint8_t cost[256] = {
  8,6,8,4,5,3,5,6,3,2,2,4,6,4,6,5,
  2,5,5,7,5,4,6,6,2,4,2,2,6,4,7,5,
  6,6,8,4,3,3,5,6,4,2,2,5,4,4,6,5,
  2,5,5,7,4,4,6,6,2,4,2,2,4,4,7,5,
  7,6,2,4,7,3,5,6,3,2,2,3,3,4,6,5,
  2,5,5,7,7,4,6,6,2,4,3,2,4,4,7,5,
  6,6,6,4,3,3,5,6,4,2,2,6,5,4,6,5,
  2,5,5,7,4,4,6,6,2,4,4,2,6,4,7,5,
  3,6,4,4,3,3,3,6,2,2,2,3,4,4,4,5,
  2,6,5,7,4,4,4,6,2,5,2,2,4,5,5,5,
  2,6,2,4,3,3,3,6,2,2,2,4,4,4,4,5,
  2,5,5,7,4,4,4,6,2,4,2,2,4,4,4,5,
  2,6,3,4,3,3,5,6,2,2,2,3,4,4,6,5,
  2,5,5,7,6,4,6,6,2,4,3,3,6,4,7,5,
  2,6,3,4,3,3,5,6,2,2,2,3,4,4,6,5,
  2,5,5,7,5,4,6,6,2,4,4,2,8,4,7,5,
};
// clang-format on

static unsigned fetch(snes_t *s)
{
    snes_cpu_t *c = &s->cpu;
    return snes_read(s, (c->pb << 16) | c->pc++);
}
static unsigned operand(snes_t *s, bool narrow)
{
    unsigned v = fetch(s);
    if (!narrow)
        v |= fetch(s) << 8;
    return v;
}
static unsigned long_address(snes_t *s)
{
    unsigned v = operand(s, false);
    return v | (fetch(s) << 16);
}
static unsigned read_value(snes_t *s, unsigned a, bool narrow)
{
    unsigned v = snes_read(s, a);
    if (!narrow)
        v |= (unsigned)snes_read(s, a + 1) << 8;
    return v;
}
static void store(snes_t *s, unsigned a, unsigned v, bool narrow)
{
    snes_write(s, a, v);
    if (!narrow)
        snes_write(s, a + 1, v >> 8);
}
static unsigned pointer(snes_t *s, unsigned a)
{
    unsigned lo = snes_read(s, a);
    return lo | ((unsigned)snes_read(s, (a & 0xff0000) | ((a + 1) & 65535)) << 8);
}
static void status(snes_cpu_t *c, unsigned p)
{
    c->p = c->emu ? p | X | M : p;
    if (c->p & X) {
        c->x &= 255;
        c->y &= 255;
    }
    if (c->emu)
        c->s = 0x100 | (c->s & 255);
}
static void push(snes_t *s, unsigned v)
{
    snes_cpu_t *c = &s->cpu;
    snes_write(s, c->s--, v);
    if (c->emu)
        c->s = 0x100 | (c->s & 255);
}
static void push_value(snes_t *s, unsigned v, bool narrow)
{
    if (!narrow)
        push(s, v >> 8);
    push(s, v);
}
static unsigned pop(snes_t *s)
{
    snes_cpu_t *c = &s->cpu;
    c->s++;
    if (c->emu)
        c->s = 0x100 | (c->s & 255);
    return snes_read(s, c->s);
}
static unsigned pull(snes_t *s, bool narrow)
{
    unsigned v = pop(s);
    if (!narrow)
        v |= pop(s) << 8;
    return v;
}
/* 816-specific stack instructions wrap back into page one only after
 * transferring the entire operand in emulation mode. */
static void native_push(snes_t *s, unsigned v)
{
    snes_cpu_t *c = &s->cpu;
    snes_write(s, c->s--, v >> 8);
    snes_write(s, c->s--, v);
    if (c->emu)
        c->s = 0x100 | (c->s & 255);
}
static unsigned native_pull(snes_t *s, unsigned bytes)
{
    snes_cpu_t *c = &s->cpu;
    unsigned v = 0;
    for (unsigned i = 0; i < bytes; i++)
        v |= (unsigned)snes_read(s, ++c->s) << (8 * i);
    if (c->emu)
        c->s = 0x100 | (c->s & 255);
    return v;
}
static void exception(snes_t *s, unsigned vector, bool software)
{
    snes_cpu_t *c = &s->cpu;
    if (!c->emu)
        push(s, c->pb);
    push_value(s, c->pc, false);
    push(s, c->emu && !software ? c->p & ~X : c->p);
    c->p = (c->p | I) & ~D;
    c->pb = 0;
    c->pc = pointer(s, vector);
}
void snes_interrupt(snes_t *s, bool nmi)
{
    snes_cpu_t *c = &s->cpu;
    c->wait = false;
    if (!nmi && (c->p & I))
        return;
    exception(s, nmi ? (c->emu ? 0xfffa : 0xffea) : (c->emu ? 0xfffe : 0xffee), false);
    s->cycles += c->emu ? 7 : 8;
}

static unsigned nz(snes_cpu_t *c, unsigned v, bool narrow)
{
    v &= narrow ? 255 : 65535;
    c->p = (c->p & ~(N | Z)) | (!v ? Z : 0) | ((v >> (narrow ? 0 : 8)) & N);
    return v;
}
static void accum(snes_cpu_t *c, unsigned v, bool narrow)
{
    c->a = (narrow ? c->a & 0xff00 : 0) | nz(c, v, narrow);
}
static void flag(snes_cpu_t *c, unsigned bit, bool on)
{
    c->p = on ? c->p | bit : c->p & ~bit;
}
static void compare(snes_cpu_t *c, unsigned a, unsigned b, bool narrow)
{
    flag(c, C, a >= b);
    nz(c, a - b, narrow);
}
static unsigned add(snes_cpu_t *c, unsigned a, unsigned b, bool narrow, bool subtract)
{
    unsigned mask = narrow ? 255 : 65535, sign = (mask + 1) >> 1;
    unsigned right = subtract ? b ^ mask : b;
    unsigned result = a + right + (c->p & C);
    if (c->p & D) {
        /* Decimal overflow uses the intermediate top digit, before
         * its correction, as in the Sol OS CPU. */
        unsigned carry = c->p & C;
        result = 0;
        for (unsigned shift = 0; shift < (narrow ? 8u : 16u); shift += 4) {
            unsigned digit = ((a >> shift) & 15) + ((right >> shift) & 15) + carry;
            if (shift == (narrow ? 4u : 12u))
                flag(c, V, ~(a ^ right) & (a ^ (digit << shift)) & sign);
            if (!subtract && digit > 9)
                digit += 6;
            carry = digit > 15;
            if (subtract && !carry)
                digit -= 6;
            result |= (digit & 15) << shift;
        }
        flag(c, C, carry);
    } else {
        flag(c, V, ~(a ^ right) & (a ^ result) & sign);
        flag(c, C, result > mask);
    }
    return result;
}
static unsigned direct(snes_t *s, unsigned index)
{
    snes_cpu_t *c = &s->cpu;
    unsigned v = fetch(s) + index;
    if (c->d & 255)
        s->cycles++;
    else if (c->emu)
        v &= 255;
    return (c->d + v) & 65535;
}
static unsigned indirect(snes_t *s, unsigned a, bool indexed)
{
    if (s->cpu.emu && (indexed || !(s->cpu.d & 255)) && (a & 255) == 255) {
        unsigned lo = snes_read(s, a);
        return lo | ((unsigned)snes_read(s, a & 0xff00) << 8);
    }
    return pointer(s, a);
}

/* Fifteen shared addressing modes for the accumulator ALU. */
static unsigned address(snes_t *s, unsigned mode)
{
    snes_cpu_t *c = &s->cpu;
    unsigned db = c->db << 16;
    switch (mode) {
    case 1:
        return db + indirect(s, direct(s, c->x), true);
    case 3:
        return (c->s + fetch(s)) & 65535;
    case 5:
        return direct(s, 0);
    case 7:
    case 23: {
        unsigned a = direct(s, 0), v = pointer(s, a);
        v |= (unsigned)snes_read(s, (a + 2) & 65535) << 16;
        return v + (mode == 23 ? c->y : 0);
    }
    case 13:
        return db + operand(s, false);
    case 15:
        return long_address(s);
    case 17:
        return db + indirect(s, direct(s, 0), false) + c->y;
    case 18:
        return db + indirect(s, direct(s, 0), false);
    case 19:
        return db + pointer(s, (c->s + fetch(s)) & 65535) + c->y;
    case 21:
        return direct(s, c->x);
    case 25:
        return db + operand(s, false) + c->y;
    case 29:
        return db + operand(s, false) + c->x;
    default:
        return long_address(s) + c->x;
    }
}
static unsigned modify(snes_cpu_t *c, unsigned group, unsigned v, bool narrow)
{
    unsigned high = narrow ? 128 : 32768, carry = c->p & C;
    switch (group) {
    case 0:
    case 1:
        flag(c, C, v & high);
        v = (v << 1) | (group ? carry : 0);
        break;
    case 2:
    case 3:
        flag(c, C, v & 1);
        v = (v >> 1) | (group == 3 && carry ? high : 0);
        break;
    case 6:
        v--;
        break;
    case 7:
        v++;
        break;
    }
    return nz(c, v, narrow);
}

static void step(snes_t *s)
{
    snes_cpu_t *c = &s->cpu;
    unsigned op = fetch(s), mode = op & 31, group = op >> 5;
    bool m = c->p & M, x = c->p & X;
    unsigned a = c->a & (m ? 255 : 65535), at = 0, v, db = c->db << 16;
    s->cycles += cost[op];
    /* Every odd column except the xB column, plus (dp). */
    if (((mode & 3) == 1 || (mode & 7) == 7 || (mode & 15) == 3 || mode == 18) && op != 0x89) {
        if (!m)
            s->cycles++;
        if (mode == 9)
            v = operand(s, m);
        else {
            at = address(s, mode);
            if (group == 4) {
                store(s, at, a, m);
                return;
            }
            v = read_value(s, at, m);
        }
        switch (group) {
        case 0:
            v |= a;
            break;
        case 1:
            v &= a;
            break;
        case 2:
            v ^= a;
            break;
        case 3:
            v = add(c, a, v, m, false);
            break;
        case 5:
            break;
        case 6:
            compare(c, a, v, m);
            return;
        case 7:
            v = add(c, a, v, m, true);
            break;
        }
        accum(c, v, m);
        return;
    }
    if (mode == 16) {
        static const uint8_t tests[] = {N, V, C, Z};
        int8_t delta = fetch(s);
        if (!!(c->p & tests[group >> 1]) == (group & 1)) {
            c->pc += delta;
            s->cycles++;
        }
        return;
    }
    if ((mode & 7) == 6 && group != 4 && group != 5) {
        at = address(s, mode - 1);
        v = modify(c, group, read_value(s, at, m), m);
        store(s, at, v, m);
        if (!m)
            s->cycles += 2;
        return;
    }
    switch (op) {
    case 0x00:
    case 0x02:
        fetch(s);
        exception(s, op ? (c->emu ? 0xfff4 : 0xffe4) : (c->emu ? 0xfffe : 0xffe6), true);
        break;
    case 0x04:
    case 0x0c:
    case 0x14:
    case 0x1c:
        at = (op & 8) ? db + operand(s, false) : direct(s, 0);
        v = read_value(s, at, m);
        flag(c, Z, !(a & v));
        store(s, at, (op & 16) ? v & ~a : v | a, m);
        break;
    case 0x08:
        push(s, c->p);
        break;
    case 0x0a:
    case 0x2a:
    case 0x4a:
    case 0x6a:
        accum(c, modify(c, group, a, m), m);
        break;
    case 0x0b:
        native_push(s, c->d);
        break;
    case 0x18:
        c->p &= ~C;
        break;
    case 0x1a:
        accum(c, a + 1, m);
        break;
    case 0x1b:
        c->s = c->a;
        status(c, c->p);
        break;
    case 0xfc:
        at = fetch(s);
        native_push(s, c->pc);
        at |= fetch(s) << 8;
        c->pc = pointer(s, (c->pb << 16) | ((at + c->x) & 65535));
        break;
    case 0x20:
        at = operand(s, false);
        push_value(s, c->pc - 1, false);
        c->pc = at;
        break;
    case 0x22:
        at = operand(s, false);
        snes_write(s, c->s--, c->pb);
        at |= fetch(s) << 16;
        native_push(s, c->pc - 1);
        c->pb = at >> 16;
        c->pc = at;
        break;
    case 0x24:
    case 0x2c:
    case 0x34:
    case 0x3c:
    case 0x89:
        if (op == 0x89)
            v = operand(s, m);
        else {
            v = read_value(s, address(s, mode + 1), m);
            c->p = (c->p & ~(N | V)) | ((v >> (m ? 0 : 8)) & (N | V));
        }
        flag(c, Z, !(a & v));
        break;
    case 0x28:
        status(c, pop(s));
        break;
    case 0x2b:
        c->d = nz(c, native_pull(s, 2), false);
        break;
    case 0x38:
        c->p |= C;
        break;
    case 0x3a:
        accum(c, a - 1, m);
        break;
    case 0x3b:
        accum(c, c->s, false);
        break;
    case 0x40:
        status(c, pop(s));
        c->pc = pull(s, false);
        if (!c->emu)
            c->pb = pop(s);
        break;
    case 0x42:
        fetch(s);
        break; /* WDM */
    case 0x44:
    case 0x54: {
        unsigned to = fetch(s), from = fetch(s);
        int delta = op == 0x54 ? 1 : -1;
        c->db = to;
        snes_write(s, (to << 16) | c->y, snes_read(s, (from << 16) | c->x));
        c->x = (c->x + delta) & (x ? 255 : 65535);
        c->y = (c->y + delta) & (x ? 255 : 65535);
        if (c->a--)
            c->pc -= 3;
        break;
    }
    case 0x48:
        push_value(s, a, m);
        break;
    case 0x4b:
        push(s, c->pb);
        break;
    case 0x4c:
        c->pc = operand(s, false);
        break;
    case 0x58:
        c->p &= ~I;
        break;
    case 0x5a:
        push_value(s, c->y, x);
        break;
    case 0x5b:
        c->d = nz(c, c->a, false);
        break;
    case 0x5c:
        at = long_address(s);
        c->pc = at;
        c->pb = at >> 16;
        break;
    case 0x60:
        c->pc = pull(s, false) + 1;
        break;
    case 0x62:
        v = operand(s, false);
        native_push(s, c->pc + v);
        break;
    case 0x64:
    case 0x74:
    case 0x9c:
    case 0x9e:
        at = op == 0x9e ? db + operand(s, false) + c->x
             : (op & 8) ? db + operand(s, false)
                        : direct(s, op == 0x74 ? c->x : 0);
        store(s, at, 0, m);
        break;
    case 0x68:
        accum(c, pull(s, m), m);
        break;
    case 0x6b:
        at = native_pull(s, 3);
        c->pc = at + 1;
        c->pb = at >> 16;
        break;
    case 0x6c:
        c->pc = pointer(s, operand(s, false));
        break;
    case 0x78:
        c->p |= I;
        break;
    case 0x7a:
        c->y = nz(c, pull(s, x), x);
        break;
    case 0x7b:
        accum(c, c->d, false);
        break;
    case 0x7c:
        at = operand(s, false);
        c->pc = pointer(s, (c->pb << 16) | ((at + c->x) & 65535));
        break;
    case 0x80:
        v = fetch(s);
        c->pc += (int8_t)v;
        break;
    case 0x82:
        v = operand(s, false);
        c->pc += v;
        break;
    case 0x84:
    case 0x94:
    case 0x8c:
    case 0x86:
    case 0x96:
    case 0x8e:
    case 0xa4:
    case 0xb4:
    case 0xac:
    case 0xbc:
    case 0xa6:
    case 0xb6:
    case 0xae:
    case 0xbe: {
        unsigned index = (op & 16) ? ((op & 2) ? c->y : c->x) : 0;
        at = (op & 8) ? db + operand(s, false) + index : direct(s, index);
        uint16_t *reg = (op & 2) ? &c->x : &c->y;
        if (op & 32)
            *reg = nz(c, read_value(s, at, x), x);
        else
            store(s, at, *reg, x);
        if (!x)
            s->cycles++;
        break;
    }
    case 0x88:
        c->y = nz(c, c->y - 1, x);
        break;
    case 0x8a:
        accum(c, c->x, m);
        break;
    case 0x8b:
        push(s, c->db);
        break;
    case 0x98:
        accum(c, c->y, m);
        break;
    case 0x9a:
        c->s = c->x;
        status(c, c->p);
        break;
    case 0x9b:
        c->y = nz(c, c->x, x);
        break;
    case 0xa0:
        c->y = nz(c, operand(s, x), x);
        break;
    case 0xa2:
        c->x = nz(c, operand(s, x), x);
        break;
    case 0xa8:
        c->y = nz(c, c->a, x);
        break;
    case 0xaa:
        c->x = nz(c, c->a, x);
        break;
    case 0xab:
        c->db = nz(c, native_pull(s, 1), true);
        break;
    case 0xb8:
        c->p &= ~V;
        break;
    case 0xba:
        c->x = nz(c, c->s, x);
        break;
    case 0xbb:
        c->x = nz(c, c->y, x);
        break;
    case 0xc0:
    case 0xc4:
    case 0xcc:
    case 0xe0:
    case 0xe4:
    case 0xec:
        v = !(op & 12) ? operand(s, x)
                       : read_value(s, (op & 8) ? db + operand(s, false) : direct(s, 0), x);
        compare(c, (op & 32) ? c->x : c->y, v, x);
        break;
    case 0xc2:
        status(c, c->p & ~fetch(s));
        break;
    case 0xc8:
        c->y = nz(c, c->y + 1, x);
        break;
    case 0xca:
        c->x = nz(c, c->x - 1, x);
        break;
    case 0xcb:
        c->wait = true;
        break;
    case 0xd4:
        native_push(s, pointer(s, direct(s, 0)));
        break;
    case 0xd8:
        c->p &= ~D;
        break;
    case 0xda:
        push_value(s, c->x, x);
        break;
    case 0xdb:
        s->error = SNES_STOP;
        break;
    case 0xdc:
        at = operand(s, false);
        c->pc = pointer(s, at);
        c->pb = snes_read(s, (at + 2) & 65535);
        break;
    case 0xe2:
        status(c, c->p | fetch(s));
        break;
    case 0xe8:
        c->x = nz(c, c->x + 1, x);
        break;
    case 0xea:
        break;
    case 0xeb:
        c->a = (c->a >> 8) | (c->a << 8);
        nz(c, c->a, true);
        break;
    case 0xf4:
        native_push(s, operand(s, false));
        break;
    case 0xf8:
        c->p |= D;
        break;
    case 0xfa:
        c->x = nz(c, pull(s, x), x);
        break;
    case 0xfb:
        v = c->emu;
        c->emu = c->p & C;
        flag(c, C, v);
        status(c, c->p);
        break;
    default:
        s->error = SNES_STOP;
        break;
    }
}
void snes_execute(snes_t *s, unsigned until)
{
    while (s->cycles < until && !s->error) {
        if (s->pending) {
            s->pending = false;
            snes_interrupt(s, true);
        }
        if (s->irq && !(s->cpu.p & I))
            snes_interrupt(s, false);
        if (s->cpu.wait) {
            s->cycles = until;
            break;
        }
        step(s);
    }
}
