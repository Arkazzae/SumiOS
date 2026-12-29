#pragma once
#include "snes/snes.h"
#include <string.h>

enum { C = 1, Z = 2, I = 4, D = 8, X = 16, M = 32, V = 64, N = 128 };
static inline unsigned word(const uint8_t *p)
{
    return p[0] | (unsigned)p[1] << 8;
}
static inline void put_word(uint8_t *p, unsigned v)
{
    p[0] = v;
    p[1] = v >> 8;
}
/* An aligned word in one load. Not for a cartridge page, which can be at any address. */
typedef uint16_t __attribute__((may_alias)) snes_half_t;
static inline unsigned half(const uint8_t *p)
{
    return *(const snes_half_t *)p;
}
typedef uint32_t __attribute__((may_alias)) snes_word_t;
/* The cycle of a line at which horizontal blanking starts. */
enum { SNES_HBLANK = 137 };
uint8_t snes_read(snes_t *s, unsigned address);
void snes_write(snes_t *s, unsigned address, uint8_t value);
void snes_code(snes_t *s, unsigned address);
void snes_execute(snes_t *s, unsigned until);
void snes_interrupt(snes_t *s, bool nmi);
uint8_t snes_ppu_read(snes_t *s, unsigned r);
void snes_ppu_write(snes_t *s, unsigned r, uint8_t v);
void snes_render(snes_t *s, unsigned y, snes_line_t output, void *user);
