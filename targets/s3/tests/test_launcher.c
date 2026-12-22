/* Compare all five selections at every whole-pixel step in both directions. */
#include "test.h"
#include "ui/launcher.h"
#include "../launcher.c" /* Share the exact icon paths and names with ui_launcher. */

static void compare(int selected, int offset)
{
    static uint16_t frame[GFX_W * GFX_H];
    static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
    gfx_surface_t actual, reference;
    gfx_surface_init(&actual, frame, GFX_W, GFX_H, GFX_RGB565);
    gfx_surface_init(&reference, layer, GFX_W, GFX_H, GFX_WHITE4);
    gfx_clear(&reference, 0);

    /* A positive offset shifts the tile right. The system launcher measures
     * forward from the tile on the left, with a nonnegative fraction. */
    enum { COUNT = PAD - COUNTDOWN + 1 };
    int position = (selected - COUNTDOWN + COUNT) * UI_ONE - offset * UI_ONE / S3_TILE_STEP;
    ui_launcher_t row = {.frac = position % UI_ONE};
    for (int i = 0; i < UI_LAUNCHER_TILES; ++i) {
        int index = COUNTDOWN + (position / UI_ONE + i - 3) % COUNT;
        row.tiles[i] = (ui_app_t){s3_text(views[index].name), views[index].icon};
    }
    ui_launcher(&reference, &row);
    /* As the rescue draws it, the layer under the frame it becomes. */
    gfx_surface_t under;
    gfx_surface_init(&under, frame, GFX_W, GFX_H, GFX_WHITE4);
    s3_launcher_layer(&under, selected, offset, "RAM", -1);
    s3_launcher_expand(&actual, (const uint8_t *)frame);

    /* The RAM target has its own status bar above the carousel. */
    for (int i = 24 * GFX_W; i < GFX_W * GFX_H; ++i) {
        uint8_t level = (layer[i / 2] >> (4 * (i % 2))) & 15;
        uint16_t expected = gfx_grey(level);
        if (frame[i] != expected) {
            printf("%s at offset %d, pixel (%d, %d)\n", s3_text(views[selected].name), offset,
                   i % GFX_W, i / GFX_W);
            CHECK_EQ(frame[i], expected);
            return;
        }
    }
}

int main(void)
{
    for (int i = 0; i < TEXT_LANGUAGES; ++i) {
        for (int selected = COUNTDOWN; selected <= PAD; ++selected)
            for (int offset = -S3_TILE_STEP; offset <= S3_TILE_STEP; ++offset)
                compare(selected, offset);
        CHECK(s3_adjust(PREF_LANGUAGE, 1));
    }
    TEST_END();
}
