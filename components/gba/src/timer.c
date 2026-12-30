/* Keep the less frequent timer loop outside the resident interpreters. */
#include "internal.h"
#include "flags.h"

/* LDRH timer, CMP immediate, BLS back. A free-running counter advances
 * predictably until the comparison fails. Run only whole taken rounds
 * before that change, the next event and the next loop observation.
 * Sync every timer to the last load, just as the individual reads would. */
int gba_timer_wait(gba_t *g, const uint8_t *ip, int left)
{
    const half_t *p = (const half_t *)ip;
    unsigned op = p[0], d = op & 7, s = op >> 3 & 7;
    if ((op & 0xf800) != 0x8800 || s == d || (p[1] >> 8) != 40 + d || g->loop.watch)
        return left;
    unsigned off = g->cpu.r[s] + 2 * (op >> 6 & 31) - 0x04000100u;
    if (off & ~12u)
        return left;
    unsigned i = off / 4, control = REG(258 + off);
    unsigned value = REG(256 + off), last = p[1] & 255;
    if (!(g->timers & (1u << i)) || (control & 4) || value > last)
        return left;
    unsigned now = g->limit - left, elapsed = now - g->timed;
    unsigned shift = gba_prescale(control);
    if (g->ticks[i] >= (1u << shift))
        return left;
    unsigned until = ((last + 1 - value) << shift) - g->ticks[i];
    if (until <= elapsed)
        return left;
    unsigned room = until - elapsed;
    if (room > (unsigned)left)
        room = left;
    unsigned jump = g->fetch[0] + g->jump;
    unsigned period = jump + g->fetch[0] + 2 + g->fetch[1];
    unsigned n = (room - 1) / period;
    if (n >= g->loop.left)
        n = g->loop.left - 1;
    if (n < 2)
        return left;
    g->cycles = now + (n - 1) * period + jump;
    gba_sync(g);
    g->cpu.r[d] = REG(256 + off);
    minus_small(&g->cpu, g->cpu.r[d], last);
    g->loop.left -= n;
    return left - n * period;
}
