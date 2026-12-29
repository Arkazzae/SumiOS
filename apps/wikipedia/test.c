#include "test.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_wikipedia;

int main(void)
{
    static const char body[] = "Łódź jest miastem w środkowej Polsce.\n\nPrzykładowy wpis do "
                               "testów czytnika.\nDruga część tekstu.\nKoniec artykułu.";
    unsigned char book[8 + 4 * 104 + sizeof body - 1] = "SWK1\4";
    const char *names[] = {"Gdańsk", "Kraków", "Wrocław", "Łódź"};
    for (int i = 0; i < 4; i++) {
        unsigned char *p = book + 8 + 104 * i;
        memcpy(p, names[i], strlen(names[i]));
        p[96] = 168;
        p[97] = 1;
        p[100] = sizeof body - 1;
    }
    memcpy(book + 424, body, sizeof body - 1);
    stage_card_in(false);
    stage_open(&app_wikipedia);
    CHECK(stage_picture("no-card"));
    stage_card_in(true);
    stage_press('r', 0);
    CHECK(stage_picture("empty"));
    stage_close();
    stage_language("ru");
    stage_open(&app_wikipedia);
    CHECK(stage_picture("empty-ru"));
    stage_close();
    stage_language("pl");
    stage_bytes("/wiki/demo.swk", book, sizeof book);
    stage_bytes("/wiki/error.swk", book, sizeof book - 1);
    stage_open(&app_wikipedia);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing());
    for (int i = 0; i < 3; i++)
        stage_press(OS_KEY_DOWN, 0);
    for (int i = 0; i < 3; i++)
        stage_press(OS_KEY_UP, 0);
    CHECK(stage_picture("index"));
    stage_type("łó");
    CHECK(stage_picture("search"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!stage_typing());
    CHECK(stage_picture("article"));
    stage_press(OS_KEY_DOWN, 0);
    CHECK(stage_picture("next"));
    stage_press(OS_KEY_UP, 0);
    CHECK(stage_picture("article"));
    stage_press(OS_KEY_ESC, 0);
    stage_type("x");
    CHECK(stage_picture("none"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("invalid"));
    stage_close();
    TEST_END();
}
