/* Patterns, checks and the pass rule. Plain C: the probe and the host test
 * use the same code. */
#pragma once
#include "ranges.h"
#include <stdint.h>

/* 0: the address, 1: its complement, 2: a mix of address and tag, 3: its
 * complement. All are different for every address. */
static inline uint32_t rm_value(unsigned kind, uint32_t tag, uint32_t addr)
{
    if (kind < 2)
        return kind ? ~addr : addr;
    uint32_t v = addr ^ tag;
    v ^= v >> 16;
    v *= 0x85ebca6bu;
    v ^= v >> 13;
    v *= 0xc2b2ae35u;
    v ^= v >> 16;
    return kind == 2 ? v : ~v;
}

typedef struct {
    uint32_t errors, first, want, got;
} rm_result_t;

/* `mem` is where the words are accessed, `addr` the address the pattern is
 * made from. They differ only through a second bus. */
static inline void rm_fill(volatile uint32_t *mem, uint32_t addr, uint32_t words, unsigned kind,
                           uint32_t tag)
{
    for (uint32_t i = 0; i < words; ++i)
        mem[i] = rm_value(kind, tag, addr + 4 * i);
}

/* Adds to `r`, which starts zeroed. */
static inline void rm_check(const volatile uint32_t *mem, uint32_t addr, uint32_t words,
                            unsigned kind, uint32_t tag, rm_result_t *r)
{
    for (uint32_t i = 0; i < words; ++i) {
        uint32_t want = rm_value(kind, tag, addr + 4 * i), got = mem[i];
        if (got != want && !r->errors++) {
            r->first = addr + 4 * i;
            r->want = want;
            r->got = got;
        }
    }
}

/* Whether [start, end) touches a range, through either bus. */
static inline int rm_touches(uint32_t start, uint32_t end)
{
#define RM_HIT(range, a, b) \
    if (start < (b) && (a) < end) \
        return 1;
    RM_SPANS(RM_HIT)
    RM_HIT(RM_LOW, RM_LOW_IBUS, RM_LOW_IBUS + 0x8000u)
#undef RM_HIT
    return 0;
}

/* Error counts of one range. `pressure` says that every stress run reached
 * both caches, `detect` that the data cache control damaged the high range. */
typedef struct {
    uint32_t mem, alias, stress, switched, control_data, control_instr;
    int pressure, detect;
} rm_tally_t;

static inline int rm_passes(unsigned range, const rm_tally_t *t)
{
    if (t->mem || t->alias || t->stress || t->switched || !t->pressure || !t->detect)
        return 0;
    /* A range that a cache can take must be damaged by its own control and
     * by no other. */
    if (range == RM_SRAM0)
        return t->control_instr && !t->control_data;
    if (range == RM_HIGH)
        return t->control_data && !t->control_instr;
    return !t->control_data && !t->control_instr;
}
