#include "test.h"
#include "stage/stage.h"

extern const os_app_t app_level;

static void lean(int x, int y, int z)
{
    stage_tilt(&(os_tilt_t){(int16_t)x, (int16_t)y, (int16_t)z});
    stage_wait(2000);
}

int main(void)
{
    stage_open(&app_level);
    CHECK(stage_picture("level"));

    /* Standing on the lower edge, the left side 3 degrees down. */
    lean(-52, 998, 20);
    CHECK(stage_picture("three"));
    unsigned drawn = stage_drawn();
    stage_wait(1000);
    CHECK(stage_drawn() - drawn <= 31);

    /* Enter makes this the zero. It is remembered, and Enter takes it back. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("level"));
    stage_open(&app_level);
    CHECK(stage_picture("level"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("three"));

    lean(970, 242, 0);
    CHECK(stage_picture("edge"));
    lean(250, 250, 935);
    CHECK(stage_picture("corner"));

    stage_tilt(NULL);
    stage_wait(1100);
    CHECK(stage_picture("no-sensor"));

    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());

    stage_language("pl");
    stage_open(&app_level);
    CHECK(stage_picture("pl-no-sensor"));
    lean(0, 0, 1000);
    CHECK(stage_picture("pl-level"));
    stage_close();
    TEST_END();
}
