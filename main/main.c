#include <stdio.h>
#include <string.h>

#include "board/keyboard.h"
#include "board/panel.h"
#include "gfx/assets.h"
#include "gfx/stream.h"
#include "system/slots.h"

static __attribute__((aligned(4))) uint8_t white[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];

static void show(const char *text)
{
    static const gfx_style_t name = {&gfx_font_inter_19_700, GFX_CENTER, 0, {15, 255}};
    static const gfx_style_t small = {&gfx_font_inter_14_500, GFX_CENTER, 0, {9, 255}};
    gfx_surface_t s;
    gfx_surface_init(&s, white, GFX_W, GFX_H, GFX_WHITE4);
    gfx_clear(&s, 0);
    gfx_text(&s, GFX_W / 2, 68, "CardOS", 6, &name);
    gfx_text(&s, GFX_W / 2, 92, text, strlen(text), &small);

    const gfx_scene_t scene = {.white = white};
    panel_window(0, GFX_W);
    for (int x = 0; x < GFX_W; x += GFX_STREAM_COLUMNS) {
        gfx_stream(&scene, x, GFX_STREAM_COLUMNS, panel_buffer());
        panel_send(GFX_STREAM_COLUMNS);
    }
}

void app_main(void)
{
    slots_start();
    panel_start();
    keyboard_start();
    show("Press a key");
    panel_backlight(255);
    slots_confirm();

    for (key_event_t e;;) {
        if (!keyboard_next(&e, 60 * 1000) || !e.down)
            continue;
        char text[32];
        snprintf(text, sizeof text, "Row %d, key %d", e.key / 14 + 1, e.key % 14 + 1);
        show(text);
    }
}
