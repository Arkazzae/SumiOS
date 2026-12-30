/* Common ARM interrupt dispatch in IWRAM. Run the register save and
 * priority tests up to the taken HBlank branch. Handle a direct IF
 * acknowledgment. Leave bank changes and the handler to the interpreter. */
#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("Os")
#endif
#include "internal.h"
void gba_hblank(gba_t *g)
{
    gba_cpu_t *c = &g->cpu;
    uint32_t pc = c->pc, stack = c->r[13] - 16;
    unsigned ie = REG(0x200), pending = ie & REG(0x202);
    if ((pending & 3) != 2 || (c->psr & 63) != 18 || g->loop.watch || c->pipe_pc ||
        pc >> 24 != 3 || stack >> 24 != 3 || ((pc | stack) & 3) ||
        (pc & 32767) > 32760 - 16 * 4 || (stack & 32767) > 32768 - 16)
        return;

    const word_t *p = (const word_t *)(g->iwram + (pc & 32767));
    word_t *save = (word_t *)(g->iwram + (stack & 32767));
    if (save < p + 16 && save + 4 > p)
        return;
    /* IE address in r3 via a literal or two immediates. */
    unsigned clocks;
    if ((p[0] & 0xfffff003) == 0xe59f3000) {
        unsigned at = (pc + 8 + (p[0] & 4095)) & 32767;
        if (pc + 8 + (p[0] & 4095) >= 0x04000000 || rd32(g->iwram + at) != 0x04000200)
            return;
        clocks = 3;
        p++;
    } else if (p[0] == 0xe3a03301 && p[1] == 0xe2833c02) {
        clocks = 2;
        p += 2;
    } else
        return;

    /* LDR IE/IF, zero extend IE, MRS SPSR, PUSH and intersect IE with IF. */
    if (p[0] != 0xe5932000 || p[1] != 0xe1a01802 || p[2] != 0xe1a01821 ||
        p[3] != 0xe14f0000 || p[4] != 0xe92d400b || p[5] != 0xe0021822)
        return;
    clocks += 12;
    p += 6;
    bool check = p[0] == 0xe2110a02;
    if (check) {
        /* A rotated immediate tests Game Pak first and clears C. */
        if (p[1] != 0x1afffffe || (pending & 0x2000))
            return;
        p += 2;
        clocks += 2;
    }
    /* MOV index, ANDS/BNE for VBlank, ADD, ANDS/BNE for HBlank. */
    if (p[0] != 0xe3a02000 || p[1] != 0xe2110001 || (p[2] >> 24) != 0x1a ||
        p[3] != 0xe2822004 || p[4] != 0xe2110002 || (p[5] >> 16) != 0x1a00)
        return;
    clocks += 8;
    unsigned target = (const uint8_t *)(p + 7) - g->iwram + 4 * (p[5] & 65535);
    if (target >= 32760 || g->limit - g->cycles <= clocks)
        return;
    save[0] = c->spsr[2];
    save[1] = ie;
    save[2] = 0x04000200;
    save[3] = c->r[14];
    c->r[0] = 2;
    c->r[1] = pending;
    c->r[2] = 4;
    c->r[3] = 0x04000200;
    c->r[13] = stack;
    c->zero = c->neg = 2;
    if (check)
        c->carry = 0;
    c->pc = (pc & ~32767u) + target;
    c->data_bus = false;
    g->loop.looks = true;
    g->cycles += clocks;

    /* Acknowledgement via STRH r0,[r3,#2] ends this CPU slice.
     * Fetch after saving the stack in case it overlaps the branch target. */
    const word_t *to = (const word_t *)(g->iwram + target);
    if (*to == 0xe1c300b2) {
        REG(0x202) &= ~2u;
        g->cycles += 2;
        g->limit = 0;
        c->data_bus = true;
        c->pc += 4;
        c->r[15] = c->pc + 8;
        c->pipe_pc = c->pc;
        c->pipe[0] = to[1];
        c->pipe[1] = to[2];
    }
}
