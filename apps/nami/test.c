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
    stage_close();
    stage_open(&app_nami);
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    TEST_END();
}
