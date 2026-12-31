/* The ROM has handed over, but there is no verified system to draw yet.
 * Use the same outlines and bar as the boot menu, entirely from RAM. */
#include "screen.h"
#include "image.h"
#include "../../panel.h"
#include "gfx/color.h"
#include "ui/boot.h"

/* Until handoff the RTC word holds the percentage on the glass,
 * or OFF after an SPI timeout. */
enum { OFF = 101 };

static void expand(uint16_t *pixels, const uint8_t *white, unsigned count)
{
    uint16_t grey[16];
    for (unsigned i = 0; i < 16; ++i)
        grey[i] = gfx_white565(0, i);
    for (unsigned i = 0; i < count; i += 2) {
        unsigned pair = *white++;
        pixels[i] = grey[pair & 15];
        pixels[i + 1] = grey[pair >> 4];
    }
}

void loader_screen_begin(void *scratch)
{
    S3_PANEL_HANDOFF = OFF;
    if (!s3_panel_init())
        return;
    enum { COUNT = GFX_W * GFX_H };
    _Static_assert(COUNT * 2 + COUNT / 2 <= IMAGE_LIMIT, "boot picture fits before staging");
    uint16_t *pixels = scratch;
    uint8_t *white = (uint8_t *)(pixels + COUNT);
    gfx_surface_t layer;
    gfx_surface_init(&layer, white, GFX_W, GFX_H, GFX_WHITE4);
    gfx_clear(&layer, 0);
    ui_boot(&layer, 0);
    expand(pixels, white, COUNT);
    if (s3_panel_draw(pixels)) {
        s3_panel_light(128);
        S3_PANEL_HANDOFF = 0;
    }
}

/* Never touch the staging area once the reads have begun. Send only four
 * lines and keep the high water mark if another candidate has to be tried. */
void loader_screen_set(unsigned percent)
{
    if (percent <= S3_PANEL_HANDOFF || percent > 100)
        return;
    _Alignas(4) uint8_t white[GFX_W * UI_BOOT_ROWS / 2] = {0};
    uint16_t pixels[GFX_W * UI_BOOT_ROWS];
    gfx_surface_t layer;
    gfx_surface_init(&layer, white, GFX_W, UI_BOOT_ROWS, GFX_WHITE4);
    ui_boot_bar(&layer, 0, (ui_frac_t)(percent * UI_ONE / 100));
    expand(pixels, white, GFX_W * UI_BOOT_ROWS);
    S3_PANEL_HANDOFF = s3_panel_rows(UI_BOOT_Y, UI_BOOT_ROWS, pixels) ? percent : OFF;
}

unsigned loader_screen_percent(void)
{
    unsigned shown = S3_PANEL_HANDOFF;
    return shown == S3_PANEL_LIT ? S3_BOOT_READY : shown <= 100 ? shown : 0;
}

void loader_screen_finish(void)
{
    loader_screen_set(S3_BOOT_READY);
    unsigned shown = S3_PANEL_HANDOFF;
    S3_PANEL_HANDOFF = shown >= S3_BOOT_READY && shown <= 100 ? S3_PANEL_LIT : 0;
}
