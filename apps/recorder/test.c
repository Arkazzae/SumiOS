#include "test.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_recorder;
static void press(unsigned code)
{
    stage_press(code, 0);
}
static void shows(const char *what, const char *language)
{
    char name[32];
    snprintf(name, sizeof name, "%s-%s", what, language);
    CHECK(stage_picture(name));
}
static void troubles(const char *l)
{
    stage_card_in(false);
    stage_open(&app_recorder);
    shows("no-card", l);
    press(OS_KEY_ENTER);
    CHECK(!stage_voice());
    stage_card_in(true);
    press('r');
    press(OS_KEY_DOWN);
    stage_id("level"); /* Has no right to the sound. */
    press(OS_KEY_ENTER);
    shows("busy", l);
    stage_id(NULL);
    stage_card_space(0);
    press(OS_KEY_UP);
    /* The microphone waits for the card: this sound is there for the next try. */
    static const int16_t sound[512] = {1};
    size_t size = 0;
    stage_mic(sound, 512);
    press(OS_KEY_ENTER);
    shows("full", l);
    CHECK(!stage_voice() && !stage_file_bytes("/recordings/S0003.tmp", &size));
    stage_card_space(1u << 20);
    press(OS_KEY_ENTER);
    CHECK(stage_voice() == OS_MICROPHONE);
    stage_wait(24);
    press(OS_KEY_ENTER);
    CHECK(stage_file_bytes("/recordings/S0003.wav", &size) && size == 44 + 1024);
    os_remove("/recordings/S0003.wav");
    /* Refused only after the file was made, which goes again. */
    press('r');
    stage_id("level");
    press(OS_KEY_ENTER);
    shows("busy", l);
    CHECK(!stage_voice() && !stage_file_bytes("/recordings/S0003.tmp", &size));
    stage_id(NULL);
    press('r');
    stage_close();
    /* Something with the name of the next recording. */
    os_make_folder("/recordings/S0003.wav");
    stage_open(&app_recorder);
    press(OS_KEY_ENTER);
    shows("card-error", l);
    stage_close();
    os_remove("/recordings/S0003.wav");
    stage_bytes("/recordings/S9999.wav", l, 1);
    stage_open(&app_recorder);
    press(OS_KEY_ENTER);
    shows("limit", l);
    stage_close();
    char zeros[64] = {0};
    stage_bytes("/recordings/S9999.wav", zeros, sizeof zeros);
    stage_open(&app_recorder);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    shows("damaged", l);
    press('r');
    CHECK(stage_is_open());
    stage_close();
    os_remove("/recordings/S9999.wav");
}
int main(void)
{
    stage_language("ru");
    stage_open(&app_recorder);
    CHECK(stage_picture("empty-ru"));
    stage_close();
    stage_language("pl");
    stage_open(&app_recorder);
    CHECK(stage_picture("empty-pl"));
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
    static const char *const languages[] = {"pl", "ru"};
    for (int i = 0; i < 2; i++) {
        stage_language(languages[i]);
        troubles(languages[i]);
    }
    TEST_END();
}
