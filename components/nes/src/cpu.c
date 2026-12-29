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
        const uint8_t *from = v < 0x20 ? n->ram + (v & 7) * 256
                              : v >= 0x80 ? n->prg[v >> 5 & 3] + (v & 31) * 256 : NULL;
        if (from && !n->oam)
            memcpy(n->sprites, from, 256);
        else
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

/* The opcodes that Ricoh did not document, one at a time. The registers are
 * in the console. pc is after the opcode. */
static __attribute__((noinline)) void unofficial(nes_t *n, unsigned code)
{
    unsigned mode = instructions[code].mode, op = instructions[code].op;
    int cost = instructions[code].cost;
    uint16_t addr = 0, base;
    uint8_t v, c;
    switch (mode) {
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
    case IX: addr = indirect(n, (uint8_t)(fetch(n) + n->x)); break;
    default: break;
    }
    n->dot += 3 * cost;
    n->cycles += (unsigned)cost;
    switch (op) {
    case NOP: break;
    case KIL: n->jam = true; break;
    case LAX: flags(n, n->a = n->x = read8(n, addr)); break;
    case LAS: flags(n, n->a = n->x = n->sp &= read8(n, addr)); break;
    case SAX: write8(n, addr, n->a & n->x); break;
    case SBC: add(n, read8(n, addr) ^ 255); break;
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
    default: /* A shift or an increment in memory, then an ALU operation. */
        v = read8(n, addr);
        c = n->flags & C;
        switch (op) {
        case ISC: v++; break;
        case DCP: v--; break;
        case SLO: case RLA:
            flag(n, C, v & 128);
            v = (uint8_t)((v << 1) | (op == RLA ? c : 0));
            break;
        default:
            flag(n, C, v & 1);
            v = (v >> 1) | (op == RRA ? c << 7 : 0);
            break;
        }
        write8(n, addr, v);
        switch (op) {
        case SLO: flags(n, n->a |= v); break;
        case RLA: flags(n, n->a &= v); break;
        case SRE: flags(n, n->a ^= v); break;
        case RRA: add(n, v); break;
        case ISC: add(n, v ^ 255); break;
        default: compare(n, n->a, v); break;
        }
        break;
    }
}

/* Reads outside RAM and the program. dot is when the byte is asked for. */
static __attribute__((noinline)) unsigned peek(nes_t *n, unsigned addr, int dot)
{
    if (addr >= 0x6000 && !n->protect)
        return n->sram[addr & 8191];
    n->dot = dot;
    return input(n, (uint16_t)addr);
}

/* Games wait for the picture in a loop that reads one place and jumps back.
 * If the code from p to the jump at end only loads, compares and masks, a
 * second pass changes nothing and every further one is the same. Returns the
 * cycles of one pass with the jump, or 0. PORT is added when the loop reads the
 * PPU status, which can change when sprite 0 is hit. */
enum { PORT = 256 };
static __attribute__((noinline)) int waiting(const uint8_t *p, const uint8_t *end)
{
    int cost = 3, port = 0;
    for (int i = 0; p < end; i++) {
        unsigned code = p[0], mode;
        bool load = false;
        switch (code) {
        case 0xa4: case 0xa5: case 0xa6: case 0xac: case 0xad: case 0xae:
        case 0x24: case 0x2c:
            load = true;
            break;
        case 0x05: case 0x25: case 0xc4: case 0xc5: case 0xe4:
        case 0x09: case 0x29: case 0xc0: case 0xc9: case 0xe0:
        case 0x0d: case 0x2d: case 0xcc: case 0xcd: case 0xec:
            break;
        default:
            return 0;
        }
        mode = instructions[code].mode;
        cost += instructions[code].cost;
        if (mode == ABS) {
            unsigned addr = p[1] | p[2] << 8;
            if (addr == 0x2002)
                port = PORT;
            else if (addr >= 0x2000)
                return 0;
        }
        p += mode == ABS ? 3 : 2;
        /* Two steps are enough, and the first of two must not depend on A, X or Y. */
        if (i > 1 || (!i && !load && p < end))
            return 0;
    }
    return p == end ? cost + port : 0;
}

#define PACK() (f | c | (ov >> 1 & V) | (nz & 0x180 ? N : 0) | (nz & 255 ? 0 : Z))
#define UNPACK(value)                                                              \
    do {                                                                           \
        unsigned bits_ = (value);                                                  \
        f = bits_ & (I | D | U);                                                   \
        c = bits_ & C;                                                             \
        ov = bits_ << 1;                                                           \
        nz = (bits_ & N) << 1 | (bits_ & Z ? 0 : 1);                               \
    } while (0)
#define PUSH(value) (n->ram[256 + sp] = (uint8_t)(value), sp = (sp - 1) & 255)
#define PULL() (sp = (sp + 1) & 255, n->ram[256 + sp])
/* The address of the next byte of code. */
#define HERE() ((uint16_t)((uintptr_t)p - origin))
/* When the current instruction ends. */
#define DOT() (stop - 3 * left)
#define NEXT()                                                                     \
    do {                                                                           \
        if (__builtin_expect(left <= 0, 0))                                        \
            goto late;                                                             \
        if (__builtin_expect(p >= limit, 0))                                       \
            goto edge;                                                             \
        code = *p++;                                                               \
        goto *start[code];                                                         \
    } while (0)
#define END(cost)                                                                  \
    do {                                                                           \
        left -= (cost);                                                            \
        NEXT();                                                                    \
    } while (0)
#define READ()                                                                     \
    (addr & 0x8000 ? n->prg[addr >> 13 & 3][addr & 0x1fff]                         \
     : addr < 0x2000 ? n->ram[addr & 0x7ff] : peek(n, addr, DOT()))
#define ZERO_PAGE(at) (n->ram[(at) & 255] | n->ram[((at) + 1) & 255] << 8)

/* Each opcode has a place in start. Most work out an address or a value there
 * and share the rest through after. Code is read through p, a pointer into
 * the mapped page. limit is two bytes before the end of the page, so that a
 * whole instruction lies below it. Time is kept as the CPU cycles left. */
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("no-crossjumping", "no-gcse", "no-tree-pre")))
#endif
void nes_cpu(nes_t *n, int end)
{
    enum { ORA_, AND_, EOR_, ADC_, BIT_, LDA_, CMP_, SBC_, SHIFT_ };
    enum { LDX_ = 12, LDY_, CPX_ = 16, CPY_ };
    static const void *const start[256] = {
        &&brk, &&alu_ix, &&odd, &&odd, &&odd, &&alu_zp, &&mod_zp, &&odd,
        &&php, &&alu_imm, &&asl_a, &&odd, &&odd, &&alu_abs, &&mod_abs, &&odd,
        &&bpl, &&alu_iy, &&odd, &&odd, &&odd, &&alu_zx, &&mod_zx, &&odd,
        &&clc, &&alu_ay, &&odd, &&odd, &&odd, &&alu_ax, &&mod_ax, &&odd,
        &&jsr, &&alu_ix, &&odd, &&odd, &&bit_zp, &&alu_zp, &&mod_zp, &&odd,
        &&plp, &&alu_imm, &&rol_a, &&odd, &&bit_abs, &&alu_abs, &&mod_abs, &&odd,
        &&bmi, &&alu_iy, &&odd, &&odd, &&odd, &&alu_zx, &&mod_zx, &&odd,
        &&sec, &&alu_ay, &&odd, &&odd, &&odd, &&alu_ax, &&mod_ax, &&odd,
        &&rti, &&alu_ix, &&odd, &&odd, &&odd, &&alu_zp, &&mod_zp, &&odd,
        &&pha, &&alu_imm, &&lsr_a, &&odd, &&jmp, &&alu_abs, &&mod_abs, &&odd,
        &&bvc, &&alu_iy, &&odd, &&odd, &&odd, &&alu_zx, &&mod_zx, &&odd,
        &&cli, &&alu_ay, &&odd, &&odd, &&odd, &&alu_ax, &&mod_ax, &&odd,
        &&rts, &&alu_ix, &&odd, &&odd, &&odd, &&alu_zp, &&mod_zp, &&odd,
        &&pla, &&alu_imm, &&ror_a, &&odd, &&jmp_ind, &&alu_abs, &&mod_abs, &&odd,
        &&bvs, &&alu_iy, &&odd, &&odd, &&odd, &&alu_zx, &&mod_zx, &&odd,
        &&sei, &&alu_ay, &&odd, &&odd, &&odd, &&alu_ax, &&mod_ax, &&odd,
        &&odd, &&sta_ix, &&odd, &&odd, &&sty_zp, &&sta_zp, &&stx_zp, &&odd,
        &&dey, &&odd, &&txa, &&odd, &&sty_abs, &&sta_abs, &&stx_abs, &&odd,
        &&bcc, &&sta_iy, &&odd, &&odd, &&sty_zx, &&sta_zx, &&stx_zy, &&odd,
        &&tya, &&sta_ay, &&txs, &&odd, &&odd, &&sta_ax, &&odd, &&odd,
        &&ldy_imm, &&alu_ix, &&ldx_imm, &&odd, &&ldy_zp, &&lda_zp, &&ldx_zp, &&odd,
        &&tay, &&lda_imm, &&tax, &&odd, &&ldy_abs, &&lda_abs, &&ldx_abs, &&odd,
        &&bcs, &&lda_iy, &&odd, &&odd, &&ldy_zx, &&lda_zx, &&ldx_zy, &&odd,
        &&clv, &&lda_ay, &&tsx, &&odd, &&ldy_ax, &&lda_ax, &&ldx_ay, &&odd,
        &&cpy_imm, &&alu_ix, &&odd, &&odd, &&cpy_zp, &&alu_zp, &&mod_zp, &&odd,
        &&iny, &&cmp_imm, &&dex, &&odd, &&cpy_abs, &&alu_abs, &&mod_abs, &&odd,
        &&bne, &&alu_iy, &&odd, &&odd, &&odd, &&alu_zx, &&mod_zx, &&odd,
        &&cld, &&alu_ay, &&odd, &&odd, &&odd, &&alu_ax, &&mod_ax, &&odd,
        &&cpx_imm, &&alu_ix, &&odd, &&odd, &&cpx_zp, &&alu_zp, &&mod_zp, &&odd,
        &&inx, &&alu_imm, &&nop, &&odd, &&cpx_abs, &&alu_abs, &&mod_abs, &&odd,
        &&beq, &&alu_iy, &&odd, &&odd, &&odd, &&alu_zx, &&mod_zx, &&odd,
        &&sed, &&alu_ay, &&odd, &&odd, &&odd, &&alu_ax, &&mod_ax, &&odd,
    };
    /* The first eight stand in the order of the top three bits of their opcodes,
     * and so do the shifts and the steps from SHIFT_ on. */
    static const void *const after[18] = {
        &&ora, &&and, &&eor, &&adc, &&bit, &&lda, &&cmp, &&sbc,
        &&asl, &&rol, &&lsr, &&ror, &&ldx, &&ldy, &&dec, &&inc, &&cpx, &&cpy,
    };
    if (n->dot >= end || n->jam)
        return;
    int left = (end - n->dot + 2) / 3;
    const int stop = n->dot + 3 * left;
    const uint32_t done = n->cycles + (uint32_t)left;
    const uint8_t *p, *limit, *tail, *seen = NULL, *dull = NULL;
    uintptr_t origin;
    unsigned a, x, y, sp, f, c, nz, ov, code, addr = 0, v = 0, pc, to = 0;
    int seen_left = 0, pass = 0, jump;
    uint8_t split[4];

load:
    a = n->a;
    x = n->x;
    y = n->y;
    sp = n->sp;
    pc = n->pc;
    UNPACK(n->flags);
    goto ask;

check: /* An interrupt may have become possible. */
    pc = HERE();
ask:
    if (left <= 0)
        goto leave;
    if (n->nmi || ((n->irq || n->mmc3.pending) && !(f & I))) {
        PUSH(pc >> 8);
        PUSH(pc);
        PUSH(PACK());
        const uint8_t *vector = n->prg[3] + (n->nmi ? 0x1ffa : 0x1ffe);
        pc = vector[0] | vector[1] << 8;
        f |= I;
        n->nmi = false;
        n->idle = 0;
        left -= 7;
    } else if (n->idle) /* Nothing but an interrupt ends the wait. */
        left -= (left - 1) / n->idle * n->idle;

land: /* Go on at pc, which may lie in another page. */
    if (left <= 0)
        goto leave;
    if (pc & 0x8000) {
        limit = n->prg[pc >> 13 & 3];
        p = limit + (pc & 0x1fff);
        limit += NES_PAGE - 2;
    } else if (pc < 0x2000) {
        p = n->ram + (pc & 0x7ff);
        limit = n->ram + sizeof n->ram - 2;
    } else if (pc >= 0x6000 && !n->protect) {
        p = n->sram + (pc & 0x1fff);
        limit = n->sram + NES_SRAM - 2;
    } else
        p = limit = NULL;
    if (p >= limit) { /* Between two pages, or code from a port. */
        static const uint8_t bytes[] = {1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 2, 2, 2, 2};
        n->dot = DOT();
        split[0] = read8(n, (uint16_t)pc);
        /* An unofficial opcode reads its own operand. A port must not be read twice. */
        int size = start[split[0]] == &&odd ? 1 : bytes[instructions[split[0]].mode];
        for (int i = 1; i < size; i++)
            split[i] = read8(n, (uint16_t)(pc + (unsigned)i));
        p = split;
        limit = NULL;
    }
    origin = (uintptr_t)p - pc;
    code = *p++;
    goto *start[code];

edge:
    pc = HERE();
    goto land;
late:
    pc = HERE();
leave:
    n->a = (uint8_t)a;
    n->x = (uint8_t)x;
    n->y = (uint8_t)y;
    n->sp = (uint8_t)sp;
    n->flags = (uint8_t)PACK();
    n->pc = (uint16_t)pc;
    n->dot = DOT();
    n->cycles = done - (uint32_t)left;
    return;

odd:
    n->a = (uint8_t)a;
    n->x = (uint8_t)x;
    n->y = (uint8_t)y;
    n->sp = (uint8_t)sp;
    n->flags = (uint8_t)PACK();
    n->pc = HERE();
    n->dot = DOT();
    n->cycles = done - (uint32_t)left;
    unofficial(n, code);
    if (n->jam)
        return;
    left = (int)(done - n->cycles);
    goto load;

    /* Branches. A taken one costs a cycle more, and one more into another page. */
bpl: if (nz & 0x180) goto pass_by; goto take;
bmi: if (nz & 0x180) goto take; goto pass_by;
bvc: if (ov & 128) goto pass_by; goto take;
bvs: if (ov & 128) goto take; goto pass_by;
bcc: if (c) goto pass_by; goto take;
bcs: if (c) goto take; goto pass_by;
beq: if (nz & 255) goto pass_by; goto take;
bne: if (nz & 255) goto take;
pass_by:
    p++;
    END(2);
take:
    jump = (int8_t)*p++;
    addr = (((uintptr_t)p - origin) & 255) + (unsigned)jump;
    tail = p;
    p += jump;
    left -= 3;
    if (addr & 256) {
        left--;
        goto edge;
    }
    if (jump >= -8 && jump <= -2) {
        to = 2;
        goto wait;
    }
    NEXT();
wait: /* A short way back, to bytes before tail is the jump itself. */
    if (tail == dull || !limit)
        NEXT();
    if (tail != seen) {
        pass = waiting(p, tail - to);
        if (!pass) {
            dull = tail;
            NEXT();
        }
        seen = tail;
    } else if (seen_left - left == (pass & (PORT - 1))) {
        /* One pass was made, so the next ones are all the same. */
        int cost = pass & (PORT - 1), until = 0;
        if (!(pass & PORT))
            n->idle = (uint8_t)cost;
        else if (n->hit && !(n->status & 64) && stop > n->hit)
            until = (stop - n->hit) / 3;
        if (left > until)
            left -= (left - until - 1) / cost * cost;
    }
    seen_left = left;
    NEXT();

jmp:
    addr = p[0] | p[1] << 8;
    p += 2;
    left -= 3;
    pc = HERE();
    jump = (int)(pc - addr);
    if (jump >= 3 && jump <= 9 && !((pc - 1) >> 8 ^ addr >> 8)) {
        tail = p;
        p -= jump;
        to = 3;
        goto wait;
    }
    pc = addr;
    goto land;
jmp_ind:
    addr = p[0] | p[1] << 8;
    n->dot = DOT();
    pc = indirect(n, (uint16_t)addr);
    left -= 5;
    goto land;
jsr:
    pc = p[0] | p[1] << 8;
    p++;
    addr = HERE();
    PUSH(addr >> 8);
    PUSH(addr);
    left -= 6;
    goto land;
rts:
    pc = PULL();
    pc = ((pc | PULL() << 8) + 1) & 0xffff;
    left -= 6;
    goto land;
rti:
    v = PULL();
    UNPACK(v | U);
    pc = PULL();
    pc |= PULL() << 8;
    left -= 6;
    goto ask;
brk:
    pc = (HERE() + 1) & 0xffff;
    PUSH(pc >> 8);
    PUSH(pc);
    PUSH(PACK() | B);
    f |= I;
    pc = n->prg[3][0x1ffe] | n->prg[3][0x1fff] << 8;
    left -= 7;
    goto land;
php: PUSH(PACK() | B); END(3);
plp:
    v = PULL();
    UNPACK(v | U);
    left -= 4;
    goto check;
pha: PUSH(a); END(3);
pla: a = nz = PULL(); END(4);

clc: c = 0; END(2);
sec: c = 1; END(2);
cli: f &= ~(unsigned)I; left -= 2; goto check;
sei: f |= I; END(2);
clv: ov = 0; END(2);
cld: f &= ~(unsigned)D; END(2);
sed: f |= D; END(2);
nop: END(2);
tax: x = nz = a; END(2);
tay: y = nz = a; END(2);
txa: a = nz = x; END(2);
tya: a = nz = y; END(2);
tsx: x = nz = sp; END(2);
txs: sp = x; END(2);
inx: x = nz = (x + 1) & 255; END(2);
iny: y = nz = (y + 1) & 255; END(2);
dex: x = nz = (x - 1) & 255; END(2);
dey: y = nz = (y - 1) & 255; END(2);

lda_imm: a = nz = *p++; END(2);
ldx_imm: x = nz = *p++; END(2);
ldy_imm: y = nz = *p++; END(2);
cmp_imm: v = *p++; c = a >= v; nz = (a - v) & 255; END(2);
cpx_imm: v = *p++; left -= 2; goto cpx;
cpy_imm: v = *p++; left -= 2; goto cpy;
alu_imm: v = *p++; left -= 2; goto *after[code >> 5];

lda_zp: a = nz = n->ram[*p++]; END(3);
ldx_zp: x = nz = n->ram[*p++]; END(3);
ldy_zp: y = nz = n->ram[*p++]; END(3);
lda_zx: a = nz = n->ram[(*p++ + x) & 255]; END(4);
ldy_zx: y = nz = n->ram[(*p++ + x) & 255]; END(4);
ldx_zy: x = nz = n->ram[(*p++ + y) & 255]; END(4);
sta_zp: n->ram[*p++] = (uint8_t)a; END(3);
stx_zp: n->ram[*p++] = (uint8_t)x; END(3);
sty_zp: n->ram[*p++] = (uint8_t)y; END(3);
sta_zx: n->ram[(*p++ + x) & 255] = (uint8_t)a; END(4);
sty_zx: n->ram[(*p++ + x) & 255] = (uint8_t)y; END(4);
stx_zy: n->ram[(*p++ + y) & 255] = (uint8_t)x; END(4);
bit_zp: v = n->ram[*p++]; left -= 3; goto bit;
cpx_zp: v = n->ram[*p++]; left -= 3; goto cpx;
cpy_zp: v = n->ram[*p++]; left -= 3; goto cpy;
alu_zp: v = n->ram[*p++]; left -= 3; goto *after[code >> 5];
alu_zx: v = n->ram[(*p++ + x) & 255]; left -= 4; goto *after[code >> 5];

    /* A load that is indexed over the end of a page costs a cycle more. */
lda_ax: addr = p[0] + x; goto lda_index;
lda_ay: addr = p[0] + y;
lda_index:
    left -= 4 + (int)(addr >> 8);
    addr = (addr + (p[1] << 8)) & 0xffff;
    p += 2;
    goto lda_read;
lda_iy:
    v = *p++;
    addr = n->ram[v] + y;
    left -= 5 + (int)(addr >> 8);
    addr = (addr + (n->ram[(v + 1) & 255] << 8)) & 0xffff;
    goto lda_read;
lda_abs:
    addr = p[0] | p[1] << 8;
    p += 2;
    left -= 4;
lda_read:
    a = nz = READ();
    NEXT();

ldx_abs: to = LDX_; goto absolute;
ldy_abs: to = LDY_; goto absolute;
cpx_abs: to = CPX_; goto absolute;
cpy_abs: to = CPY_; goto absolute;
bit_abs: to = BIT_; goto absolute;
alu_abs: to = code >> 5;
absolute:
    addr = p[0] | p[1] << 8;
    p += 2;
    left -= 4;
    goto read;
ldy_ax: to = LDY_; addr = p[0] + x; goto indexed;
ldx_ay: to = LDX_; addr = p[0] + y; goto indexed;
alu_ay: to = code >> 5; addr = p[0] + y; goto indexed;
alu_ax: to = code >> 5; addr = p[0] + x;
indexed:
    left -= 4 + (int)(addr >> 8);
    addr = (addr + (p[1] << 8)) & 0xffff;
    p += 2;
    goto read;
alu_iy:
    to = code >> 5;
    v = *p++;
    addr = n->ram[v] + y;
    left -= 5 + (int)(addr >> 8);
    addr = (addr + (n->ram[(v + 1) & 255] << 8)) & 0xffff;
    goto read;
alu_ix:
    to = code >> 5;
    v = *p++ + x;
    addr = ZERO_PAGE(v);
    left -= 6;
    goto read;
mod_zp: addr = *p++; left -= 5; goto modify;
mod_zx: addr = (*p++ + x) & 255; left -= 6; goto modify;
mod_abs: addr = p[0] | p[1] << 8; p += 2; left -= 6; goto modify;
mod_ax: addr = ((p[0] | p[1] << 8) + x) & 0xffff; p += 2; left -= 7;
modify:
    to = SHIFT_ + (code >> 5);
read:
    v = READ();
    goto *after[to];

ora: a = nz = a | v; NEXT();
and: a = nz = a & v; NEXT();
eor: a = nz = a ^ v; NEXT();
sbc: v ^= 255;
adc:
    addr = a + v + c;
    ov = (addr ^ a) & (addr ^ v);
    c = addr >> 8;
    a = nz = addr & 255;
    NEXT();
lda: a = nz = v; NEXT();
ldx: x = nz = v; NEXT();
ldy: y = nz = v; NEXT();
cmp: c = a >= v; nz = (a - v) & 255; NEXT();
cpx: c = x >= v; nz = (x - v) & 255; NEXT();
cpy: c = y >= v; nz = (y - v) & 255; NEXT();
bit: nz = (a & v) | (v & N) << 1; ov = v << 1; NEXT();

asl_a: c = a >> 7; a = nz = (a << 1) & 255; END(2);
rol_a: a = a << 1 | c; c = a >> 8; a = nz = a & 255; END(2);
lsr_a: c = a & 1; a = nz = a >> 1; END(2);
ror_a: a |= c << 8; c = a & 1; a = nz = a >> 1; END(2);
asl: c = v >> 7; v = nz = (v << 1) & 255; goto store;
rol: v = v << 1 | c; c = v >> 8; v = nz = v & 255; goto store;
lsr: c = v & 1; v = nz = v >> 1; goto store;
ror: v |= c << 8; c = v & 1; v = nz = v >> 1; goto store;
dec: v = nz = (v - 1) & 255; goto store;
inc: v = nz = (v + 1) & 255; goto store;

sta_abs: v = a; goto store_abs;
stx_abs: v = x; goto store_abs;
sty_abs: v = y;
store_abs:
    addr = p[0] | p[1] << 8;
    p += 2;
    left -= 4;
    goto store;
sta_ax: addr = x; goto store_index;
sta_ay: addr = y;
store_index:
    v = a;
    addr = (addr + (p[0] | p[1] << 8)) & 0xffff;
    p += 2;
    left -= 5;
    goto store;
sta_iy:
    v = *p++;
    addr = (ZERO_PAGE(v) + y) & 0xffff;
    v = a;
    left -= 6;
    goto store;
sta_ix:
    v = *p++ + x;
    addr = ZERO_PAGE(v);
    v = a;
    left -= 6;
store:
    if (addr < 0x2000) {
        n->ram[addr & 0x7ff] = (uint8_t)v;
        NEXT();
    }
    if (addr >> 13 == 3) {
        if (!n->protect && !n->read_only)
            n->sram[addr & 0x1fff] = (uint8_t)v;
        NEXT();
    }
    n->dot = DOT();
    n->cycles = done - (uint32_t)left;
    write8(n, (uint16_t)addr, (uint8_t)v);
    left = (int)(done - n->cycles);
    pc = HERE();
    if (n->jam)
        goto leave;
    if (addr >= 0x8000 || n->nmi)
        goto ask;
    NEXT();
}
