#include "test.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_docker;
static void press(unsigned code)
{
    stage_press(code, 0);
}
int main(void)
{
    stage_language("pl");
    stage_reply_text("Dom\tNAS\nPracownia\tLinux");
    stage_open(&app_docker);
    CHECK(stage_picture("hosts"));
    stage_reply_text("a\tnavidrome\trunning\tmusic:1\nb\tassistant\trunning\thome:"
                     "1\nc\tbackup\tpaused\tbackup:2\nd\tphotos\texited\tphotos:3");
    press(OS_KEY_ENTER);
    CHECK(stage_picture("containers"));
    press(OS_KEY_ENTER);
    stage_reply_text("Ready on :4533\nLibrary scan complete\n5 albums");
    press(OS_KEY_ENTER);
    CHECK(stage_picture("logs"));
    press(OS_KEY_ESC);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    const char *action;
    stage_request(&action, NULL);
    CHECK(!strcmp(action, "logs"));
    press(OS_KEY_ESC);
    press(OS_KEY_ENTER);
    stage_reply(NULL, OS_DENIED);
    press(OS_KEY_ENTER);
    CHECK(!strcmp(stage_request(&action, NULL), "0\na"));
    CHECK(!strcmp(action, "stop"));
    stage_close();
    TEST_END();
}
