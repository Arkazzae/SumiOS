#include "stage/stage.h"
#include "test.h"
#include "words.h"
extern const os_app_t app_remote;
static void press(unsigned code)
{
    stage_press(code, 0);
}
static void troubles(const char *language)
{
    stage_language(language);
    stage_open(&app_remote);
    press(OS_KEY_ENTER);
    stage_id("level"); /* Has no right to the light. */
    press(OS_KEY_ENTER);
    CHECK(pictured("no-light", language));
    stage_id(NULL);
    press(OS_KEY_ENTER);
    CHECK(stage_ir());
    press(OS_KEY_ESC);
    stage_values_full(true);
    press(OS_KEY_DELETE);
    press(OS_KEY_ENTER);
    CHECK(pictured("not-saved", language));
    stage_values_full(false);
    stage_close();
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_TITLE, OS_FONT_19_BOLD, 142, 0},
        {TEXT_ERROR, OS_FONT_17_BOLD, 136, 2},
        {TEXT_RETRY, OS_FONT_14, 136, 2},
        {TEXT_FULL, OS_FONT_17_BOLD, 136, 2},
        {TEXT_LOST, OS_FONT_14, 136, 2},
        {TEXT_ADD, OS_FONT_15, 192, 0},
        {TEXT_POWER, OS_FONT_12, 57, 0},
        {TEXT_LEVEL, OS_FONT_12, 57, 0},
        {TEXT_CHANNEL, OS_FONT_12, 49, 0},
        {TEXT_MUTE, OS_FONT_12, 41, 0},
        {TEXT_NAME, OS_FONT_19_BOLD, 216, 0},
        {TEXT_REMOVE, OS_FONT_17_BOLD, 216, 0},
        {TEXT_CONFIRM, OS_FONT_14, 216, 0},
        {TEXT_TEST, OS_FONT_19_BOLD, 216, 0},
        {TEXT_WORKED, OS_FONT_19_BOLD, 216, 0},
        {TEXT_SEND, OS_FONT_15_BOLD, 216, 0},
        {TEXT_NEXT, OS_FONT_15_BOLD, 96, 0},
        {TEXT_YES, OS_FONT_15_BOLD, 96, 0},
        {TEXT_TV, OS_FONT_15_BOLD, 182, 0},
    };
    WORDS_FIT(places);
}

int main(void)
{
    stage_language("pl");
    stage_file("/remote.txt", "Test;NEC;21;22;23;24;25;26;27\n");
    stage_open(&app_remote);
    CHECK(stage_picture("list"));
    press(OS_KEY_ENTER);
    press(OS_KEY_RIGHT);
    CHECK(stage_picture("tv"));
    CHECK(!stage_ir());
    press(OS_KEY_ENTER);
    CHECK(stage_ir() == 0x402);
    press('p');
    CHECK(stage_ir() == 0x408);
    press(OS_KEY_ESC);
    press(OS_KEY_UP);
    press(OS_KEY_ENTER);
    press(OS_KEY_LEFT);
    CHECK(!stage_ir());
    press(OS_KEY_ENTER);
    CHECK(stage_ir() == 0x2122);
    CHECK(stage_picture("find"));
    press(OS_KEY_ENTER);
    stage_type("Salon\n");
    stage_close();
    stage_open(&app_remote);
    press(OS_KEY_DOWN);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    press('m');
    CHECK(stage_ir() == 0x2127);
    stage_close();
    troubles("pl");
    for (int i = 0; i < LANGUAGES; i++)
        troubles(languages[i]);
    words();
    TEST_END();
}
