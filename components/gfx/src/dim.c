#include "dim.h"

#if !defined(__XTENSA__)

#include "gfx/color.h"

void gfx_dim(uint16_t *pixels, unsigned groups, unsigned keep)
{
    for (unsigned i = 0; i < groups * 16; i++)
        pixels[i] = gfx_scale565(pixels[i], keep);
}

#endif
