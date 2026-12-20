#include "test.h"
#include "stage/stage.h"
extern const os_app_t app_keyboard;
int main(void)
{
    stage_language("pl");
    stage_peer("Laptop");
    stage_open(&app_keyboard);
    CHECK(stage_typing());
    uint8_t bytes[8];
    stage_key('c', OS_CTRL, OS_PRESS);
    CHECK(stage_report(bytes) == 1 && bytes[0] == 1 && bytes[2] == 6);
    CHECK(stage_picture("type"));
    stage_key('c', OS_CTRL, OS_RELEASE);
    CHECK(stage_report(bytes) == 1 && !bytes[2]);
    stage_press(OS_KEY_TAB, 0);
    stage_tilt(&(os_tilt_t){585, -450, 600});
    stage_wait(42);
    CHECK(stage_report(bytes) == 2 && bytes[1] == 13 && (int8_t)bytes[2] == -10);
    CHECK(stage_picture("mouse"));
    stage_key(' ', 0, OS_PRESS);
    CHECK(stage_report(bytes) == 2 && bytes[0] == 1);
    stage_key(' ', 0, OS_RELEASE);
    stage_turn(1100, 0, -550);
    stage_press('g', 0);
    stage_wait(42);
    CHECK(stage_report(bytes) == 2 && bytes[1] == 5 && bytes[2] == 10);
    stage_press(OS_KEY_TAB, 0);
    stage_press(' ', 0);
    stage_wait(7230);
    CHECK(stage_picture("slides"));
    stage_key(OS_KEY_RIGHT, 0, OS_PRESS);
    CHECK(stage_report(bytes) == 1 && bytes[2] == 79);
    stage_key(OS_KEY_RIGHT, 0, OS_RELEASE);
    stage_press(OS_KEY_TAB, 0);
    stage_key(OS_KEY_ENTER, 0, OS_PRESS);
    CHECK(stage_report(bytes) == 1 && bytes[0] == 1 && bytes[2] == 6);
    stage_close();
    CHECK(stage_report(bytes) == 2 && !bytes[0]);
    TEST_END();
}
