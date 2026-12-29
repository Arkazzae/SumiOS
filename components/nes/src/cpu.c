/* Ricoh 2A03. Address arithmetic wraps at 16 bits, including the program
 * counter. Decimal is a stored flag and has no effect on the ALU. */
#include "nes_internal.h"

enum { C = 1, Z = 2, I = 4, D = 8, B = 16, U = 32, V = 64, N = 128 };

static uint8_t input(nes_t *n, uint16_t addr)
{
    if (addr < 0x4000)
        return nes_port_read(n, addr & 7);
    if (addr == 0x4015)
        return nes_sound_status(n);
    if (addr == 0x4016) {
        uint8_t bit = (n->strobe ? n->buttons : n->shift) & 1;
        if (!n->strobe)
            n->shift = (n->shift >> 1) | 0x80;
        return 0x40 | bit;
    }
    if (addr == 0x4017)
        return 0x40;
    if (addr >= 0x6000 && !n->protect)
        return n->sram[addr & 8191];
    return (uint8_t)(addr >> 8);
}

static inline uint8_t read8(nes_t *n, uint16_t addr)
{
    if (addr >= 0x8000)
        return n->prg[addr >> 13 & 3][addr & 0x1fff];
    if (addr < 0x2000)
        return n->ram[addr & 0x7ff];
    return input(n, addr);
}

static void write8(nes_t *n, uint16_t addr, uint8_t v)
{
    if (addr < 0x2000)
        n->ram[addr & 0x7ff] = v;
    else if (addr < 0x4000)
        nes_port_write(n, addr & 7, v);
    else if (addr == 0x4014) {
        for (int j = 0; j < 256; j++)
            n->sprites[n->oam++] = read8(n, (uint16_t)(v * 256 + j));
        n->marked = 0;
        unsigned stall = 513 + (n->cycles & 1);
        n->cycles += stall;
        n->dot += (int)stall * 3;
    } else if (addr == 0x4016) {
        if (n->strobe || (v & 1))
            n->shift = n->buttons;
        n->strobe = (v & 1) != 0;
    } else if (addr < 0x4018)
        nes_sound_write(n, addr, v);
    else if (addr >= 0x8000)
        nes_banks(n, addr, v);
    else if (addr >= 0x6000 && !n->protect && !n->read_only)
        n->sram[addr & 8191] = v;
}

static inline void flags(nes_t *n, uint8_t v)
{
    n->flags = (n->flags & ~(N | Z)) | (v & N) | (v ? 0 : Z);
}

static inline void flag(nes_t *n, unsigned bit, bool set)
{
    n->flags = (uint8_t)((n->flags & ~bit) | (set ? bit : 0));
}

static void compare(nes_t *n, uint8_t a, uint8_t b)
{
    flag(n, C, a >= b);
    flags(n, (uint8_t)(a - b));
}

static void add(nes_t *n, uint8_t v)
{
    unsigned sum = n->a + v + (n->flags & C);
    flag(n, C, sum > 255);
    flag(n, V, ((sum ^ n->a) & ~(v ^ n->a) & 128) != 0);
    n->a = (uint8_t)sum;
    flags(n, n->a);
}

static inline void push(nes_t *n, uint8_t v)
{
    n->ram[256 + n->sp--] = v;
}

static inline uint8_t pull(nes_t *n)
{
    return n->ram[256 + ++n->sp];
}

static void interrupt(nes_t *n, uint16_t vector, bool brk)
{
    push(n, (uint8_t)(n->pc >> 8));
    push(n, (uint8_t)n->pc);
    push(n, n->flags | (brk ? B : 0));
    n->flags |= I;
    n->pc = (uint16_t)(read8(n, vector) | (read8(n, vector + 1) << 8));
}

static inline uint8_t fetch(nes_t *n)
{
    return read8(n, n->pc++);
}

static inline uint16_t word(nes_t *n)
{
    uint8_t low = fetch(n);
    return (uint16_t)(low | (fetch(n) << 8));
}

static inline uint16_t indirect(nes_t *n, uint16_t addr)
{
    /* The high byte wraps inside the page, even for an indirect JMP. */
    uint8_t lo = read8(n, addr);
    return (uint16_t)(lo | (read8(n, (addr & 0xff00) | ((addr + 1) & 255)) << 8));
}

enum {
    BRK, ORA, KIL, SLO, NOP, ASL, PHP, ANC, BRA, CLC, JSR, AND, RLA, BIT, ROL, PLP, SEC,
    RTI, EOR, SRE, LSR, PHA, ALR, JMP, CLI, RTS, ADC, RRA, ROR, PLA, ARR, SEI, STA, SAX,
    STY, STX, DEY, TXA, XAA, TYA, TXS, LDY, LDA, LDX, LAX, TAY, TAX, CLV, TSX, LAS, CPY,
    CMP, DCP, DEC, INY, DEX, AXS, CLD, CPX, SBC, ISC, INC, INX, SED
};

/* The indexed modes ending in P add one cycle on crossing a page. An unstable
 * store is consumed as a NOP. The CPU stop opcodes end the session. */
enum { IMP, ACC, IMM, ZP, ZX, ZY, ABS, AX, AXP, AY, AYP, IND, IX, IY, IYP, REL };
static const struct { uint8_t op, mode, cost; } instructions[256] = {
    /* 00 */
    {BRK,IMP,7},{ORA,IX,6},{KIL,IMP,2},{SLO,IX,8},{NOP,ZP,3},{ORA,ZP,3},{ASL,ZP,5},{SLO,ZP,5},
    {PHP,IMP,3},{ORA,IMM,2},{ASL,ACC,2},{ANC,IMM,2},{NOP,ABS,4},{ORA,ABS,4},{ASL,ABS,6},{SLO,ABS,6},
    {BRA,REL,2},{ORA,IYP,5},{KIL,IMP,2},{SLO,IY,8},{NOP,ZX,4},{ORA,ZX,4},{ASL,ZX,6},{SLO,ZX,6},
    {CLC,IMP,2},{ORA,AYP,4},{NOP,IMP,2},{SLO,AY,7},{NOP,AXP,4},{ORA,AXP,4},{ASL,AX,7},{SLO,AX,7},
    /* 20 */
    {JSR,ABS,6},{AND,IX,6},{KIL,IMP,2},{RLA,IX,8},{BIT,ZP,3},{AND,ZP,3},{ROL,ZP,5},{RLA,ZP,5},
    {PLP,IMP,4},{AND,IMM,2},{ROL,ACC,2},{ANC,IMM,2},{BIT,ABS,4},{AND,ABS,4},{ROL,ABS,6},{RLA,ABS,6},
    {BRA,REL,2},{AND,IYP,5},{KIL,IMP,2},{RLA,IY,8},{NOP,ZX,4},{AND,ZX,4},{ROL,ZX,6},{RLA,ZX,6},
    {SEC,IMP,2},{AND,AYP,4},{NOP,IMP,2},{RLA,AY,7},{NOP,AXP,4},{AND,AXP,4},{ROL,AX,7},{RLA,AX,7},
    /* 40 */
    {RTI,IMP,6},{EOR,IX,6},{KIL,IMP,2},{SRE,IX,8},{NOP,ZP,3},{EOR,ZP,3},{LSR,ZP,5},{SRE,ZP,5},
    {PHA,IMP,3},{EOR,IMM,2},{LSR,ACC,2},{ALR,IMM,2},{JMP,ABS,3},{EOR,ABS,4},{LSR,ABS,6},{SRE,ABS,6},
    {BRA,REL,2},{EOR,IYP,5},{KIL,IMP,2},{SRE,IY,8},{NOP,ZX,4},{EOR,ZX,4},{LSR,ZX,6},{SRE,ZX,6},
    {CLI,IMP,2},{EOR,AYP,4},{NOP,IMP,2},{SRE,AY,7},{NOP,AXP,4},{EOR,AXP,4},{LSR,AX,7},{SRE,AX,7},
    /* 60 */
    {RTS,IMP,6},{ADC,IX,6},{KIL,IMP,2},{RRA,IX,8},{NOP,ZP,3},{ADC,ZP,3},{ROR,ZP,5},{RRA,ZP,5},
    {PLA,IMP,4},{ADC,IMM,2},{ROR,ACC,2},{ARR,IMM,2},{JMP,IND,5},{ADC,ABS,4},{ROR,ABS,6},{RRA,ABS,6},
    {BRA,REL,2},{ADC,IYP,5},{KIL,IMP,2},{RRA,IY,8},{NOP,ZX,4},{ADC,ZX,4},{ROR,ZX,6},{RRA,ZX,6},
    {SEI,IMP,2},{ADC,AYP,4},{NOP,IMP,2},{RRA,AY,7},{NOP,AXP,4},{ADC,AXP,4},{ROR,AX,7},{RRA,AX,7},
    /* 80 */
    {NOP,IMM,2},{STA,IX,6},{NOP,IMM,2},{SAX,IX,6},{STY,ZP,3},{STA,ZP,3},{STX,ZP,3},{SAX,ZP,3},
    {DEY,IMP,2},{NOP,IMM,2},{TXA,IMP,2},{XAA,IMM,2},{STY,ABS,4},{STA,ABS,4},{STX,ABS,4},{SAX,ABS,4},
    {BRA,REL,2},{STA,IY,6},{KIL,IMP,2},{NOP,IY,6},{STY,ZX,4},{STA,ZX,4},{STX,ZY,4},{SAX,ZY,4},
    {TYA,IMP,2},{STA,AY,5},{TXS,IMP,2},{NOP,AY,5},{NOP,AX,5},{STA,AX,5},{NOP,AY,5},{NOP,AY,5},
    /* a0 */
    {LDY,IMM,2},{LDA,IX,6},{LDX,IMM,2},{LAX,IX,6},{LDY,ZP,3},{LDA,ZP,3},{LDX,ZP,3},{LAX,ZP,3},
    {TAY,IMP,2},{LDA,IMM,2},{TAX,IMP,2},{LAX,IMM,2},{LDY,ABS,4},{LDA,ABS,4},{LDX,ABS,4},{LAX,ABS,4},
    {BRA,REL,2},{LDA,IYP,5},{KIL,IMP,2},{LAX,IYP,5},{LDY,ZX,4},{LDA,ZX,4},{LDX,ZY,4},{LAX,ZY,4},
    {CLV,IMP,2},{LDA,AYP,4},{TSX,IMP,2},{LAS,AYP,4},{LDY,AXP,4},{LDA,AXP,4},{LDX,AYP,4},{LAX,AYP,4},
    /* c0 */
    {CPY,IMM,2},{CMP,IX,6},{NOP,IMM,2},{DCP,IX,8},{CPY,ZP,3},{CMP,ZP,3},{DEC,ZP,5},{DCP,ZP,5},
    {INY,IMP,2},{CMP,IMM,2},{DEX,IMP,2},{AXS,IMM,2},{CPY,ABS,4},{CMP,ABS,4},{DEC,ABS,6},{DCP,ABS,6},
    {BRA,REL,2},{CMP,IYP,5},{KIL,IMP,2},{DCP,IY,8},{NOP,ZX,4},{CMP,ZX,4},{DEC,ZX,6},{DCP,ZX,6},
    {CLD,IMP,2},{CMP,AYP,4},{NOP,IMP,2},{DCP,AY,7},{NOP,AXP,4},{CMP,AXP,4},{DEC,AX,7},{DCP,AX,7},
    /* e0 */
    {CPX,IMM,2},{SBC,IX,6},{NOP,IMM,2},{ISC,IX,8},{CPX,ZP,3},{SBC,ZP,3},{INC,ZP,5},{ISC,ZP,5},
    {INX,IMP,2},{SBC,IMM,2},{NOP,IMP,2},{SBC,IMM,2},{CPX,ABS,4},{SBC,ABS,4},{INC,ABS,6},{ISC,ABS,6},
    {BRA,REL,2},{SBC,IYP,5},{KIL,IMP,2},{ISC,IY,8},{NOP,ZX,4},{SBC,ZX,4},{INC,ZX,6},{ISC,ZX,6},
    {SED,IMP,2},{SBC,AYP,4},{NOP,IMP,2},{ISC,AY,7},{NOP,AXP,4},{SBC,AXP,4},{INC,AX,7},{ISC,AX,7},
};

void nes_cpu(nes_t *n, int end)
{
    while (n->dot < end && !n->jam) {
        if (n->nmi || ((n->irq || n->mmc3.pending) && !(n->flags & I))) {
            interrupt(n, n->nmi ? 0xfffa : 0xfffe, false);
            n->nmi = false;
            n->dot += 21;
            n->cycles += 7;
            continue;
        }
        unsigned code = fetch(n);
        unsigned mode = instructions[code].mode, op = instructions[code].op;
        int cost = instructions[code].cost;
        uint16_t addr = 0, base;
        uint8_t v, c;
        switch (mode) {
        case IMP: case ACC: break;
        case IMM: addr = n->pc++; break;
        case ZP: addr = fetch(n); break;
        case ZX: addr = (uint8_t)(fetch(n) + n->x); break;
        case ZY: addr = (uint8_t)(fetch(n) + n->y); break;
        case ABS: addr = word(n); break;
        case AX: case AXP: case AY: case AYP: case IY: case IYP:
            base = mode == IY || mode == IYP ? indirect(n, fetch(n)) : word(n);
            addr = (uint16_t)(base + (mode == AX || mode == AXP ? n->x : n->y));
            if ((mode == AXP || mode == AYP || mode == IYP) && ((base ^ addr) & 0xff00))
                cost++;
            break;
        case IND: addr = indirect(n, word(n)); break;
        case IX: addr = indirect(n, (uint8_t)(fetch(n) + n->x)); break;
        case REL: {
            static const uint8_t bits[] = {N, V, C, Z};
            int jump = (int8_t)fetch(n);
            addr = (uint16_t)(n->pc + jump);
            if (!!(n->flags & bits[code >> 6]) == !!(code & 32)) {
                cost += 1 + (((n->pc ^ addr) & 0xff00) != 0);
                n->pc = addr;
            }
            break;
        }
        }
        n->dot += 3 * cost;
        n->cycles += (unsigned)cost;
        switch (op) {
        case NOP: case BRA: break;
        case KIL: n->jam = true; break;
        case BRK:
            n->pc++;
            interrupt(n, 0xfffe, true);
            break;
        case JSR:
            n->pc--;
            push(n, (uint8_t)(n->pc >> 8));
            push(n, (uint8_t)n->pc);
            n->pc = addr;
            break;
        case JMP: n->pc = addr; break;
        case RTS: case RTI:
            if (op == RTI)
                n->flags = (pull(n) | U) & ~B;
            v = pull(n);
            n->pc = (uint16_t)((v | (pull(n) << 8)) + (op == RTS));
            break;
        case PHP: push(n, n->flags | B); break;
        case PLP: n->flags = (pull(n) | U) & ~B; break;
        case PHA: push(n, n->a); break;
        case PLA: flags(n, n->a = pull(n)); break;
        case CLC: n->flags &= ~C; break;
        case SEC: n->flags |= C; break;
        case SEI: n->flags |= I; break;
        case CLI: n->flags &= ~I; break;
        case SED: n->flags |= D; break;
        case CLD: n->flags &= ~D; break;
        case CLV: n->flags &= ~V; break;
        case TAX: flags(n, n->x = n->a); break;
        case TAY: flags(n, n->y = n->a); break;
        case TXA: flags(n, n->a = n->x); break;
        case TYA: flags(n, n->a = n->y); break;
        case TSX: flags(n, n->x = n->sp); break;
        case TXS: n->sp = n->x; break;
        case INX: flags(n, ++n->x); break;
        case INY: flags(n, ++n->y); break;
        case DEX: flags(n, --n->x); break;
        case DEY: flags(n, --n->y); break;
        case LDA: flags(n, n->a = read8(n, addr)); break;
        case LDX: flags(n, n->x = read8(n, addr)); break;
        case LDY: flags(n, n->y = read8(n, addr)); break;
        case LAX: flags(n, n->a = n->x = read8(n, addr)); break;
        case LAS: flags(n, n->a = n->x = n->sp &= read8(n, addr)); break;
        case STA: write8(n, addr, n->a); break;
        case STX: write8(n, addr, n->x); break;
        case STY: write8(n, addr, n->y); break;
        case SAX: write8(n, addr, n->a & n->x); break;
        case ADC: add(n, read8(n, addr)); break;
        case SBC: add(n, read8(n, addr) ^ 255); break;
        case ORA: flags(n, n->a |= read8(n, addr)); break;
        case AND: flags(n, n->a &= read8(n, addr)); break;
        case EOR: flags(n, n->a ^= read8(n, addr)); break;
        case CMP: compare(n, n->a, read8(n, addr)); break;
        case CPX: compare(n, n->x, read8(n, addr)); break;
        case CPY: compare(n, n->y, read8(n, addr)); break;
        case BIT:
            v = read8(n, addr);
            n->flags = (n->flags & ~(N | V | Z)) | (v & (N | V)) | ((n->a & v) ? 0 : Z);
            break;
        case ANC:
            flags(n, n->a &= read8(n, addr));
            flag(n, C, n->a & N);
            break;
        case ALR:
            v = n->a & read8(n, addr);
            flag(n, C, v & 1);
            flags(n, n->a = v >> 1);
            break;
        case ARR:
            v = n->a & read8(n, addr);
            flags(n, n->a = (v >> 1) | ((n->flags & C) << 7));
            flag(n, C, n->a & 64);
            flag(n, V, (n->a ^ (n->a << 1)) & 64);
            break;
        case XAA: flags(n, n->a = n->x & read8(n, addr)); break;
        case AXS:
            v = read8(n, addr);
            flag(n, C, (n->x & n->a) >= v);
            flags(n, n->x = (uint8_t)((n->x & n->a) - v));
            break;
        default: /* Shifts, increments and their combined ALU forms. */
            v = mode == ACC ? n->a : read8(n, addr);
            c = n->flags & C;
            switch (op) {
            case INC: case ISC: v++; break;
            case DEC: case DCP: v--; break;
            case ASL: case SLO: case ROL: case RLA:
                flag(n, C, v & 128);
                v = (uint8_t)((v << 1) | (op == ROL || op == RLA ? c : 0));
                break;
            default:
                flag(n, C, v & 1);
                v = (v >> 1) | (op == ROR || op == RRA ? c << 7 : 0);
                break;
            }
            if (mode == ACC)
                n->a = v;
            else
                write8(n, addr, v);
            switch (op) {
            case SLO: flags(n, n->a |= v); break;
            case RLA: flags(n, n->a &= v); break;
            case SRE: flags(n, n->a ^= v); break;
            case RRA: add(n, v); break;
            case ISC: add(n, v ^ 255); break;
            case DCP: compare(n, n->a, v); break;
            default: flags(n, v); break;
            }
            break;
        }
    }
}
