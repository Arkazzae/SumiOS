#include "stage/stage.h"
#include "test.h"
#include "vacancy.h"
#include <string.h>
extern const os_app_t app_docker;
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
/* Without a network. */
static void offline(const char *language)
{
    stage_language(language);
    stage_reply(NULL, OS_OFFLINE);
    stage_open(&app_docker);
    CHECK(pictured("offline", language));
    stage_close();
}
/* A host opens: the places of its containers, then why there are none. */
static void bare_host(const char *language)
{
    stage_language(language);
    stage_reply_text("Dom\tNAS\nPracownia\tLinux");
    stage_open(&app_docker);
    stage_services(true);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("host-first"));
    stage_wait(450);
    CHECK(pictured("host-loading", language));
    stage_reply(NULL, OS_FAILED_REQUEST);
    stage_wait(150);
    CHECK(pictured("host-failed", language));
    stage_reply_text("");
    press('r');
    stage_wait(150);
    CHECK(pictured("no-containers", language));
    stage_reply_text("a\tnavidrome\trunning\tmusic:1");
    press('r');
    stage_wait(150);
    press(OS_KEY_ENTER);
    stage_reply_text("");
    press(OS_KEY_ENTER);
    stage_wait(150);
    CHECK(pictured("no-logs", language));
    stage_services(false);
    stage_close();
}
/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_EMPTY, OS_FONT_17_BOLD, 216, 0},
        {TEXT_EMPTY_HINT, OS_FONT_14, 134, 2},
        {TEXT_NO_LOGS, OS_FONT_17_BOLD, 216, 0},
        {TEXT_NO_LOGS_HINT, OS_FONT_14, 134, 2},
        {TEXT_HOSTS, OS_FONT_12, 100, 0},
        {TEXT_LOGS, OS_FONT_19_BOLD, 216, 0},
        {TEXT_START, OS_FONT_19_BOLD, 216, 0},
        {TEXT_STOP, OS_FONT_19_BOLD, 216, 0},
        {TEXT_RESTART, OS_FONT_19_BOLD, 216, 0},
        {TEXT_CONFIRM, OS_FONT_14_BOLD, 216, 0},
        {TEXT_CANCEL, OS_FONT_12, 216, 0},
        {TEXT_RUNNING, OS_FONT_12_BOLD, 86, 0},
        {TEXT_PAUSED, OS_FONT_12_BOLD, 86, 0},
        {TEXT_STOPPED, OS_FONT_12_BOLD, 86, 0},
    };
    vacancy_fits();
    WORDS_FIT(places);
}
int main(void)
{
    waits(&app_docker);
    opened(&app_docker, "pl", OS_UNCONFIGURED, "setup-pl");
    for (int i = 0; i < LANGUAGES; i++)
        offline(languages[i]);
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
    for (int i = 0; i < LANGUAGES; i++)
        bare_host(languages[i]);
    words();
    TEST_END();
}
