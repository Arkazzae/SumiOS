#include "stage/stage.h"
#include "test.h"
#include "vacancy.h"
#include <string.h>
extern const os_app_t app_mail;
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
    stage_open(&app_mail);
    CHECK(pictured("offline", language));
    stage_close();
}
static void writes(const char *language)
{
    stage_forget();
    stage_language(language);
    stage_reply_text("");
    stage_open(&app_mail);
    press('c');
    stage_type("d@example.org\nВстреча\nУвидимся в субботу?");
    CHECK(pictured("write", language));
    stage_close();
}
/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_MAIL, OS_FONT_19_BOLD, 216, 0},
        {TEXT_EMPTY, OS_FONT_17_BOLD, 216, 0},
        {TEXT_COMPOSE, OS_FONT_14, 134, 2},
        {TEXT_STORAGE, OS_FONT_14, 134, 2},
        {TEXT_UNCONFIRMED, OS_FONT_14, 134, 2},
        {TEXT_DRAFT, OS_FONT_14, 134, 2},
        {TEXT_SENT, OS_FONT_14, 134, 2},
        {TEXT_REPLACE, OS_FONT_14, 134, 2},
        {TEXT_INVALID, OS_FONT_14, 134, 2},
        {TEXT_STORAGE, OS_FONT_14_BOLD, 216, 0},
        {TEXT_UNCONFIRMED, OS_FONT_14_BOLD, 216, 0},
        {TEXT_DRAFT, OS_FONT_14_BOLD, 216, 0},
        {TEXT_SENT, OS_FONT_14_BOLD, 216, 0},
        {TEXT_REPLACE, OS_FONT_14_BOLD, 216, 0},
        {TEXT_INVALID, OS_FONT_14_BOLD, 216, 0},
        {TEXT_SELF, OS_FONT_12, 120, 0},
        {TEXT_TO, OS_FONT_14_BOLD, 60, 0},
        {TEXT_SEND, OS_FONT_12_BOLD, 130, 0},
        {TEXT_SUBJECT, OS_FONT_14, 216, 0},
        {TEXT_CONFIRM, OS_FONT_17_BOLD, 216, 0},
        {TEXT_DISCARD, OS_FONT_17_BOLD, 216, 0},
        {TEXT_CANCEL, OS_FONT_14, 216, 0},
    };
    vacancy_fits();
    WORDS_FIT(places);
}
int main(void)
{
    waits(&app_mail);
    opened(&app_mail, "en", 0, "empty");
    opened(&app_mail, "pl", OS_UNCONFIGURED, "setup-pl");
    opened(&app_mail, "pl", OS_FAILED_REQUEST, "failed-pl");
    for (int i = 0; i < LANGUAGES; i++)
        offline(languages[i]);
    stage_language("pl");
    stage_reply(NULL, OS_OFFLINE);
    stage_open(&app_mail);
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
    stage_reply_text("Ola Mazur\tOkładki do Nami\t10:42\tu\tola@example.org\t41:2\nMichał "
                     "Nowak\tJutro w pracowni\t9:18\tu*\tm@example.org\t41:1\nStudio "
                     "Północ\tZdjęcia z Gdyni\twczoraj\t\ts@example.org\t41:0");
    stage_open(&app_mail);
    CHECK(stage_picture("list"));
    press(OS_KEY_DOWN);
    CHECK(stage_picture("starred"));
    press(OS_KEY_UP);
    stage_reply_text("Podeślę dziś nowe okładki. Wolisz zachód nad morzem czy góry we mgle?");
    press(OS_KEY_ENTER);
    CHECK(stage_picture("read"));
    press('r');
    CHECK(stage_typing());
    stage_type("Zachód nad morzem!\nPasuje do Mierzei.");
    CHECK(stage_picture("reply"));
    stage_close();
    stage_open(&app_mail);
    press('c');
    CHECK(stage_picture("reply"));
    stage_press(OS_KEY_ENTER, OS_CTRL);
    const char *op;
    stage_request(&op, NULL);
    CHECK(strcmp(op, "send"));
    stage_reply(NULL, OS_OFFLINE);
    press(OS_KEY_ENTER);
    const char *body = stage_request(&op, NULL);
    CHECK(!strcmp(op, "send"));
    CHECK(!strcmp(
        body,
        "ola@example.org\tRe: Okładki do Nami\t41:2\nZachód nad morzem!\nPasuje do Mierzei."));
    stage_press(OS_KEY_ENTER, OS_CTRL);
    stage_reply_text("");
    press(OS_KEY_ENTER);
    CHECK(!stage_typing());
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    stage_reply_text("malformed");
    stage_open(&app_mail);
    press('c');
    stage_type("user@example.org\nHello\nMy text");
    stage_press(OS_KEY_ENTER, OS_CTRL);
    press(OS_KEY_ESC);
    press(OS_KEY_ESC);
    stage_close();
    /* The draft is named in the empty inbox. */
    opened(&app_mail, "en", 0, "draft");
    for (int i = 0; i < LANGUAGES; i++)
        writes(languages[i]);
    words();
    TEST_END();
}
