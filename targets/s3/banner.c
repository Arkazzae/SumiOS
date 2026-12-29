#include "banner.h"

#include <string.h>

#include "gfx/color.h"
#include "gfx/path.h"
#include "gfx/shape.h"
#include "gfx/text.h"
#include "ui/theme.h"

/* The sheet, the tile and the texts are where ui_strip has them. A line too long
 * for the 14 px font takes the 12 px one. */
enum {
    LEFT = 8, WIDTH = 224, TOP = 6, HEIGHT = 46,
    CORNER = 18, /* Columns that a corner bends in, see gfx_round. */
    TILE = 34, TILE_X = 14, TILE_Y = 12,
    TEXT = 56, BARE = 22, TEXT_END = LEFT + WIDTH - 8, /* BARE without a tile. */
    PIECE = 8,
    SHOWN = 4000000, /* Microseconds. */
};

static void keep(char out[S3_BANNER_TEXT], const char *text)
{
    size_t n = text ? strnlen(text, S3_BANNER_TEXT) : 0;
    if (n == S3_BANNER_TEXT)
        for (--n; n && ((uint8_t)text[n] & 0xc0) == 0x80;)
            --n;
    if (n)
        memcpy(out, text, n);
    memset(out + n, 0, S3_BANNER_TEXT - n);
}

void s3_banner(desktop_t *d, const uint8_t *icon, const char *title, const char *line)
{
    d->banner.until = d->now + SHOWN;
    d->banner.icon = icon;
    keep(d->banner.title, title);
    keep(d->banner.line, line);
}

static gfx_style_t style(const gfx_font_t *font, unsigned level)
{
    return (gfx_style_t){font, GFX_LEFT, 0, {gfx_grey((uint8_t)level), 255}};
}

/* Eight columns of it. What does not reach them is not drawn. */
static void piece(const desktop_t *d, unsigned x, uint16_t *strip)
{
    static const gfx_round_t sheet = {GFX_FX(LEFT), GFX_FX(TOP), GFX_FX(WIDTH), GFX_FX(HEIGHT), GFX_FX(14)};
    static const gfx_round_t tile = {GFX_FX(TILE_X), GFX_FX(TILE_Y), GFX_FX(TILE), GFX_FX(TILE), GFX_FX(8)};
    /* The strip has columns, a surface rows, as in badge.c. */
    _Alignas(16) uint16_t part[HEIGHT * PIECE];
    gfx_surface_t s;
    gfx_surface_init(&s, part, GFX_W, TOP + HEIGHT, GFX_RGB565);
    s.stride = PIECE * sizeof *part;
    s.pixels = (void *)((uintptr_t)part - (TOP * PIECE + x) * sizeof *part);
    s.clip = (gfx_rect_t){(int16_t)x, TOP, PIECE, HEIGHT};
    if (x >= LEFT + CORNER && x + PIECE <= LEFT + WIDTH - CORNER) {
        gfx_clear(&s, gfx_grey(UI_SHEET)); /* Nothing shows through between the corners. */
    } else {
        for (unsigned i = 0; i < PIECE; ++i)
            for (unsigned y = 0; y < HEIGHT; ++y)
                part[y * PIECE + i] = strip[i * GFX_ROWS + TOP + y];
        gfx_round(&s, &sheet, (gfx_ink_t){gfx_grey(UI_SHEET), 255});
    }
    int from = d->banner.icon ? TEXT : BARE, width = TEXT_END - from;
    if (d->banner.icon && x < TILE_X + TILE && x + PIECE > TILE_X) {
        gfx_round(&s, &tile, (gfx_ink_t){gfx_grey(UI_BACKGROUND), 255});
        gfx_icon(&s, &(gfx_icon_t){d->banner.icon}, GFX_FX(TILE_X + TILE / 2), GFX_FX(TILE_Y + TILE / 2),
                 GFX_FX(20), (gfx_ink_t){gfx_grey(UI_FOCUS), 255});
    }
    if (x < TEXT_END && (int)(x + PIECE) > from) {
        const char *title = d->banner.title, *line = d->banner.line;
        bool fits = gfx_text_width(UI_FONT_VALUE, line, strlen(line), 0) <= width;
        gfx_style_t strong = style(UI_FONT_ROW_FOCUS, UI_FOCUS);
        gfx_style_t quiet = style(fits ? UI_FONT_VALUE : &gfx_font_inter_12_500, UI_STATUS);
        gfx_text_ellipsis(&s, from, *line ? 25 : 34, title, strlen(title), width, &strong);
        gfx_text_ellipsis(&s, from, 42, line, strlen(line), width, &quiet);
    }
    for (unsigned i = 0; i < PIECE; ++i)
        for (unsigned y = 0; y < HEIGHT; ++y)
            strip[i * GFX_ROWS + TOP + y] = part[y * PIECE + i];
}

void s3_banner_strip(const desktop_t *d, unsigned x, unsigned columns, uint16_t *strip)
{
    if (d->now >= d->banner.until || d->layout_until)
        return;
    for (unsigned end = x + columns; x < end; x += PIECE, strip += PIECE * GFX_ROWS)
        if (x >= LEFT && x < LEFT + WIDTH)
            piece(d, x, strip);
}
