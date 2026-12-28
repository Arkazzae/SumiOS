#include "test.h"
#include "stage/stage.h"
extern const os_app_t app_remote;
static void press(unsigned code)
{
    stage_press(code, 0);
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
    static const char *const languages[] = {"pl", "ru"};
    for (int i = 0; i < 2; i++) {
        char name[16];
        stage_language(languages[i]);
        stage_open(&app_remote);
        press(OS_KEY_ENTER);
        stage_id("level"); /* Has no right to the light. */
        press(OS_KEY_ENTER);
        snprintf(name, sizeof name, "no-light-%s", languages[i]);
        CHECK(stage_picture(name));
        stage_id(NULL);
        press(OS_KEY_ENTER);
        CHECK(stage_ir());
        press(OS_KEY_ESC);
        stage_values_full(true);
        press(OS_KEY_DELETE);
        press(OS_KEY_ENTER);
        snprintf(name, sizeof name, "not-saved-%s", languages[i]);
        CHECK(stage_picture(name));
        stage_values_full(false);
        stage_close();
    }
    TEST_END();
}
