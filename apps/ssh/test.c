#include "test.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_ssh;
static void press(unsigned code)
{
    stage_press(code, 0);
}
/* Opens the app and lets it wait: no word before 0.4 s, then the reason. */
static void waits(const os_app_t *app)
{
    stage_services(true);
    stage_open(app);
    CHECK(stage_picture("first"));
    stage_wait(350);
    CHECK(stage_picture("first"));
    stage_wait(100);
    CHECK(stage_picture("loading"));
    press(OS_KEY_ESC); /* Stops waiting, and does not claim that there is nothing. */
    CHECK(stage_is_open() && stage_picture("cancelled"));
    stage_services(false);
    stage_close();
}
static void opened(const os_app_t *app, const char *language, int answer, const char *picture)
{
    stage_language(language);
    stage_reply(NULL, answer);
    stage_open(app);
    CHECK(stage_picture(picture));
    stage_close();
}
int main(void)
{
    waits(&app_ssh);
    opened(&app_ssh, "pl", OS_UNCONFIGURED, "setup-pl");
    opened(&app_ssh, "ru", OS_OFFLINE, "offline-ru");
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
    /* The last answer stays until the next one, or until it takes long. */
    stage_services(true);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("sent"));
    stage_wait(450);
    CHECK(stage_picture("running-pl"));
    stage_reply(NULL, OS_OFFLINE);
    stage_wait(150);
    CHECK(stage_picture("shell-offline-pl"));
    stage_services(false);
    stage_reply(NULL, OS_FAILED_REQUEST);
    press(OS_KEY_ENTER);
    press(OS_KEY_ESC);
    CHECK(!stage_typing());
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    TEST_END();
}
