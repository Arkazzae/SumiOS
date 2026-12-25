#include "gfx/path.h"
#include "gfx/sine.h"

#include "draw.h"
#include "parts.h"

/* The dial is centred at 66, 67.5 with a radius of 58. Angles are in 1/65536 of a turn. */
enum { CX = 66 * 256, CY = 67 * 256 + 128, R = 58 };

/* The point `r` pixels from the centre at `angle`, clockwise from twelve o'clock. */
static gfx_point_t at(uint32_t angle, gfx_fx_t r)
{
    return (gfx_point_t){CX + (gfx_fx_t)((int64_t)r * gfx_sine(angle) >> 15),
                         CY - (gfx_fx_t)((int64_t)r * gfx_sine(angle + 16384) >> 15)};
}

static void line(gfx_surface_t *s, uint32_t angle, gfx_fx_t from, gfx_fx_t to, gfx_fx_t width,
                 unsigned v)
{
    gfx_point_t p[2] = {at(angle, from), at(angle, to)};
    gfx_polyline(s, p, 2, width, level(v));
}

/* The font for the name of the day: the largest in which it fits. */
static const gfx_font_t *day_font(const char *day)
{
    static const gfx_font_t *const fonts[] = {UI_FONT_TITLE, UI_FONT_APP};
    for (size_t i = 0; i < sizeof fonts / sizeof *fonts; i++)
        if (gfx_text_width(fonts[i], day, strlen(day), 0) <= 92)
            return fonts[i];
    return gfx_text_width(UI_FONT_ROW_FOCUS, day, strlen(day), 0) <= 96 ? UI_FONT_ROW_FOCUS
                                                                        : UI_FONT_VALUE_STRONG;
}

void home_hands(gfx_surface_t *s, const ui_home_t *home, const ui_face_t *f)
{
    ui_status_t status = home->status;
    status.left = NULL;
    ui_status(s, &status);
    for (int i = 0; i < 60; i++) {
        bool hour = i % 5 == 0;
        line(s, (uint32_t)(i * 65536 / 60), GFX_FX(R - (hour ? 9 : 4)), GFX_FX(R),
             hour ? GFX_FX(2.6) : GFX_FX(1.3), hour ? UI_FOCUS : UI_BUTTON);
    }
    unsigned minutes = f->hour % 12 * 60u + f->minute;
    line(s, minutes * 65536 / 720, GFX_FX(-8), GFX_FX(27), GFX_FX(5.4), UI_FOCUS);
    line(s, f->minute * 65536u / 60, GFX_FX(-8), GFX_FX(45), GFX_FX(3.6), UI_FOCUS);
    gfx_circle(s, CX, CY, GFX_FX(5), level(UI_FOCUS));
    gfx_circle(s, CX, CY, GFX_FX(1.8), level(UI_BACKGROUND));
    if (f->day) {
        gfx_style_t day = ui_style(day_font(f->day), UI_FOCUS, GFX_LEFT);
        label(s, 138, 67, f->day, 96, &day);
    }
    gfx_style_t date = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_LEFT);
    label(s, 138, 86, f->day_month, 96, &date);
    home_notice(s, 138, 127, 90, home->notice, GFX_LEFT);
}
