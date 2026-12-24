#include "test.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_nami;
static void press(unsigned code)
{
    stage_press(code, 0);
}
int main(void)
{
    stage_language("pl");
    stage_reply_text("Dom\tNavidrome\nStudio\tSubsonic");
    stage_open(&app_nami);
    CHECK(stage_picture("servers"));
    stage_reply_text(
        "52\tMierzeja\tPola "
        "K.\t2026\n12\tPasma\tLeśny\t\n63\tOkręgi\tMira\t\n37\tLinie\tRuna\t\n25\tPryzmat\tDuo "
        "Zero\t");
    press(OS_KEY_ENTER);
    CHECK(stage_picture("covers"));
    stage_reply_text("Sztorm\t226\thttps://example.invalid/a\nNurt\t275\thttps://example.invalid/"
                     "b\nDaleko\t217\thttps://example.invalid/c");
    press(OS_KEY_ENTER);
    CHECK(stage_picture("album"));
    CHECK(!strcmp(stage_request(NULL, NULL), "0\t52"));
    stage_reply_text("");
    press('n');
    CHECK(!strcmp(stage_request(NULL, NULL), "0\t52\t1"));
    press(OS_KEY_ENTER);
    const os_track_t *list;
    CHECK_EQ(stage_tracks(&list), 3);
    stage_wait(82550);
    press(' ');
    CHECK(stage_picture("player"));
    press(OS_KEY_RIGHT);
    stage_wait(500);
    os_playing_t st;
    CHECK(stage_playing(&st));
    CHECK_EQ(st.track, 1);
    press('x');
    press(OS_KEY_ESC);
    press(OS_KEY_ESC);
    press(OS_KEY_DOWN);
    stage_reply_text("");
    press(OS_KEY_ENTER);
    CHECK(!strcmp(stage_request(NULL, NULL), "1\t0"));
    /* The row below the servers opens the system's form, and says where
     * else it is on a system without one. */
    const char *action;
    press(OS_KEY_DOWN);
    stage_reply_text("Dom\tNavidrome");
    press(OS_KEY_ENTER);
    stage_request(&action, NULL);
    CHECK(!strcmp(action, "settings"));
    press(OS_KEY_ENTER);
    stage_request(&action, NULL);
    CHECK(!strcmp(action, "servers"));
    press('x');
    stage_account_form(true);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    press('r');
    stage_request(&action, NULL);
    CHECK(!strcmp(action, "servers"));
    stage_close();
    /* The only server opens at once, but not again after Esc. */
    stage_services(true);
    stage_reply_text("Dom\tNavidrome");
    stage_open(&app_nami);
    CHECK(!strcmp(stage_request(&action, NULL), "0\t0") && !strcmp(action, "albums"));
    stage_reply(NULL, OS_DENIED);
    stage_wait(200);
    press('r');
    stage_reply_text("Dom\tNavidrome");
    stage_wait(200);
    stage_request(&action, NULL);
    CHECK(!strcmp(action, "servers"));
    stage_close();
    stage_services(false);
    stage_open(&app_nami);
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    TEST_END();
}
