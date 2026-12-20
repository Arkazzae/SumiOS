#include "sumios/system.h"
#include "gfx/assets.h"

const gfx_font_t *os_font(os_font_t font)
{
    static const gfx_font_t *const fonts[] = {
        &gfx_font_inter_12_500, &gfx_font_inter_12_600, &gfx_font_inter_14_500,
        &gfx_font_inter_14_600, &gfx_font_inter_15_500, &gfx_font_inter_15_600,
        &gfx_font_inter_17_600, &gfx_font_inter_19_700, &gfx_font_mono_13,
    };
    return (unsigned)font < sizeof fonts / sizeof *fonts ? fonts[font] : fonts[0];
}
