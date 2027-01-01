/* The emulator's large test package (tests/device/large_app) shows the checksums
 * that its session waits for, and another one when something else was written. */
#include "device/large_app/large/app.c"
#include "stage/stage.h"
#include "test.h"

static uint32_t shown;
static size_t change; /* A byte of the block to spoil before the next picture, plus one. */

static uint32_t bars(const uint16_t *pixels)
{
    uint32_t sum = 0;
    for (int i = 0; i < 32; ++i)
        if (pixels[LARGE_ROW * GFX_W + LARGE_LEFT + i * LARGE_BAR + LARGE_BAR / 2] == 0xFFFF)
            sum |= 1u << i;
    return sum;
}

static int64_t watched(void *app, gfx_surface_t *s, int64_t now)
{
    if (change)
        ((uint8_t *)os_memory(NULL))[change - 1] ^= 1;
    int64_t next = draw(app, s, now);
    shown = bars(s->pixels);
    return next;
}

/* Between its two tables, as the session does it. */
static void both_tables(void)
{
    stage_open(&app_large);
    CHECK_EQ(bars(stage_pixels()), large_sum(0, OS_BECAME_NOTHING));
    for (int i = 0; i < 4; ++i) {
        bool large = i & 1;
        stage_press(i & 2 ? 'd' : 'b', 0);
        stage_wait(50);
        CHECK(stage_app() == (large ? &app_large : &small));
        CHECK_EQ(bars(stage_pixels()), large ? large_sum(0, OS_BECAME_THIS) : small_sum(0, OS_BECAME_THIS));
    }
    /* With the press and with the release. */
    stage_press('f', 0);
    CHECK_EQ(bars(stage_pixels()), large_sum(2 * FLASH_KEYS, OS_BECAME_THIS));
    stage_flash_fails(true);
    stage_press('f', 0);
    CHECK_EQ(bars(stage_pixels()), large_sum(2 * FLASH_KEYS + 2, OS_BECAME_THIS));
    stage_flash_fails(false);
    stage_press('b', 0);
    stage_press('f', 0);
    CHECK_EQ(bars(stage_pixels()), small_sum(2 * FLASH_KEYS, OS_BECAME_THIS));
    stage_press('k', 0);
    CHECK_EQ(bars(stage_pixels()), large_sum(KEPT_KEYS, OS_BECAME_THIS));
    stage_press('k', 0);
    CHECK_EQ(bars(stage_pixels()), small_sum(KEPT_KEYS, OS_BECAME_THIS));
    stage_press('b', 0);
    stage_press('b', 0);
    stage_room(STAGE_NO_ROOM);
    stage_press('b', 0);
    CHECK_EQ(bars(stage_pixels()), small_sum(0, OS_BECAME_BACK));
    /* Asked for and not given: it counts as a key. */
    stage_room(STAGE_PORTAL);
    stage_press('b', 0);
    CHECK_EQ(bars(stage_pixels()), small_sum(2, OS_BECAME_BACK));
    stage_room(STAGE_ROOM);
    stage_close();
}

int main(void)
{
    os_app_t app = app_large;
    app.draw = watched;
    CHECK(large_sum(0, 0) != large_sum(1, 0) && large_sum(0, 0) != large_sum(0, 1));
    for (int round = 0; round < 2; ++round) {
        stage_open(&app);
        CHECK_EQ(shown, large_sum(0, 0));
        stage_press('a', 0);
        CHECK(shown != large_sum(0, 0));
        stage_press(OS_KEY_ESC, 0);
        CHECK(!stage_is_open());
    }
    for (size_t at = 0; at < 4 * LARGE_BLOCK; at += 4 * LARGE_BLOCK - 1) {
        change = at + 1;
        stage_open(&app);
        CHECK(shown != large_sum(0, 0));
        stage_close();
        change = 0;
    }
    both_tables();
    TEST_END();
}
