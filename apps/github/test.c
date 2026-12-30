#include "stage/stage.h"
#include "test.h"
#include "vacancy.h"
#include <string.h>
extern const os_app_t app_github;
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
    stage_open(&app_github);
    CHECK(pictured("offline", language));
    stage_close();
}
static void long_names(const char *language)
{
    stage_language(language);
    stage_reply_text("a-long-owner/SumiOS\ti\tКлавиатура\t#7\t7\t@ola\t1 ч\n"
                     "a-long-owner/SumiOS\tp\tИсправить поиск в Календаре\t#8\t8\t@ola\t1 ч\n"
                     "a-long-owner/SumiOS\tx\tСборка\tmain\t123\t@ola\t1 ч\n"
                     "a-long-owner/SumiOS\ti\tРадио\t#9\t9\t@ola\t2 ч");
    stage_open(&app_github);
    press(OS_KEY_DOWN);
    CHECK(pictured("list", language));
    stage_close();
}
/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_EMPTY, OS_FONT_17_BOLD, 216, 0},
        {TEXT_EMPTY_HINT, OS_FONT_14, 134, 2},
        {TEXT_INBOX, OS_FONT_12_BOLD, 100, 0},
    };
    vacancy_fits();
    WORDS_FIT(places);
}
int main(void)
{
    waits(&app_github);
    opened(&app_github, "en", 0, "empty");
    opened(&app_github, "pl", OS_UNCONFIGURED, "setup-pl");
    opened(&app_github, "pl", OS_FAILED_REQUEST, "failed-pl");
    for (int i = 0; i < LANGUAGES; i++)
        offline(languages[i]);
    stage_language("pl");
    stage_reply(NULL, OS_OFFLINE);
    stage_open(&app_github);
    CHECK(stage_picture("offline"));
    press(OS_KEY_UP); /* Has nothing to move, and the reason stays. */
    CHECK(stage_picture("offline"));
    /* Another try keeps the scene and takes only the words away. */
    stage_services(true);
    press('r');
    CHECK(stage_picture("again"));
    stage_reply(NULL, OS_OFFLINE);
    stage_wait(150);
    CHECK(stage_picture("offline"));
    stage_services(false);
    stage_close();
    stage_reply_text("Arkazzae/SumiOS\ti\tOkładki w Nami\t#42\t42\t@ola\t12 min "
                     "temu\nArkazzae/SumiOS\tp\tWidok albumu\t#43\t43\t@ola\t4 min "
                     "temu\nArkazzae/SumiOS\tx\tTesty firmware\tmain\t123\t@ola\t5 min temu");
    stage_open(&app_github);
    CHECK(stage_picture("list"));
    stage_reply_text("Dajmy okładce 96 × 96 px.\nPasek czasu zmieści się niżej.");
    press(OS_KEY_ENTER);
    CHECK(stage_picture("issue"));
    CHECK(!strcmp(stage_request(NULL, NULL), "0\ti\t42"));
    press(OS_KEY_ESC);
    press(OS_KEY_DOWN);
    stage_reply_text("nami/app.c\t+1\t−1\n  int x = 12;\n- int cover = 76;\n+ int cover = 96;\n  "
                     "draw_art(x, 10, cover);\n  return true;");
    press('d');
    CHECK(stage_picture("code"));
    press(OS_KEY_DOWN);
    press(OS_KEY_UP);
    CHECK(stage_picture("code"));
    press(OS_KEY_ESC);
    stage_reply_text("malformed");
    press('r');
    press(OS_KEY_TAB);
    CHECK(!strcmp(stage_request(NULL, NULL), "1"));
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    for (int i = 0; i < LANGUAGES; i++)
        long_names(languages[i]);
    words();
    TEST_END();
}
