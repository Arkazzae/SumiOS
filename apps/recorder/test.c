#include "test.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_recorder;
static void press(unsigned code)
{
    stage_press(code, 0);
}
int main(void)
{
    stage_language("pl");
    stage_open(&app_recorder);
    press(OS_KEY_ENTER);
    CHECK(stage_voice() == OS_MICROPHONE);
    int16_t pcm[512];
    for (int i = 0; i < 34; i++) {
        memset(pcm, 0, sizeof pcm);
        pcm[0] = (int16_t)(160 + i * 157 % 1670);
        stage_mic(pcm, 512);
        stage_wait(24);
    }
    CHECK(stage_picture("record"));
    press(' ');
    CHECK(!stage_voice());
    press(' ');
    CHECK(stage_voice() == OS_MICROPHONE);
    press(OS_KEY_ENTER);
    CHECK(!stage_voice());
    CHECK(stage_picture("list"));
    size_t size = 0;
    const uint8_t *data = stage_file_bytes("/recordings/S0001.wav", &size);
    CHECK(data && size == 44 + 34 * 1024 && !memcmp(data, "RIFF", 4) &&
          !memcmp(data + 36, "data", 4));
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(stage_voice() == OS_SPEAKER);
    stage_wait(1800);
    CHECK(stage_replayed() == 34 * 512);
    CHECK(!stage_voice());
    press(OS_KEY_ENTER);
    stage_mic(pcm, 512);
    stage_wait(32);
    stage_close();
    CHECK(stage_file_bytes("/recordings/S0002.wav", &size) && size == 1068);
    CHECK(stage_voice() == 0);
    stage_card_in(false);
    stage_open(&app_recorder);
    press(OS_KEY_ENTER);
    CHECK(!stage_voice());
    stage_close();
    TEST_END();
}
