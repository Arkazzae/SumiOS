#include "transpose.h"

#if !defined(__XTENSA__)

#include "word.h"

/* Two by two, so that every load and store moves two pixels. */
void gfx_transpose(const uint16_t *rows, int n, uint16_t *columns)
{
    for (int x = 0; x < n; x += 2) {
        const uint16_t *in = rows + x;
        uint16_t *left = columns + x * GFX_ROWS, *right = left + GFX_ROWS;
        for (int y = 0; y < GFX_ROWS; y += 2, in += 2 * GFX_W) {
            uint32_t top = *(const gfx_word_t *)(const void *)in;
            uint32_t bottom = *(const gfx_word_t *)(const void *)(in + GFX_W);
            *(gfx_word_t *)(void *)(left + y) = (top & 0xffff) | bottom << 16;
            *(gfx_word_t *)(void *)(right + y) = top >> 16 | (bottom & 0xffff0000);
        }
    }
}

#endif
