#include "test.h"
#include "pitch.h"
#include "stage/stage.h"
#include "words.h"
#include <math.h>
extern const os_app_t app_tuner;
static void input(float hz, const char *name)
{
    int16_t samples[WIN];
    for (int i = 0; i < WIN; i++)
        samples[i] = (int16_t)(600 * sinf(i * 6.283185307f * hz / OS_VOICE_RATE));
    CHECK(fabsf(fundamental(samples, OS_VOICE_RATE) - hz) < 0.6f);
    stage_mic(samples, WIN);
    stage_wait(65);
    CHECK(stage_picture(name));
}
/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_ERROR, OS_FONT_19_BOLD, 216, 0},
        {TEXT_RETRY, OS_FONT_14, 150, 0},
        {TEXT_LISTEN, OS_FONT_19_BOLD, 216, 0},
        {TEXT_CHROMATIC, OS_FONT_14_BOLD, 216, 0},
    };
    WORDS_FIT(places);
    both_fit(TEXT_TUNED, OS_FONT_19_BOLD, TEXT_CENTS, OS_FONT_14, 216);
    both_fit(TEXT_LOW, OS_FONT_19_BOLD, TEXT_CENTS, OS_FONT_14, 216);
    both_fit(TEXT_HIGH, OS_FONT_19_BOLD, TEXT_CENTS, OS_FONT_14, 216);
}

int main(void)
{
    stage_language("pl");
    stage_open(&app_tuner);
    CHECK(stage_voice() == OS_MICROPHONE);
    int16_t silence[WIN] = {0};
    CHECK(fundamental(silence, OS_VOICE_RATE) == 0);
    input(109.16f, "low");
    input(110.0f, "ok");
    input(112.0f, "high");
    stage_press(OS_KEY_TAB, 0);
    stage_wait(500);
    stage_close();
    CHECK(!stage_voice());
    /* Without the right to the microphone, as when something else has it. */
    stage_id("level");
    stage_open(&app_tuner);
    CHECK(stage_picture("busy-pl"));
    stage_close();
    for (int i = 0; i < LANGUAGES; i++) {
        if (i)
            stage_close();
        stage_language(languages[i]);
        stage_open(&app_tuner);
        CHECK(pictured("busy", languages[i]));
    }
    stage_id(NULL);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_voice() == OS_MICROPHONE);
    stage_close();
    words();
    TEST_END();
}
