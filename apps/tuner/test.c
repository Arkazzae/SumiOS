#include "test.h"
#include "pitch.h"
#include "stage/stage.h"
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
    stage_language("ru");
    stage_open(&app_tuner);
    CHECK(stage_picture("busy-ru"));
    stage_id(NULL);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_voice() == OS_MICROPHONE);
    stage_close();
    TEST_END();
}
