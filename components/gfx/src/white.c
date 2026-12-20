#include "white.h"

#if !defined(__XTENSA__) || defined(SUMI_PORTABLE_WHITE)

#include "gfx/color.h"
#include "gfx/surface.h"
#include "word.h"

static inline uint16_t white_over(uint16_t p, unsigned level)
{
    return level == 15 ? 0xffff : level ? gfx_white565(p, level) : p;
}

/* Eight pixels of the system layer share a word, and most words are empty. Two rows are done at
 * once, so that each store fills two pixels of a column. The row after the last one is left
 * alone or set to black. Most white lies on black, on a sheet or on a screen without an app, and
 * white over black is one of the sixteen greys. */
void gfx_white(const uint8_t *layer, int x, int n, uint16_t *columns)
{
    static const uint16_t grey[16] = {
        0x0000, 0x1082, 0x2104, 0x3186, 0x4208, 0x528a, 0x630c, 0x738e,
        0x8c71, 0x9cf3, 0xad75, 0xbdf7, 0xce79, 0xdefb, 0xef7d, 0xffff,
    };
    enum { STRIDE = GFX_STRIDE_WHITE4(GFX_W) };
    const uint8_t *row = layer + x / 2;
    for (int y = 0; y < GFX_H; y += 2, row += 2 * STRIDE) {
        for (int i = 0; i < n; i += 8) {
            uint32_t top = *(const gfx_word_t *)(const void *)(row + i / 2);
            uint32_t bottom = 0;
            if (y + 1 < GFX_H)
                bottom = *(const gfx_word_t *)(const void *)(row + STRIDE + i / 2);
            gfx_word_t *p = (gfx_word_t *)(void *)(columns + i * GFX_ROWS + y);
            for (; top | bottom; top >>= 4, bottom >>= 4, p += GFX_ROWS / 2) {
                unsigned a = top & 15, b = bottom & 15;
                uint32_t v = *p;
                if (!v) {
                    *p = grey[a] | (uint32_t)grey[b] << 16;
                } else if ((a & b) == 15) {
                    *p = 0xffffffff;
                } else if (a | b) {
                    *p = white_over((uint16_t)v, a) | (uint32_t)white_over((uint16_t)(v >> 16), b)
                                                          << 16;
                }
            }
        }
    }
}

#endif
