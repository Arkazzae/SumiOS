#include "test.h"
#include "stage/stage.h"
extern const os_app_t app_video;
static unsigned char movie[4 + 17790 * 4] = "SVI1";
int main(void)
{
    stage_open(&app_video);
    CHECK(stage_picture("empty"));
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 120 * 68; j++) {
            movie[4 + 17790 * i + 2 * j] = (unsigned char)(j % 120 / 4);
            movie[5 + 17790 * i + 2 * j] = (unsigned char)(j / 120 + 24 * i);
        }
    stage_card_in(true);
    stage_bytes("/video/broken.svi", movie, sizeof movie - 1);
    stage_bytes("/video/blue.svi", movie, sizeof movie);
    stage_press('r', 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK_EQ(stage_replayed(), 735);
    stage_wait(80);
    CHECK_EQ(stage_replayed(), 1470);
    stage_press(' ', 0);
    stage_wait(1000);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(stage_picture("pause"));
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(' ', 0);
    stage_press('m', 0);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    stage_wait(400);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("invalid"));
    stage_close();
    TEST_END();
}
