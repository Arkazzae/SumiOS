#include "gb_internal.h"

/* The Sharp SM83. Every memory access is a machine cycle, and instructions that take longer than
 * their accesses tick the rest, so each takes exactly its time. */

/* Flags. */
enum { Z = 0x80, N = 0x40, H = 0x20, C = 0x10 };

/* Registers in gb->r, numbered as in opcodes. There 6 is the byte at HL, so F has its place. */
enum { R_B, R_C, R_D, R_E, R_H, R_L, R_F, R_A };

void gb_cpu_init(gb_t *gb)
{
    static const uint8_t after_boot[8] = {0x00, 0x13, 0x00, 0xd8, 0x01, 0x4d, 0xb0, 0x01};
    static const uint8_t color_boot[8] = {0x00, 0x00, 0xff, 0x56, 0x00, 0x0d, 0x80, 0x11};
    memcpy(gb->r, gb->link.host.color ? color_boot : after_boot, sizeof after_boot);
    gb->sp = 0xfffe;
    gb->pc = 0x0100;
}

static inline uint8_t mem_read(gb_t *gb, uint16_t addr)
{
    tick(gb);
    return bus_read(gb, addr);
}

static inline void mem_write(gb_t *gb, uint16_t addr, uint8_t value)
{
    tick(gb);
    bus_write(gb, addr, value);
}

static inline uint8_t fetch(gb_t *gb)
{
    return mem_read(gb, gb->pc++);
}

GB_HOT static uint16_t fetch16(gb_t *gb)
{
    uint8_t low = fetch(gb);
    return (uint16_t)(fetch(gb) << 8 | low);
}

GB_HOT static void push(gb_t *gb, uint16_t v)
{
    mem_write(gb, --gb->sp, (uint8_t)(v >> 8));
    mem_write(gb, --gb->sp, (uint8_t)v);
}

GB_HOT static uint16_t pop(gb_t *gb)
{
    uint8_t low = mem_read(gb, gb->sp++);
    return (uint16_t)(mem_read(gb, gb->sp++) << 8 | low);
}

/* BC, DE or HL. */
static inline uint16_t pair(const gb_t *gb, int i)
{
    return (uint16_t)(gb->r[i * 2] << 8 | gb->r[i * 2 + 1]);
}

static inline void set_pair(gb_t *gb, int i, uint16_t v)
{
    gb->r[i * 2] = (uint8_t)(v >> 8);
    gb->r[i * 2 + 1] = (uint8_t)v;
}

#define HL(gb) pair(gb, 2)

/* BC, DE, HL or SP. */
static inline uint16_t pair_sp(const gb_t *gb, int i)
{
    return i == 3 ? gb->sp : pair(gb, i);
}

static inline void set_pair_sp(gb_t *gb, int i, uint16_t v)
{
    if (i == 3)
        gb->sp = v;
    else
        set_pair(gb, i, v);
}

/* B, C, D, E, H, L, (HL) or A. */
static inline uint8_t get(gb_t *gb, int i)
{
    return i == 6 ? mem_read(gb, HL(gb)) : gb->r[i];
}

static inline void set(gb_t *gb, int i, uint8_t v)
{
    if (i == 6)
        mem_write(gb, HL(gb), v);
    else
        gb->r[i] = v;
}

/* NZ, Z, NC or C. */
static inline bool condition(const gb_t *gb, int i)
{
    return !(gb->r[R_F] & (i & 2 ? C : Z)) == !(i & 1);
}

static inline uint8_t zero(uint8_t v)
{
    return v ? 0 : Z;
}

/* ADD, ADC, SUB, SBC, AND, XOR, OR, CP. In a ^ v ^ r a bit is set where a carry came in: bit 4 is
 * the half carry and bit 8 the carry. */
GB_HOT static void alu(gb_t *gb, int op, uint8_t v)
{
    uint32_t a = gb->r[R_A], carry = gb->r[R_F] >> 4 & 1, r;
    uint8_t f;
    switch (op) {
    case 0:
    case 1:
        r = a + v + (op & carry);
        f = (uint8_t)(((a ^ v ^ r) & 0x10) << 1 | (r >> 8 & 1) << 4);
        break;
    case 2:
    case 3:
    case 7:
        r = a - v - (op == 3 ? carry : 0);
        f = (uint8_t)(N | ((a ^ v ^ r) & 0x10) << 1 | (r >> 8 & 1) << 4);
        break;
    case 4:
        r = a & v;
        f = H;
        break;
    case 5:
        r = a ^ v;
        f = 0;
        break;
    default:
        r = a | v;
        f = 0;
        break;
    }
    gb->r[R_F] = f | zero((uint8_t)r);
    if (op != 7)
        gb->r[R_A] = (uint8_t)r;
}

/* RLC, RRC, RL, RR, SLA, SRA, SWAP, SRL. */
GB_HOT static uint8_t rotate(gb_t *gb, int op, uint8_t v)
{
    uint32_t carry_in = gb->r[R_F] >> 4 & 1, r, carry = op & 1 ? v & 1 : v >> 7;
    switch (op) {
    case 0:
        r = v << 1 | v >> 7;
        break;
    case 1:
        r = v >> 1 | v << 7;
        break;
    case 2:
        r = v << 1 | carry_in;
        break;
    case 3:
        r = v >> 1 | carry_in << 7;
        break;
    case 4:
        r = v << 1;
        break;
    case 5:
        r = v >> 1 | (v & 0x80);
        break;
    case 6:
        r = v << 4 | v >> 4;
        carry = 0;
        break;
    default:
        r = v >> 1;
        break;
    }
    gb->r[R_F] = (uint8_t)(zero((uint8_t)r) | carry << 4);
    return (uint8_t)r;
}

/* After CB: rotations and shifts, BIT, RES, SET. */
GB_HOT static void prefixed(gb_t *gb)
{
    uint8_t op = fetch(gb);
    int y = op >> 3 & 7, z = op & 7;
    uint8_t v = get(gb, z);
    switch (op >> 6) {
    case 0:
        set(gb, z, rotate(gb, y, v));
        break;
    case 1:
        gb->r[R_F] = (gb->r[R_F] & C) | H | zero(v & 1 << y);
        break;
    case 2:
        set(gb, z, v & (uint8_t)~(1 << y));
        break;
    default:
        set(gb, z, (uint8_t)(v | 1 << y));
        break;
    }
}

static void daa(gb_t *gb)
{
    uint8_t a = gb->r[R_A], f = gb->r[R_F], fix = 0;
    if (f & H || (!(f & N) && (a & 0x0f) > 9))
        fix = 0x06;
    if (f & C || (!(f & N) && a > 0x99)) {
        fix |= 0x60;
        f |= C;
    }
    a = (uint8_t)(f & N ? a - fix : a + fix);
    gb->r[R_A] = a;
    gb->r[R_F] = (f & (N | C)) | zero(a);
}

/* SP plus a signed byte. H and C come from adding the low bytes. */
static uint16_t sp_plus(gb_t *gb)
{
    uint8_t e = fetch(gb);
    uint32_t sp = gb->sp;
    gb->r[R_F] = (uint8_t)(((sp & 0x0f) + (e & 0x0f) > 0x0f ? H : 0) |
                           ((sp & 0xff) + e > 0xff ? C : 0));
    return (uint16_t)(sp + (uint32_t)(int8_t)e);
}

/* In place of the instruction just fetched: a cycle of waiting, the return address pushed, and a
 * jump to the vector of the first interrupt pending. That is looked up after the high byte is
 * pushed: if writing IE there took it back, the jump goes to 0000. */
static void interrupt(gb_t *gb)
{
    tick(gb);
    mem_write(gb, --gb->sp, (uint8_t)(gb->pc >> 8));
    uint8_t pending = gb->requested & gb->enabled & INT_ALL;
    mem_write(gb, --gb->sp, (uint8_t)gb->pc);
    gb->ime = 0;
    gb->pc = 0;
    if (pending) {
        uint8_t bit = pending & (uint8_t)-pending;
        gb->requested &= (uint8_t)~bit;
        for (gb->pc = 0x40; bit > 1; bit >>= 1)
            gb->pc += 8;
    }
    attend(gb);
    tick(gb);
}

/* An opcode has been fetched and something may stand in its way: an interrupt, HALT, or an EI that
 * takes effect. False if it is not to be run. */
static bool may_run(gb_t *gb)
{
    if (gb->ime_next && !--gb->ime_next)
        gb->ime = 1;
    if (gb->locked || (gb->halted && !(gb->requested & gb->enabled & INT_ALL))) {
        /* Only an event can change anything, so go to the cycle before it. */
        if (!gb->stop)
            gb->now += (gb->next - gb->now - 1) & ~(uint32_t)(gb->cycle - 1);
        return false;
    }
    gb->halted = false;
    bool take = gb->ime && gb->requested & gb->enabled & INT_ALL;
    if (gb->halt_bug) {
        /* The byte after HALT is read twice. An interrupt returns to the HALT itself. */
        gb->halt_bug = false;
        gb->pc--;
    }
    if (take)
        interrupt(gb);
    attend(gb);
    return !take;
}

static void halt(gb_t *gb)
{
    if (!gb->ime && gb->requested & gb->enabled & INT_ALL)
        gb->halt_bug = true;
    else
        gb->halted = true;
    attend(gb);
}

/* Rows of opcodes that differ in the register of bits 3-5 or 4-5. */
#define EVERY_8(op)  case op: case op + 0x08: case op + 0x10: case op + 0x18: \
                     case op + 0x20: case op + 0x28: case op + 0x30: case op + 0x38
#define EVERY_16(op) case op: case op + 0x10: case op + 0x20: case op + 0x30

/* Runs until gb->stop is set. */
GB_HOT void gb_cpu_run(gb_t *gb)
{
    uint8_t *r = gb->r;
    while (!gb->stop) {
        if (UNLIKELY(gb->hold || gb->speed_wait)) {
            gb_cpu_wait(gb);
            continue;
        }
        uint8_t op = mem_read(gb, gb->pc);
        /* An interrupt requested by the end of the fetch takes the instruction's place. */
        if (UNLIKELY(gb->attention) && !may_run(gb))
            continue;
        gb->pc++;
        int y = op >> 3 & 7, z = op & 7;
        uint16_t addr;
        uint8_t v;
        switch (op) {
        case 0x00:
            break;
        case 0x10: /* STOP has a second byte. KEY1 arms a CGB clock change. */
            fetch(gb);
            if (gb->prepare_speed)
                gb_speed_switch(gb);
            break;
        case 0x76:
            halt(gb);
            break;
        EVERY_16(0x01): /* LD rr,d16 */
            set_pair_sp(gb, y >> 1, fetch16(gb));
            break;
        case 0x02: /* LD (BC),A and its likes */
        case 0x12:
            mem_write(gb, pair(gb, y >> 1), r[R_A]);
            break;
        case 0x0a:
        case 0x1a:
            r[R_A] = mem_read(gb, pair(gb, y >> 1));
            break;
        case 0x22: /* LD (HL+),A and its likes */
        case 0x32:
            addr = HL(gb);
            set_pair(gb, 2, (uint16_t)(op == 0x22 ? addr + 1 : addr - 1));
            mem_write(gb, addr, r[R_A]);
            break;
        case 0x2a:
        case 0x3a:
            addr = HL(gb);
            set_pair(gb, 2, (uint16_t)(op == 0x2a ? addr + 1 : addr - 1));
            r[R_A] = mem_read(gb, addr);
            break;
        EVERY_16(0x03): /* INC rr */
            set_pair_sp(gb, y >> 1, (uint16_t)(pair_sp(gb, y >> 1) + 1));
            tick(gb);
            break;
        EVERY_16(0x0b): /* DEC rr */
            set_pair_sp(gb, y >> 1, (uint16_t)(pair_sp(gb, y >> 1) - 1));
            tick(gb);
            break;
        EVERY_8(0x04): /* INC r */
            v = (uint8_t)(get(gb, y) + 1);
            r[R_F] = (r[R_F] & C) | zero(v) | (v & 0x0f ? 0 : H);
            set(gb, y, v);
            break;
        EVERY_8(0x05): /* DEC r */
            v = (uint8_t)(get(gb, y) - 1);
            r[R_F] = (r[R_F] & C) | N | zero(v) | ((v & 0x0f) == 0x0f ? H : 0);
            set(gb, y, v);
            break;
        EVERY_8(0x06): /* LD r,d8 */
            v = fetch(gb);
            set(gb, y, v);
            break;
        case 0x07: /* RLCA, RRCA, RLA, RRA: Z is always clear. */
        case 0x0f:
        case 0x17:
        case 0x1f:
            r[R_A] = rotate(gb, y, r[R_A]);
            r[R_F] &= C;
            break;
        case 0x08: /* LD (a16),SP */
            addr = fetch16(gb);
            mem_write(gb, addr, (uint8_t)gb->sp);
            mem_write(gb, (uint16_t)(addr + 1), (uint8_t)(gb->sp >> 8));
            break;
        EVERY_16(0x09): { /* ADD HL,rr */
            uint32_t hl = HL(gb), other = pair_sp(gb, y >> 1), sum = hl + other;
            r[R_F] = (uint8_t)((r[R_F] & Z) | ((hl ^ other ^ sum) >> 12 & 1) << 5 |
                               (sum >> 16) << 4);
            set_pair(gb, 2, (uint16_t)sum);
            tick(gb);
            break;
        }
        case 0x18: /* JR e */
        case 0x20:
        case 0x28:
        case 0x30:
        case 0x38:
            v = fetch(gb);
            if (op == 0x18 || condition(gb, y & 3)) {
                gb->pc = (uint16_t)(gb->pc + (int8_t)v);
                tick(gb);
            }
            break;
        case 0x27:
            daa(gb);
            break;
        case 0x2f: /* CPL */
            r[R_A] = (uint8_t)~r[R_A];
            r[R_F] |= N | H;
            break;
        case 0x37: /* SCF */
            r[R_F] = (r[R_F] & Z) | C;
            break;
        case 0x3f: /* CCF */
            r[R_F] = (r[R_F] & (Z | C)) ^ C;
            break;
        case 0x40: /* LD B,B */
            gb->breakpoint = true;
            break;
        case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x47: /* LD r,r' */
        case 0x48: case 0x49: case 0x4a: case 0x4b: case 0x4c: case 0x4d: case 0x4f:
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x57:
        case 0x58: case 0x59: case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x5f:
        case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x67:
        case 0x68: case 0x69: case 0x6a: case 0x6b: case 0x6c: case 0x6d: case 0x6f:
        case 0x78: case 0x79: case 0x7a: case 0x7b: case 0x7c: case 0x7d: case 0x7f:
            r[y] = r[z];
            break;
        case 0x46: case 0x4e: case 0x56: case 0x5e: case 0x66: case 0x6e: case 0x7e:
            r[y] = mem_read(gb, HL(gb)); /* LD r,(HL) */
            break;
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x77:
            mem_write(gb, HL(gb), r[z]); /* LD (HL),r */
            break;
        default: /* 80-BF: ALU A,r */
            alu(gb, y, get(gb, z));
            break;
        EVERY_8(0xc6): /* ALU A,d8 */
            v = fetch(gb);
            alu(gb, y, v);
            break;
        case 0xc0: /* RET cc */
        case 0xc8:
        case 0xd0:
        case 0xd8:
            tick(gb);
            if (condition(gb, y)) {
                gb->pc = pop(gb);
                tick(gb);
            }
            break;
        case 0xc1: /* POP rr */
        case 0xd1:
        case 0xe1:
            set_pair(gb, y >> 1, pop(gb));
            break;
        case 0xf1:
            addr = pop(gb);
            r[R_A] = (uint8_t)(addr >> 8);
            r[R_F] = addr & 0xf0;
            break;
        case 0xc2: /* JP a16 */
        case 0xca:
        case 0xd2:
        case 0xda:
        case 0xc3:
            addr = fetch16(gb);
            if (op == 0xc3 || condition(gb, y)) {
                gb->pc = addr;
                tick(gb);
            }
            break;
        case 0xc4: /* CALL a16 */
        case 0xcc:
        case 0xd4:
        case 0xdc:
        case 0xcd:
            addr = fetch16(gb);
            if (op == 0xcd || condition(gb, y)) {
                tick(gb);
                push(gb, gb->pc);
                gb->pc = addr;
            }
            break;
        case 0xc5: /* PUSH rr */
        case 0xd5:
        case 0xe5:
            tick(gb);
            push(gb, pair(gb, y >> 1));
            break;
        case 0xf5:
            tick(gb);
            push(gb, (uint16_t)(r[R_A] << 8 | r[R_F]));
            break;
        EVERY_8(0xc7): /* RST */
            tick(gb);
            push(gb, gb->pc);
            gb->pc = op & 0x38;
            break;
        case 0xc9: /* RET, RETI */
        case 0xd9:
            gb->pc = pop(gb);
            tick(gb);
            if (op == 0xd9) {
                gb->ime = 1;
                attend(gb);
            }
            break;
        case 0xcb:
            prefixed(gb);
            break;
        case 0xe0: /* LDH */
            addr = 0xff00 | fetch(gb);
            mem_write(gb, addr, r[R_A]);
            break;
        case 0xf0:
            addr = 0xff00 | fetch(gb);
            r[R_A] = mem_read(gb, addr);
            break;
        case 0xe2:
            mem_write(gb, 0xff00 | r[R_C], r[R_A]);
            break;
        case 0xf2:
            r[R_A] = mem_read(gb, 0xff00 | r[R_C]);
            break;
        case 0xe8: /* ADD SP,e */
            addr = sp_plus(gb);
            tick(gb);
            tick(gb);
            gb->sp = addr;
            break;
        case 0xf8: /* LD HL,SP+e */
            addr = sp_plus(gb);
            tick(gb);
            set_pair(gb, 2, addr);
            break;
        case 0xe9: /* JP HL */
            gb->pc = HL(gb);
            break;
        case 0xf9: /* LD SP,HL */
            gb->sp = HL(gb);
            tick(gb);
            break;
        case 0xea: /* LD (a16),A */
            addr = fetch16(gb);
            mem_write(gb, addr, r[R_A]);
            break;
        case 0xfa:
            addr = fetch16(gb);
            r[R_A] = mem_read(gb, addr);
            break;
        case 0xf3: /* DI */
            gb->ime = gb->ime_next = 0;
            attend(gb);
            break;
        case 0xfb: /* EI: from the instruction after the next. */
            if (!gb->ime && !gb->ime_next)
                gb->ime_next = 2;
            attend(gb);
            break;
        case 0xd3: case 0xdb: case 0xdd: case 0xe3: case 0xe4: case 0xeb: case 0xec:
        case 0xed: case 0xf4: case 0xfc: case 0xfd:
            /* The chip has no such instruction and hangs. */
            gb->locked = true;
            attend(gb);
            break;
        }
    }
}
