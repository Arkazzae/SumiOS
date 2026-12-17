#include "ui/picture.h"

#include "draw.h"
#include "gfx/color.h"
#include "gfx/path.h"

/* M:SS, with as many minutes as there are. `out` has room for 12. */
static const char *minutes(char *out, int seconds)
{
    char *p = out + 11;
    unsigned s = seconds > 0 ? (unsigned)seconds : 0, m = s / 60;
    *p = 0;
    *--p = (char)('0' + s % 10);
    *--p = (char)('0' + s / 10 % 6);
    *--p = ':';
    do
        *--p = (char)('0' + m % 10);
    while (m /= 10);
    return p;
}

static void text(gfx_surface_t *s, int y, const char *t, const gfx_font_t *font, int track,
                 uint16_t colour)
{
    gfx_style_t style = {font, GFX_CENTER, (int8_t)track, {colour, 255}};
    gfx_text(s, 48, y, t, strlen(t), &style);
}

void ui_picture_timer(gfx_surface_t *s, int left, int total, bool paused)
{
    char time[12];
    gfx_ink_t ring = {gfx_rgb(0xb8, 0x56, 0), 255};
    gfx_ink_t done = {paused ? gfx_rgb(0xff, 0xd3, 0xa0) : 0xffff, 255};
    int32_t part = left <= 0 || left >= total ? 65536 : (int32_t)((int64_t)left * 65536 / total);
    gfx_clear(s, UI_TIMER_COLOUR);
    gfx_arc(s, GFX_FX(48), GFX_FX(48), GFX_FX(34), GFX_FX(9), 0, 65536, ring);
    gfx_arc(s, GFX_FX(48), GFX_FX(48), GFX_FX(34), GFX_FX(9), 0, max(part, 1), done);
    text(s, 55, minutes(time, left), UI_FONT_TITLE, 0, gfx_rgb(0x1a, 0x0b, 0));
}

void ui_picture_recording(gfx_surface_t *s, int seconds, const uint8_t *levels)
{
    char time[12];
    gfx_clear(s, UI_RECORDING_COLOUR);
    text(s, 38, minutes(time, seconds), UI_FONT_TITLE, 0, 0xffff);
    for (int i = 0; i < UI_LEVELS; i++) {
        gfx_fx_t h = levels ? GFX_FX(4) + GFX_FX(26) * levels[i] / 255 : GFX_FX(3);
        gfx_round_t bar = {GFX_FX(10 + i * 6), GFX_FX(63) - h / 2, GFX_FX(3.6), h, GFX_FX(1.4)};
        gfx_round(s, &bar, (gfx_ink_t){0xffff, 255});
    }
}

void ui_picture_list(gfx_surface_t *s, int left, const char *caption)
{
    char number[12], *p = number + 11;
    unsigned n = left > 0 ? (unsigned)left : 0;
    *p = 0;
    do
        *--p = (char)('0' + n % 10);
    while (n /= 10);
    gfx_clear(s, UI_LIST_COLOUR);
    gfx_style_t big = {UI_FONT_CLOCK_LIVE, GFX_CENTER, -22, {0, 255}};
    gfx_text(s, 47, 59, p, strlen(p), &big);
    if (caption)
        text(s, 79, caption, UI_FONT_STATUS, 0, 0);
}

/* Output pixel i covers 96 i / 34 to 96 (i + 1) / 34 of the input. In 1/34 of an input pixel
 * every output pixel is 96 wide and every input pixel 34, so the weights are whole and add up to
 * 96 in each direction. */
static int weight(int i, int k)
{
    return max(0, min(96 * i + 96, 34 * k + 34) - max(96 * i, 34 * k));
}

void ui_thumb(const gfx_image_t *picture, uint16_t *out)
{
    for (int j = 0; j < UI_THUMB; j++) {
        uint32_t sum[UI_THUMB][3] = {{0}};
        for (int k = 96 * j / 34; k <= (96 * j + 95) / 34; k++) {
            const uint16_t *row = picture->pixels + k * picture->stride;
            int wy = weight(j, k);
            for (int i = 0; i < UI_THUMB; i++) {
                for (int x = 96 * i / 34; x <= (96 * i + 95) / 34; x++) {
                    uint32_t w = (uint32_t)(wy * weight(i, x));
                    sum[i][0] += (row[x] >> 11) * w;
                    sum[i][1] += (row[x] >> 5 & 63) * w;
                    sum[i][2] += (row[x] & 31) * w;
                }
            }
        }
        for (int i = 0; i < UI_THUMB; i++)
            out[j * UI_THUMB + i] =
                (uint16_t)((sum[i][0] + 4608) / 9216 << 11 | (sum[i][1] + 4608) / 9216 << 5 |
                           (sum[i][2] + 4608) / 9216);
    }
}
