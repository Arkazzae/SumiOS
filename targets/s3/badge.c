#include "badge.h"

#include <string.h>

#include "gfx/assets.h"
#include "gfx/shape.h"
#include "gfx/text.h"

/* The sheet has the height, the corners and the grey of the volume's in the
 * shell. */
enum { WIDTH = 54, LEFT = (GFX_W - WIDTH) / 2, ROWS = 26, PIECE = 8, GREY = 0x3186, WHITE = 0xffff };

static void piece(const char *text, unsigned x, uint16_t *strip)
{
    static const gfx_round_t sheet = {GFX_FX(LEFT), GFX_FX(3), GFX_FX(WIDTH), GFX_FX(22), GFX_FX(9)};
    static const gfx_style_t style = {&gfx_font_inter_15_600, GFX_CENTER, 0, {WHITE, 255}};
    /* The strip has columns, a surface rows. On the stack, as a running app
     * leaves no other memory. The clip keeps to its columns. */
    _Alignas(16) uint16_t part[ROWS * PIECE];
    gfx_surface_t s;
    gfx_surface_init(&s, part, GFX_W, ROWS, GFX_RGB565);
    s.stride = PIECE * sizeof *part;
    s.pixels = (void *)((uintptr_t)part - x * sizeof *part);
    s.clip = (gfx_rect_t){(int16_t)x, 0, PIECE, ROWS};
    for (unsigned i = 0; i < PIECE; ++i)
        for (unsigned y = 0; y < ROWS; ++y)
            part[y * PIECE + i] = strip[i * GFX_ROWS + y];
    gfx_round(&s, &sheet, (gfx_ink_t){GREY, 255});
    gfx_text(&s, GFX_W / 2, 19, text, strlen(text), &style);
    for (unsigned i = 0; i < PIECE; ++i)
        for (unsigned y = 0; y < ROWS; ++y)
            strip[i * GFX_ROWS + y] = part[y * PIECE + i];
}

void s3_badge(const char *text, unsigned x, unsigned columns, uint16_t *strip)
{
    for (unsigned end = x + columns; x < end; x += PIECE, strip += PIECE * GFX_ROWS)
        if (x + PIECE > LEFT && x < LEFT + WIDTH)
            piece(text, x, strip);
}
