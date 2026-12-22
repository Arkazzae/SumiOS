/* The emulator's large test package (tests/device/large_app) shows the checksum
 * that its session waits for, and another one when something else was written. */
#include "device/large_app/large/app.c"
#include "stage/stage.h"
#include "test.h"

static uint32_t shown;
static size_t change; /* A byte of the block to spoil before the next picture, plus one. */

static int64_t watched(void *app, gfx_surface_t *s, int64_t now)
{
    if (change)
        ((uint8_t *)os_memory(NULL))[change - 1] ^= 1;
    int64_t next = draw(app, s, now);
    const uint16_t *row = (const uint16_t *)s->pixels + LARGE_ROW * GFX_W;
    shown = 0;
    for (int i = 0; i < 32; ++i)
        if (row[LARGE_LEFT + i * LARGE_BAR + LARGE_BAR / 2] == 0xFFFF)
            shown |= 1u << i;
    return next;
}

int main(void)
{
    os_app_t app = app_large;
    app.draw = watched;
    CHECK(large_sum(0) != large_sum(1));
    for (int round = 0; round < 2; ++round) {
        stage_open(&app);
        CHECK_EQ(shown, large_sum(0));
        stage_press('a', 0);
        CHECK(shown != large_sum(0));
        stage_press(OS_KEY_ESC, 0);
        CHECK(!stage_is_open());
    }
    for (size_t at = 0; at < 4 * LARGE_BLOCK; at += 4 * LARGE_BLOCK - 1) {
        change = at + 1;
        stage_open(&app);
        CHECK(shown != large_sum(0));
        stage_close();
        change = 0;
    }
    TEST_END();
}
