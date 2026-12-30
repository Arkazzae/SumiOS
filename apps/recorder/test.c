#include "stage/stage.h"
#include "test.h"
#include "words.h"
#include <string.h>
extern const os_app_t app_recorder;
static void press(unsigned code)
{
    stage_press(code, 0);
}
/* The recording has `count` samples, 1, 2, 3 and so on. */
static void holds(const char *path, unsigned count)
{
    size_t size = 0;
    const uint8_t *data = stage_file_bytes(path, &size);
    CHECK(data && size == 44 + count * 2);
    if (!data || size != 44 + count * 2)
        return;
    uint32_t riff, bytes;
    memcpy(&riff, data + 4, 4);
    memcpy(&bytes, data + 40, 4);
    CHECK(riff == 36 + count * 2 && bytes == count * 2);
    for (unsigned i = 0; i < count; i++) {
        int16_t sample;
        memcpy(&sample, data + 44 + i * 2, 2);
        if (sample != (int16_t)(i + 1)) {
            CHECK(!"every sample once");
            return;
        }
    }
}
/* What waits in the queue as a recording stops, pauses or its app closes. */
static void last_words(void)
{
    static int16_t sound[6000];
    size_t size = 0;
    for (int i = 0; i < 6000; i++)
        sound[i] = (int16_t)(i + 1);
    os_make_folder("/recordings");
    for (int end = 0; end < 3; end++) {
        stage_open(&app_recorder);
        press(OS_KEY_ENTER);
        stage_mic(sound, 3000);
        if (end == 2)
            stage_close();
        else
            press(end ? OS_KEY_ESC : OS_KEY_ENTER);
        CHECK(!stage_voice());
        holds("/recordings/S0001.wav", 3000);
        if (end != 2)
            stage_close();
        os_remove("/recordings/S0001.wav");
    }
    stage_open(&app_recorder);
    /* Sound that keeps coming does not hold the stop up. */
    press(OS_KEY_ENTER);
    stage_mic(sound, 6000);
    press(OS_KEY_ENTER);
    holds("/recordings/S0001.wav", 4096);
    os_remove("/recordings/S0001.wav");
    press('r');
    /* A pause keeps what was said before it, and nothing after. */
    press(OS_KEY_ENTER);
    stage_mic(sound, 3000);
    press(' ');
    CHECK(!stage_voice());
    stage_mic(sound, 512);
    stage_wait(24);
    press(OS_KEY_ENTER);
    holds("/recordings/S0001.wav", 3000);
    os_remove("/recordings/S0001.wav");
    press('r');
    /* A card that gets full ends a recording, and all that was heard is in it: at a stop, at a
     * pause and by itself. */
    static const unsigned keys[] = {OS_KEY_ENTER, ' ', 0};
    for (int i = 0; i < 3; i++) {
        stage_card_space(130);
        press(OS_KEY_ENTER);
        CHECK(stage_voice() == OS_MICROPHONE);
        stage_mic(sound, 3000);
        if (keys[i])
            press(keys[i]);
        else
            stage_wait(24);
        CHECK(!stage_voice());
        CHECK(pictured("full", "pl"));
        holds("/recordings/S0001.wav", 3000);
        os_remove("/recordings/S0001.wav");
        press('r');
    }
    /* One that fails takes the recording with it, and leaves no empty file. */
    for (int i = 0; i < 3; i++) {
        stage_card_space(1u << 20);
        press(OS_KEY_ENTER);
        stage_mic(sound, 512);
        stage_wait(24);
        stage_mic(sound, 3000);
        stage_card_space(0);
        if (keys[i])
            press(keys[i]);
        else
            stage_wait(24);
        CHECK(!stage_voice());
        CHECK(pictured("full", "pl"));
        CHECK(!stage_file_bytes("/recordings/S0001.wav", &size) &&
              !stage_file_bytes("/recordings/S0001.tmp", &size));
        press('r');
    }
    stage_card_space(1u << 20);
    /* The card is looked at under a picture of its own. Esc gives up before. */
    stage_key(OS_KEY_ENTER, 0, OS_PRESS);
    CHECK(pictured("ready", "pl"));
    CHECK(!stage_voice() && !stage_file_bytes("/recordings/S0001.tmp", &size));
    stage_key(OS_KEY_ESC, 0, OS_PRESS);
    stage_wait(100);
    CHECK(stage_is_open() && !stage_voice() && !stage_file_bytes("/recordings/S0001.tmp", &size));
    stage_close();
}
static void troubles(const char *l)
{
    stage_language(l);
    stage_card_in(false);
    stage_open(&app_recorder);
    CHECK(pictured("no-card", l));
    press(OS_KEY_ENTER);
    CHECK(!stage_voice());
    stage_card_in(true);
    press('r');
    press(OS_KEY_DOWN);
    stage_id("level"); /* Has no right to the sound. */
    press(OS_KEY_ENTER);
    CHECK(pictured("busy", l));
    stage_id(NULL);
    stage_card_space(0);
    press(OS_KEY_UP);
    /* The microphone waits for the card: this sound is there for the next try. */
    static const int16_t sound[512] = {1};
    size_t size = 0;
    stage_mic(sound, 512);
    press(OS_KEY_ENTER);
    CHECK(pictured("full", l));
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
    CHECK(pictured("busy", l));
    CHECK(!stage_voice() && !stage_file_bytes("/recordings/S0003.tmp", &size));
    stage_id(NULL);
    press('r');
    stage_close();
    /* Something with the name of the next recording. */
    os_make_folder("/recordings/S0003.wav");
    stage_open(&app_recorder);
    press(OS_KEY_ENTER);
    CHECK(pictured("card-error", l));
    stage_close();
    os_remove("/recordings/S0003.wav");
    stage_bytes("/recordings/S9999.wav", l, 1);
    stage_open(&app_recorder);
    press(OS_KEY_ENTER);
    CHECK(pictured("limit", l));
    stage_close();
    char zeros[64] = {0};
    stage_bytes("/recordings/S9999.wav", zeros, sizeof zeros);
    stage_open(&app_recorder);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(pictured("damaged", l));
    press('r');
    CHECK(stage_is_open());
    stage_close();
    os_remove("/recordings/S9999.wav");
}
/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_NO_CARD, OS_FONT_17_BOLD, 216, 0},
        {TEXT_FULL, OS_FONT_17_BOLD, 216, 0},
        {TEXT_ERROR, OS_FONT_17_BOLD, 216, 0},
        {TEXT_LIMIT, OS_FONT_17_BOLD, 216, 0},
        {TEXT_BUSY, OS_FONT_17_BOLD, 216, 0},
        {TEXT_CORRUPT, OS_FONT_17_BOLD, 216, 0},
        {TEXT_PUT_CARD, OS_FONT_14, 216, 0},
        {TEXT_STOP, OS_FONT_14, 216, 0},
        {TEXT_TO_LIST, OS_FONT_14, 216, 0},
        {TEXT_DELETE_OLD, OS_FONT_14, 216, 0},
        {TEXT_RETRY, OS_FONT_14, 216, 0},
        {TEXT_CONFIRM, OS_FONT_17_BOLD, 216, 0},
        {TEXT_YES, OS_FONT_14, 216, 0},
        {TEXT_TITLE, OS_FONT_19_BOLD, 170, 0},
        {TEXT_READY, OS_FONT_12_BOLD, 216, 0},
        {TEXT_START, OS_FONT_15_BOLD, 196, 0},
        {TEXT_RECORDING, OS_FONT_15_BOLD, 150, 0},
        {TEXT_RECORDING, OS_FONT_12_BOLD, 160, 0},
        {TEXT_PLAYING, OS_FONT_12_BOLD, 160, 0},
        {TEXT_PAUSE, OS_FONT_12_BOLD, 160, 0},
        {TEXT_EMPTY, OS_FONT_14, 216, 0},
    };
    WORDS_FIT(places);
}

int main(void)
{
    for (int i = 0; i < LANGUAGES; i++) {
        stage_language(languages[i]);
        stage_open(&app_recorder);
        CHECK(pictured("empty", languages[i]));
        stage_close();
    }
    stage_language("pl");
    last_words();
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
    troubles("pl");
    for (int i = 0; i < LANGUAGES; i++)
        troubles(languages[i]);
    words();
    TEST_END();
}
