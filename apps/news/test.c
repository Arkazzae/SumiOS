#include "stage/stage.h"
#include "test.h"
#include "vacancy.h"
extern const os_app_t app_news;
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
    stage_open(&app_news);
    CHECK(pictured("offline", language));
    stage_close();
}
/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_NEWS, OS_FONT_19_BOLD, 216, 0},
        {TEXT_EMPTY, OS_FONT_17_BOLD, 216, 0},
        {TEXT_EMPTY_HINT, OS_FONT_14, 134, 2},
        {TEXT_AGAIN, OS_FONT_12, 100, 0},
        {TEXT_ALL, OS_FONT_15_BOLD, 181, 0},
        {TEXT_STORAGE, OS_FONT_14_BOLD, 216, 0},
    };
    vacancy_fits();
    WORDS_FIT(places);
}
int main(void)
{
    waits(&app_news);
    opened(&app_news, "en", 0, "empty");
    opened(&app_news, "pl", OS_UNCONFIGURED, "setup-pl");
    opened(&app_news, "pl", OS_FAILED_REQUEST, "failed-pl");
    for (int i = 0; i < LANGUAGES; i++)
        offline(languages[i]);
    stage_language("pl");
    stage_reply(NULL, OS_OFFLINE);
    stage_open(&app_news);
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
    stage_reply_text("Rower w mieście\tNowy most dla pieszych otwarty już w sobotę\t9:40\tKładka "
                     "łączy oba brzegi rzeki i skraca drogę przez park o dwa kilometry. Przejazd "
                     "jest już otwarty.\nKuchnia Oli\tDlaczego chleb pęka\t8:15\tWoda\nNiebo nad "
                     "nami\tDziś widać zorzę na północy\twczoraj\tZorza");
    stage_open(&app_news);
    CHECK(stage_picture("sources"));
    press(OS_KEY_ENTER);
    CHECK(stage_picture("list"));
    press(OS_KEY_DOWN);
    CHECK(stage_picture("next"));
    press(OS_KEY_UP);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("read"));
    press(OS_KEY_DOWN);
    CHECK(stage_picture("continued"));
    press(OS_KEY_UP);
    CHECK(stage_picture("read"));
    stage_close();
    stage_open(&app_news);
    stage_reply_text("bad");
    press('r');
    press(OS_KEY_ENTER);
    CHECK(stage_picture("list"));
    press(OS_KEY_ESC);
    stage_reply(NULL, OS_OFFLINE);
    press('r');
    press(OS_KEY_ENTER);
    CHECK(stage_picture("list"));
    stage_close();
    words();
    TEST_END();
}
