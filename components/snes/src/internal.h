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
uint8_t snes_read(snes_t *s, unsigned address);
void snes_write(snes_t *s, unsigned address, uint8_t value);
void snes_execute(snes_t *s, unsigned until);
void snes_interrupt(snes_t *s, bool nmi);
uint8_t snes_ppu_read(snes_t *s, unsigned r);
void snes_ppu_write(snes_t *s, unsigned r, uint8_t v);
void snes_render(snes_t *s, unsigned y, snes_line_t output, void *user);
