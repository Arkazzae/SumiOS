/* 65C816 interpreter. Width changes take effect at the next instruction.
 * Timing uses nominal CPU cycles, with a separate charge for DMA. */
#include "internal.h"

/* Cycles in the low half, bytes in the high one: 5 and 6 are 2 or 3 by the width of A or X. */
// clang-format off
static const uint8_t cost[256] = {
    0x28, 0x26, 0x28, 0x24, 0x25, 0x23, 0x25, 0x26, 0x13, 0x52, 0x12, 0x14, 0x36, 0x34, 0x36, 0x45,
    0x22, 0x25, 0x25, 0x27, 0x25, 0x24, 0x26, 0x26, 0x12, 0x34, 0x12, 0x12, 0x36, 0x34, 0x37, 0x45,
    0x36, 0x26, 0x38, 0x24, 0x23, 0x23, 0x25, 0x26, 0x14, 0x52, 0x12, 0x15, 0x34, 0x34, 0x36, 0x45,
    0x22, 0x25, 0x25, 0x27, 0x24, 0x24, 0x26, 0x26, 0x12, 0x34, 0x12, 0x12, 0x34, 0x34, 0x37, 0x45,
    0x17, 0x26, 0x22, 0x24, 0x37, 0x23, 0x25, 0x26, 0x13, 0x52, 0x12, 0x13, 0x33, 0x34, 0x36, 0x45,
    0x22, 0x25, 0x25, 0x27, 0x37, 0x24, 0x26, 0x26, 0x12, 0x34, 0x13, 0x12, 0x44, 0x34, 0x37, 0x45,
    0x16, 0x26, 0x36, 0x24, 0x23, 0x23, 0x25, 0x26, 0x14, 0x52, 0x12, 0x16, 0x35, 0x34, 0x36, 0x45,
    0x22, 0x25, 0x25, 0x27, 0x24, 0x24, 0x26, 0x26, 0x12, 0x34, 0x14, 0x12, 0x36, 0x34, 0x37, 0x45,
    0x23, 0x26, 0x34, 0x24, 0x23, 0x23, 0x23, 0x26, 0x12, 0x52, 0x12, 0x13, 0x34, 0x34, 0x34, 0x45,
    0x22, 0x26, 0x25, 0x27, 0x24, 0x24, 0x24, 0x26, 0x12, 0x35, 0x12, 0x12, 0x34, 0x35, 0x35, 0x45,
    0x62, 0x26, 0x62, 0x24, 0x23, 0x23, 0x23, 0x26, 0x12, 0x52, 0x12, 0x14, 0x34, 0x34, 0x34, 0x45,
    0x22, 0x25, 0x25, 0x27, 0x24, 0x24, 0x24, 0x26, 0x12, 0x34, 0x12, 0x12, 0x34, 0x34, 0x34, 0x45,
    0x62, 0x26, 0x23, 0x24, 0x23, 0x23, 0x25, 0x26, 0x12, 0x52, 0x12, 0x13, 0x34, 0x34, 0x36, 0x45,
    0x22, 0x25, 0x25, 0x27, 0x26, 0x24, 0x26, 0x26, 0x12, 0x34, 0x13, 0x13, 0x36, 0x34, 0x37, 0x45,
    0x62, 0x26, 0x23, 0x24, 0x23, 0x23, 0x25, 0x26, 0x12, 0x52, 0x12, 0x13, 0x34, 0x34, 0x36, 0x45,
    0x22, 0x25, 0x25, 0x27, 0x35, 0x24, 0x26, 0x26, 0x12, 0x34, 0x14, 0x12, 0x28, 0x34, 0x37, 0x45,
};
// clang-format on

/* N and Z stay as the last result until someone asks for the whole register: no bit in 0..15 is
 * Z, bit 15 or 16 is N. */
static void split(snes_cpu_t *c)
{
    c->nz = (c->p & Z ? 0 : 1) | (c->p & N ? 0x10000 : 0);
}
static void join(snes_cpu_t *c)
{
    c->p = (c->p & ~(N | Z)) | (c->nz & 65535 ? 0 : Z) | (c->nz & 0x18000 ? N : 0);
}
static inline unsigned nz(snes_cpu_t *c, unsigned v, bool narrow)
{
    v &= narrow ? 255 : 65535;
    c->nz = narrow ? v << 8 : v;
    return v;
}
/* Z alone, as BIT with a constant, TSB and TRB have it. */
static void zero(snes_cpu_t *c, unsigned v)
{
    c->nz = (v ? 1 : 0) | (c->nz & 0x18000 ? 0x10000 : 0);
}

/* Work RAM and the last page of the cartridge at once, the rest through the bus. */
static inline uint8_t *memory(snes_t *s, unsigned a)
{
    if (!(a & 0x40e000))
        return s->ram + (a & 0x1fff);
    if ((a & 0xfe0000) == 0x7e0000)
        return s->ram + (a & 0x1ffff);
    return NULL;
}
static __attribute__((noinline)) unsigned load(snes_t *s, unsigned a)
{
    const uint8_t *p = memory(s, a);
    if (p)
        return *p;
    if (a - s->data_at < SNES_PAGE)
        return s->data[a - s->data_at];
    return snes_read(s, a);
}
static __attribute__((noinline)) unsigned load_word(snes_t *s, unsigned a)
{
    /* The last byte of a window has its neighbour elsewhere. */
    if ((a & (SNES_PAGE - 1)) != SNES_PAGE - 1) {
        const uint8_t *p = memory(s, a);
        if (p)
            return word(p);
        if (a - s->data_at < SNES_PAGE)
            return word(s->data + (a - s->data_at));
    }
    unsigned v = snes_read(s, a);
    return v | (unsigned)snes_read(s, a + 1) << 8;
}
static inline unsigned read_value(snes_t *s, unsigned a, bool narrow)
{
    return narrow ? load(s, a) : load_word(s, a);
}
static __attribute__((noinline)) void store(snes_t *s, unsigned a, unsigned v, bool narrow)
{
    uint8_t *p = memory(s, a);
    if (!p || (!narrow && (a & (SNES_PAGE - 1)) == SNES_PAGE - 1)) {
        snes_write(s, a, v);
        if (!narrow)
            snes_write(s, a + 1, v >> 8);
        return;
    }
    p[0] = v;
    if (!narrow)
        p[1] = v >>= 8;
    s->open_bus = v;
    s->still = false;
}
/* A word that does not leave its bank. */
static unsigned pointer(snes_t *s, unsigned a)
{
    if ((a & 65535) != 65535)
        return load_word(s, a);
    unsigned lo = load(s, a);
    return lo | load(s, a & 0xff0000) << 8;
}
static void status(snes_t *s, unsigned p)
{
    snes_cpu_t *c = &s->cpu;
    c->p = c->emu ? p | X | M : p;
    if (c->p & X) {
        c->x &= 255;
        c->y &= 255;
    }
    if (c->emu)
        c->s = 0x100 | (c->s & 255);
    split(c);
    /* An IRQ may have waited for the end of I. */
    if (s->irq)
        s->until = 0;
}
static void push(snes_t *s, unsigned v)
{
    snes_cpu_t *c = &s->cpu;
    store(s, c->s--, v, true);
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
    return load(s, c->s);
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
    store(s, c->s--, v >> 8, true);
    store(s, c->s--, v, true);
    if (c->emu)
        c->s = 0x100 | (c->s & 255);
}
static unsigned native_pull(snes_t *s, unsigned bytes)
{
    snes_cpu_t *c = &s->cpu;
    unsigned v = 0;
    for (unsigned i = 0; i < bytes; i++)
        v |= load(s, ++c->s) << (8 * i);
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

static void accum(snes_cpu_t *c, unsigned v, bool narrow)
{
    c->a = (narrow ? c->a & 0xff00 : 0) | nz(c, v, narrow);
}
static inline void flag(snes_cpu_t *c, unsigned bit, bool on)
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
/* The place in bank 0 for the byte after the opcode, with its index. */
static unsigned direct(snes_t *s, unsigned v)
{
    snes_cpu_t *c = &s->cpu;
    if (c->d & 255)
        s->cycles++;
    else if (c->emu)
        v &= 255;
    return (c->d + v) & 65535;
}
static unsigned indirect(snes_t *s, unsigned a, bool indexed)
{
    if (s->cpu.emu && (indexed || !(s->cpu.d & 255)) && (a & 255) == 255) {
        unsigned lo = load(s, a);
        return lo | load(s, a & 0xff00) << 8;
    }
    return pointer(s, a);
}
static unsigned indirect_long(snes_t *s, unsigned a)
{
    unsigned v = pointer(s, a);
    return v | load(s, (a + 2) & 65535) << 16;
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

/* Where the next instruction lies. Code runs straight from memory as long as four bytes are left
 * in its window. Otherwise the place is the end of what can be read, and enter() comes next. */
static const uint8_t *jump(snes_t *s)
{
    unsigned at = s->cpu.pb << 16 | s->cpu.pc, offset = at - s->code_at;
    if (offset < s->code_size && offset + 3 < s->code_size) {
        s->start = s->code;
        s->stop = s->code + s->code_size - 3;
        s->bias = (uintptr_t)s->code - s->code_at;
        return s->code + offset;
    }
    s->start = s->stop = s->edge;
    s->bias = (uintptr_t)s->edge - at;
    return s->edge;
}
/* A new window. On its edge and in odd places the instruction is put together here, one byte at a
 * time, and the one after it comes back to this. */
static const uint8_t *enter(snes_t *s)
{
    snes_cpu_t *c = &s->cpu;
    unsigned at = c->pb << 16 | c->pc;
    if (at - s->code_at >= s->code_size)
        snes_code(s, at);
    const uint8_t *ip = jump(s);
    if (ip != s->edge)
        return ip;
    unsigned op = s->edge[0] = snes_read(s, at), bytes = cost[op] >> 4;
    if (bytes > 4)
        bytes = c->p & (bytes == 5 ? M : X) ? 2 : 3;
    /* An operand fetched from $2137 or $4212 sees the time of this instruction,
     * including the extra cycle for a wide accumulator. run() charges it below. */
    unsigned cycles = s->cycles;
    bool alu = ((op & 1) && (op & 15) != 11 && op != 0x89) || (op & 31) == 0x12;
    s->cycles += (cost[op] & 15) + (alu && !(c->p & M));
    for (unsigned i = 1; i < bytes; i++)
        s->edge[i] = snes_read(s, c->pb << 16 | ((c->pc + i) & 65535));
    s->cycles = cycles;
    return ip;
}

/* JSL and JSR (abs,X) read their last byte after the first push. `cost` leaves it out. */
static unsigned last(snes_t *s, const uint8_t *ip)
{
    return s->start == s->edge ? snes_read(s, s->cpu.pb << 16 | (uint16_t)((uintptr_t)ip - s->bias))
                               : ip[0];
}

/* A jump back came to the same place with the same A and X as the last one. When all the rest is
 * the same too, and nothing was written or read that changes by itself, then every further round
 * is the same until the next event: leave out as many as fit before it. */
static void again(snes_t *s, const uint8_t *ip)
{
    snes_loop_t *l = &s->loop;
    if (s->still && l->ip == ip && !memcmp(&l->cpu, &s->cpu, sizeof l->cpu)) {
        unsigned limit = s->until, round = s->cycles - l->cycles;
        /* The one bit of $4212 that changes within a line. */
        if (s->beam && l->cycles < SNES_HBLANK) {
            if (s->cycles >= SNES_HBLANK)
                limit = 0;
            else if (limit > SNES_HBLANK)
                limit = SNES_HBLANK;
        }
        if (s->cycles < limit)
            s->cycles += (limit - 1 - s->cycles) / round * round;
    } else {
        memcpy(&l->cpu, &s->cpu, sizeof l->cpu);
        l->ip = ip;
        s->still = true;
        s->beam = false;
    }
    l->cycles = s->cycles;
}

// clang-format off
#define EIGHT(op) case op: case op + 0x20: case op + 0x40: case op + 0x60: case op + 0x80: \
    case op + 0xa0: case op + 0xc0: case op + 0xe0
#define SHIFTS(op) case op: case op + 0x20: case op + 0x40: case op + 0x60: case op + 0xc0: \
    case op + 0xe0
// clang-format on
#define PC() ((uint16_t)((uintptr_t)ip - s->bias))

/* At least one instruction, then as long as there is time. Whatever has to be looked at between
 * two instructions sets `until` to 0. */
static void run(snes_t *s)
{
    snes_cpu_t *c = &s->cpu;
    split(c);
    const uint8_t *ip = jump(s);
    do {
        if (ip >= s->stop) {
            c->pc = PC();
            ip = enter(s);
        }
        unsigned op = ip[0], at, v;
        bool m = c->p & M, x = c->p & X;
        s->cycles += cost[op] & 15;
        switch (op) {
        /* The accumulator in fifteen addressing modes. */
        EIGHT(0x01):
            s->cycles += !m;
            at = (c->db << 16) + indirect(s, direct(s, ip[1] + c->x), true);
            ip += 2;
            goto alu;
        EIGHT(0x03):
            s->cycles += !m;
            at = (c->s + ip[1]) & 65535;
            ip += 2;
            goto alu;
        EIGHT(0x05):
            s->cycles += !m;
            at = direct(s, ip[1]);
            ip += 2;
            goto alu;
        EIGHT(0x07):
            s->cycles += !m;
            at = indirect_long(s, direct(s, ip[1]));
            ip += 2;
            goto alu;
        EIGHT(0x0d):
            s->cycles += !m;
            at = (c->db << 16) + word(ip + 1);
            ip += 3;
            goto alu;
        EIGHT(0x0f):
            s->cycles += !m;
            at = word(ip + 1) | ip[3] << 16;
            ip += 4;
            goto alu;
        EIGHT(0x11):
            s->cycles += !m;
            at = (c->db << 16) + indirect(s, direct(s, ip[1]), false) + c->y;
            ip += 2;
            goto alu;
        EIGHT(0x12):
            s->cycles += !m;
            at = (c->db << 16) + indirect(s, direct(s, ip[1]), false);
            ip += 2;
            goto alu;
        EIGHT(0x13):
            s->cycles += !m;
            at = (c->db << 16) + pointer(s, (c->s + ip[1]) & 65535) + c->y;
            ip += 2;
            goto alu;
        EIGHT(0x15):
            s->cycles += !m;
            at = direct(s, ip[1] + c->x);
            ip += 2;
            goto alu;
        EIGHT(0x17):
            s->cycles += !m;
            at = indirect_long(s, direct(s, ip[1])) + c->y;
            ip += 2;
            goto alu;
        EIGHT(0x19):
            s->cycles += !m;
            at = (c->db << 16) + word(ip + 1) + c->y;
            ip += 3;
            goto alu;
        EIGHT(0x1d):
            s->cycles += !m;
            at = (c->db << 16) + word(ip + 1) + c->x;
            ip += 3;
            goto alu;
        EIGHT(0x1f):
            s->cycles += !m;
            at = (word(ip + 1) | ip[3] << 16) + c->x;
            ip += 4;
        alu:
            if (op >> 5 == 4) {
                store(s, at, c->a, m);
                break;
            }
            v = read_value(s, at, m);
            goto value;
        case 0x09:
        case 0x29:
        case 0x49:
        case 0x69:
        case 0xa9:
        case 0xc9:
        case 0xe9:
            s->cycles += !m;
            v = m ? ip[1] : word(ip + 1);
            ip += 3 - m;
        value: {
            unsigned a = m ? c->a & 255 : c->a;
            if (op >> 5 == 6) {
                compare(c, a, v, m);
                break;
            }
            switch (op >> 5) {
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
            case 7:
                v = add(c, a, v, m, true);
                break;
            }
            accum(c, v, m);
            break;
        }

        case 0x10:
            v = !(c->nz & 0x18000);
            goto branch;
        case 0x30:
            v = c->nz & 0x18000;
            goto branch;
        case 0x50:
            v = !(c->p & V);
            goto branch;
        case 0x70:
            v = c->p & V;
            goto branch;
        case 0x90:
            v = !(c->p & C);
            goto branch;
        case 0xb0:
            v = c->p & C;
            goto branch;
        case 0xd0:
            v = c->nz & 65535;
            goto branch;
        case 0xf0:
            v = !(c->nz & 65535);
        branch:
            ip += 2;
            if (!v)
                break;
            s->cycles++;
            goto taken;
        case 0x80:
            ip += 2;
        taken: {
            int by = (int8_t)ip[-1];
            /* A branch can leave this page or the four bytes of edge. */
            unsigned offset = (unsigned)(ip - s->start) + by;
            if (offset >= (unsigned)(s->stop - s->start)) {
                c->pc = PC() + by;
                ip = jump(s);
            } else
                ip = s->start + offset;
            if (by < 0)
                goto back;
            break;
        }
        case 0x4c: {
            unsigned from = PC();
            c->pc = word(ip + 1);
            bool up = c->pc <= from;
            ip = jump(s);
            if (!up)
                break;
        }
        back:
            /* A loop that counts goes on at once. */
            v = *(const snes_word_t *)&c->a;
            if (v != s->loop.ax) {
                s->loop.ax = v;
                s->still = false;
            } else
                again(s, ip);
            break;

        SHIFTS(0x06):
            at = direct(s, ip[1]);
            ip += 2;
            goto change;
        SHIFTS(0x0e):
            at = (c->db << 16) + word(ip + 1);
            ip += 3;
            goto change;
        SHIFTS(0x16):
            at = direct(s, ip[1] + c->x);
            ip += 2;
            goto change;
        SHIFTS(0x1e):
            at = (c->db << 16) + word(ip + 1) + c->x;
            ip += 3;
        change:
            store(s, at, modify(c, op >> 5, read_value(s, at, m), m), m);
            if (!m)
                s->cycles += 2;
            break;

        case 0x00:
        case 0x02:
            ip += 2;
            c->pc = PC();
            join(c);
            exception(s, op ? (c->emu ? 0xfff4 : 0xffe4) : (c->emu ? 0xfffe : 0xffe6), true);
            ip = jump(s);
            break;
        case 0x04:
        case 0x14:
            at = direct(s, ip[1]);
            ip += 2;
            goto test;
        case 0x0c:
        case 0x1c:
            at = (c->db << 16) + word(ip + 1);
            ip += 3;
        test: {
            unsigned a = m ? c->a & 255 : c->a;
            v = read_value(s, at, m);
            zero(c, a & v);
            store(s, at, (op & 16) ? v & ~a : v | a, m);
            break;
        }
        case 0x08:
            ip++;
            join(c);
            push(s, c->p);
            break;
        case 0x0a:
        case 0x2a:
        case 0x4a:
        case 0x6a:
            ip++;
            accum(c, modify(c, op >> 5, m ? c->a & 255 : c->a, m), m);
            break;
        case 0x0b:
            ip++;
            native_push(s, c->d);
            break;
        case 0x18:
            ip++;
            c->p &= ~C;
            break;
        case 0x1a:
            ip++;
            accum(c, c->a + 1, m);
            break;
        case 0x1b:
            ip++;
            c->s = c->emu ? 0x100 | (c->a & 255) : c->a;
            break;
        case 0xfc:
            at = ip[1];
            ip += 2;
            native_push(s, PC());
            at |= last(s, ip) << 8;
            c->pc = pointer(s, (c->pb << 16) | ((at + c->x) & 65535));
            ip = jump(s);
            break;
        case 0x20:
            at = word(ip + 1);
            ip += 2;
            push_value(s, PC(), false);
            c->pc = at;
            ip = jump(s);
            break;
        case 0x22:
            at = word(ip + 1);
            store(s, c->s--, c->pb, true);
            ip += 3;
            at |= last(s, ip) << 16;
            native_push(s, PC());
            c->pb = at >> 16;
            c->pc = at;
            ip = jump(s);
            break;
        case 0x24:
            at = direct(s, ip[1]);
            ip += 2;
            goto bit;
        case 0x2c:
            at = (c->db << 16) + word(ip + 1);
            ip += 3;
            goto bit;
        case 0x34:
            at = direct(s, ip[1] + c->x);
            ip += 2;
            goto bit;
        case 0x3c:
            at = (c->db << 16) + word(ip + 1) + c->x;
            ip += 3;
        bit:
            v = read_value(s, at, m);
            at = c->a;
            if (m) {
                v <<= 8;
                at <<= 8;
            }
            c->p = (c->p & ~V) | ((v >> 8) & V);
            c->nz = (v & at ? 1 : 0) | (v & 32768 ? 0x10000 : 0);
            break;
        case 0x89:
            v = m ? ip[1] : word(ip + 1);
            ip += 3 - m;
            zero(c, c->a & v);
            break;
        case 0x28:
            ip++;
            status(s, pop(s));
            break;
        case 0x2b:
            ip++;
            c->d = nz(c, native_pull(s, 2), false);
            break;
        case 0x38:
            ip++;
            c->p |= C;
            break;
        case 0x3a:
            ip++;
            accum(c, c->a - 1, m);
            break;
        case 0x3b:
            ip++;
            accum(c, c->s, false);
            break;
        case 0x40:
            status(s, pop(s));
            c->pc = pull(s, false);
            if (!c->emu)
                c->pb = pop(s);
            ip = jump(s);
            break;
        case 0x42: /* WDM */
            ip += 2;
            break;
        case 0x44:
        case 0x54: {
            unsigned to = ip[1] << 16, from = ip[2] << 16, mask = x ? 255 : 65535;
            int by = op == 0x54 ? 1 : -1;
            c->db = ip[1];
            for (;;) {
                store(s, to | c->y, load(s, from | c->x), true);
                c->x = (c->x + by) & mask;
                c->y = (c->y + by) & mask;
                if (!c->a--) {
                    ip += 3;
                    break;
                }
                /* A move may write over itself in RAM, where one on an edge may end too. */
                if (s->cycles >= s->until || s->code_size != SNES_PAGE || ip == s->edge)
                    break;
                s->cycles += cost[op] & 15;
            }
            break;
        }
        case 0x48:
            ip++;
            push_value(s, c->a, m);
            break;
        case 0x4b:
            ip++;
            push(s, c->pb);
            break;
        case 0x58:
            ip++;
            c->p &= ~I;
            if (s->irq)
                s->until = 0;
            break;
        case 0x5a:
            ip++;
            push_value(s, c->y, x);
            break;
        case 0x5b:
            ip++;
            c->d = nz(c, c->a, false);
            break;
        case 0x5c:
            c->pc = word(ip + 1);
            c->pb = ip[3];
            ip = jump(s);
            break;
        case 0x60:
            c->pc = pull(s, false) + 1;
            ip = jump(s);
            break;
        case 0x62:
            v = word(ip + 1);
            ip += 3;
            native_push(s, PC() + v);
            break;
        case 0x64:
            at = direct(s, ip[1]);
            ip += 2;
            goto clear;
        case 0x74:
            at = direct(s, ip[1] + c->x);
            ip += 2;
            goto clear;
        case 0x9c:
            at = (c->db << 16) + word(ip + 1);
            ip += 3;
            goto clear;
        case 0x9e:
            at = (c->db << 16) + word(ip + 1) + c->x;
            ip += 3;
        clear:
            store(s, at, 0, m);
            break;
        case 0x68:
            ip++;
            accum(c, pull(s, m), m);
            break;
        case 0x6b:
            at = native_pull(s, 3);
            c->pc = at + 1;
            c->pb = at >> 16;
            ip = jump(s);
            break;
        case 0x6c:
            c->pc = pointer(s, word(ip + 1));
            ip = jump(s);
            break;
        case 0x78:
            ip++;
            c->p |= I;
            break;
        case 0x7a:
            ip++;
            c->y = nz(c, pull(s, x), x);
            break;
        case 0x7b:
            ip++;
            accum(c, c->d, false);
            break;
        case 0x7c:
            c->pc = pointer(s, (c->pb << 16) | ((word(ip + 1) + c->x) & 65535));
            ip = jump(s);
            break;
        case 0x82:
            v = word(ip + 1);
            ip += 3;
            c->pc = PC() + v;
            ip = jump(s);
            break;

        /* The index registers from and to memory. */
        case 0x84:
        case 0x86:
        case 0xa4:
        case 0xa6:
            at = direct(s, ip[1]);
            ip += 2;
            goto index;
        case 0x94:
        case 0xb4:
            at = direct(s, ip[1] + c->x);
            ip += 2;
            goto index;
        case 0x96:
        case 0xb6:
            at = direct(s, ip[1] + c->y);
            ip += 2;
            goto index;
        case 0x8c:
        case 0x8e:
        case 0xac:
        case 0xae:
            at = (c->db << 16) + word(ip + 1);
            ip += 3;
            goto index;
        case 0xbc:
            at = (c->db << 16) + word(ip + 1) + c->x;
            ip += 3;
            goto index;
        case 0xbe:
            at = (c->db << 16) + word(ip + 1) + c->y;
            ip += 3;
        index: {
            uint16_t *reg = (op & 2) ? &c->x : &c->y;
            if (op & 32)
                *reg = nz(c, read_value(s, at, x), x);
            else
                store(s, at, *reg, x);
            s->cycles += !x;
            break;
        }
        case 0x88:
            ip++;
            c->y = nz(c, c->y - 1, x);
            break;
        case 0x8a:
            ip++;
            accum(c, c->x, m);
            break;
        case 0x8b:
            ip++;
            push(s, c->db);
            break;
        case 0x98:
            ip++;
            accum(c, c->y, m);
            break;
        case 0x9a:
            ip++;
            c->s = c->emu ? 0x100 | (c->x & 255) : c->x;
            break;
        case 0x9b:
            ip++;
            c->y = nz(c, c->x, x);
            break;
        case 0xa0:
        case 0xa2:
            v = nz(c, x ? ip[1] : word(ip + 1), x);
            ip += 3 - x;
            if (op & 2)
                c->x = v;
            else
                c->y = v;
            break;
        case 0xa8:
            ip++;
            c->y = nz(c, c->a, x);
            break;
        case 0xaa:
            ip++;
            c->x = nz(c, c->a, x);
            break;
        case 0xab:
            ip++;
            c->db = nz(c, native_pull(s, 1), true);
            break;
        case 0xb8:
            ip++;
            c->p &= ~V;
            break;
        case 0xba:
            ip++;
            c->x = nz(c, c->s, x);
            break;
        case 0xbb:
            ip++;
            c->x = nz(c, c->y, x);
            break;
        case 0xc0:
        case 0xe0:
            v = x ? ip[1] : word(ip + 1);
            ip += 3 - x;
            goto against;
        case 0xc4:
        case 0xe4:
            at = direct(s, ip[1]);
            ip += 2;
            v = read_value(s, at, x);
            goto against;
        case 0xcc:
        case 0xec:
            at = (c->db << 16) + word(ip + 1);
            ip += 3;
            v = read_value(s, at, x);
        against:
            compare(c, (op & 32) ? c->x : c->y, v, x);
            break;
        case 0xc2:
        case 0xe2:
            v = ip[1];
            ip += 2;
            join(c);
            status(s, op & 32 ? c->p | v : c->p & ~v);
            break;
        case 0xc8:
            ip++;
            c->y = nz(c, c->y + 1, x);
            break;
        case 0xca:
            ip++;
            c->x = nz(c, c->x - 1, x);
            break;
        case 0xcb:
            ip++;
            c->wait = true;
            s->until = 0;
            break;
        case 0xd4:
            at = direct(s, ip[1]);
            ip += 2;
            native_push(s, pointer(s, at));
            break;
        case 0xd8:
            ip++;
            c->p &= ~D;
            break;
        case 0xda:
            ip++;
            push_value(s, c->x, x);
            break;
        case 0xdc:
            at = word(ip + 1);
            c->pc = pointer(s, at);
            c->pb = load(s, (at + 2) & 65535);
            ip = jump(s);
            break;
        case 0xe8:
            ip++;
            c->x = nz(c, c->x + 1, x);
            break;
        case 0xea:
            ip++;
            break;
        case 0xeb:
            ip++;
            c->a = (c->a >> 8) | (c->a << 8);
            nz(c, c->a, true);
            break;
        case 0xf4:
            v = word(ip + 1);
            ip += 3;
            native_push(s, v);
            break;
        case 0xf8:
            ip++;
            c->p |= D;
            break;
        case 0xfa:
            ip++;
            c->x = nz(c, pull(s, x), x);
            break;
        case 0xfb:
            ip++;
            join(c);
            v = c->emu;
            c->emu = c->p & C;
            flag(c, C, v);
            status(s, c->p);
            break;
        default: /* STP */
            ip++;
            s->error = SNES_STOP;
            s->until = 0;
            break;
        }
    } while (s->cycles < s->until);
    c->pc = PC();
    join(c);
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
        s->until = until;
        run(s);
    }
}
