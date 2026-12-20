#include "test.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_ssh;
static void press(unsigned code)
{
    stage_press(code, 0);
}
int main(void)
{
    stage_language("pl");
    stage_reply_text("Dom\tNAS\nPracownia\tLinux");
    stage_open(&app_ssh);
    CHECK(stage_picture("hosts"));
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(stage_typing());
    stage_type("pwd");
    stage_reply_text("/home/ola");
    press(OS_KEY_ENTER);
    CHECK(!strcmp(stage_request(NULL, NULL), "1\npwd"));
    press(OS_KEY_UP);
    CHECK(stage_picture("shell"));
    stage_reply(NULL, OS_FAILED_REQUEST);
    press(OS_KEY_ENTER);
    press(OS_KEY_ESC);
    CHECK(!stage_typing());
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    TEST_END();
}
