#include "test.h"
#include "stage/stage.h"
extern const os_app_t app_flashcards;
int main(void)
{
    stage_language("pl");
    stage_card_in(false);
    stage_open(&app_flashcards);
    CHECK(stage_picture("no-card"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing());
    CHECK(stage_picture("question"));
    stage_type("warszawa\n");
    CHECK(!stage_typing());
    CHECK(stage_picture("answer"));
    stage_press(OS_KEY_RIGHT, 0);
    stage_close();
    stage_card_in(true);
    stage_open(&app_flashcards);
    CHECK(stage_picture("example"));
    stage_close();
    stage_language("ru");
    stage_open(&app_flashcards);
    CHECK(stage_picture("example-ru"));
    stage_close();
    stage_language("pl");
    stage_file("/flashcards/a.tsv", "4+5\t9\r\nDog\tPies\n");
    stage_file("/flashcards/b.tsv", "bad");
    stage_open(&app_flashcards);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("resumed"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("8\n");
    stage_press(OS_KEY_ENTER, 0);
    stage_type("pies\n");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("review"));
    stage_press(OS_KEY_ENTER, 0);
    stage_type("9\n");
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("done"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("invalid"));
    stage_close();
    TEST_END();
}
