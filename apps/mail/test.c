#include "test.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_mail;
static void press(unsigned code)
{
    stage_press(code, 0);
}
int main(void)
{
    stage_language("pl");
    stage_reply(NULL, OS_OFFLINE);
    stage_open(&app_mail);
    CHECK(stage_picture("offline"));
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
    stage_forget();
    stage_language("ru");
    stage_reply_text("");
    stage_open(&app_mail);
    press('c');
    stage_type("d@example.org\nВстреча\nУвидимся в субботу?");
    CHECK(stage_picture("write-ru"));
    stage_close();
    TEST_END();
}
