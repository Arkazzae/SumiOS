#include "ui/update.h"

#include "draw.h"

static void title(gfx_surface_t *s, const char *text, int width)
{
    gfx_style_t style = ui_style(UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    label(s, 12, 22, text, width, &style);
}

void ui_update(gfx_surface_t *s, const ui_update_t *u)
{
    gfx_style_t line = ui_style(UI_FONT_VALUE, 13, GFX_LEFT);
    gfx_style_t note =
        ui_style(&gfx_font_inter_12_500, u->alert ? UI_FOCUS : UI_SECONDARY, GFX_LEFT);
    title(s, u->title, ui_status_room(&u->status) + 8);
    ui_status(s, &u->status);
    int y = 45;
    const char *first = u->lines[0];
    size_t n = first ? strlen(first) : 0;
    if (first && !u->lines[1]) {
        /* One line that is too long breaks after the last space that fits, into two. */
        size_t fit = gfx_text_fit(UI_FONT_VALUE, first, n, 0, 216);
        while (fit < n && fit && first[fit] != ' ')
            fit--;
        if (fit && fit < n) {
            gfx_text(s, 12, y, first, fit, &line);
            first += fit + 1;
            n -= fit + 1;
            y += 17;
        }
        gfx_text_ellipsis(s, 12, y, first, n, 216, &line);
        y += 17;
    } else {
        for (int i = 0; i < 2 && u->lines[i]; i++, y += 17)
            label(s, 12, y, u->lines[i], 216, &line);
    }
    label(s, 12, y + 7, u->note, 216, &note);
    if (!u->button)
        return;
    gfx_style_t button = ui_style(UI_FONT_ROW_FOCUS, UI_BACKGROUND, GFX_LEFT);
    box(s, GFX_FX(4), GFX_FX(102), GFX_FX(232), GFX_FX(26), GFX_FX(9), UI_FOCUS);
    gfx_icon(s, u->icon, GFX_FX(23), GFX_FX(115), GFX_FX(15), level(UI_BACKGROUND));
    label(s, 38, 120, u->button, 186, &button);
}

void ui_progress(gfx_surface_t *s, const ui_progress_t *p)
{
    char digits[5], *d = digits;
    int v = max(0, min(p->percent, 100));
    if (v >= 100)
        *d++ = '1';
    if (v >= 10)
        *d++ = (char)('0' + v / 10 % 10);
    *d++ = (char)('0' + v % 10);
    *d++ = '%';
    gfx_style_t big = {UI_FONT_CLOCK_LIVE, GFX_LEFT, UI_TRACK_CLOCK_LIVE, level(UI_FOCUS)};
    gfx_style_t line = ui_style(UI_FONT_VALUE, UI_SECONDARY, GFX_LEFT);
    title(s, p->title, 216);
    gfx_text(s, 12, 72, digits, (size_t)(d - digits), &big);
    box(s, GFX_FX(12), GFX_FX(82), GFX_FX(216), GFX_FX(4), GFX_FX(2), UI_SHEET);
    if (v)
        box(s, GFX_FX(12), GFX_FX(82), GFX_FX(216 * v / 100 < 4 ? 4 : 216 * v / 100), GFX_FX(4),
            GFX_FX(2), UI_FOCUS);
    for (int i = 0; i < 2 && p->lines[i]; i++)
        label(s, 12, 105 + 17 * i, p->lines[i], 216, &line);
}
