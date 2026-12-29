#include "picker.h"
#include "stage/stage.h"
#include "test.h"
extern const os_app_t app_video;
static unsigned char movie[4 + 17790 * 4] = "SVI1";
/* Every way of having nothing to play, before the first file is on the card. */
static void nothing(void)
{
    stage_card_in(false);
    stage_language("pl");
    stage_open(&app_video);
    CHECK(stage_picture("no-card"));
    stage_card_in(true);
    stage_press('r', 0);
    CHECK(stage_picture("empty-pl"));
    stage_close();
    for (int i = 0; i < LANGUAGES; i++) {
        stage_language(languages[i]);
        stage_open(&app_video);
        CHECK(pictured("empty", languages[i]));
        stage_close();
    }
    stage_language("en");
    /* A long folder: no word for the first moment, and never that it is empty. */
    for (int i = 0; i < 750; i++) {
        char path[40];
        snprintf(path, sizeof path, "/video/note-%d.txt", i);
        stage_file(path, "");
    }
    stage_open(&app_video);
    CHECK(stage_picture("starting"));
    stage_wait(350);
    CHECK(stage_picture("starting"));
    stage_wait(100);
    CHECK(stage_picture("reading"));
    stage_wait(400);
    CHECK(stage_picture("empty"));
    stage_close();
}
/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_MUTE, OS_FONT_12_BOLD, 100, 0},
        {TEXT_PAUSED, OS_FONT_12_BOLD, 100, 0},
        {TEXT_HINT, OS_FONT_12, 216, 0},
    };
    picker_fits();
    WORDS_FIT(places);
}

int main(void)
{
    nothing();
    stage_open(&app_video);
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
    /* Without the card it is not the file's fault. */
    stage_press(OS_KEY_ESC, 0);
    stage_card_in(false);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("card-gone"));
    stage_close();
    words();
    TEST_END();
}
