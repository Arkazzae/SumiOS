#include "picker.h"
#include "stage/stage.h"
#include "test.h"
extern const os_app_t app_flashcards;
/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_EXAMPLE, OS_FONT_15_BOLD, 209, 0},
        {TEXT_DONE, OS_FONT_17_BOLD, 216, 0},
        {TEXT_RETRY, OS_FONT_14_BOLD, 216, 0},
        {TEXT_AGAIN, OS_FONT_14_BOLD, 216, 0},
        {TEXT_QUESTION, OS_FONT_14_BOLD, 145, 0},
        {TEXT_ANSWER, OS_FONT_14_BOLD, 145, 0},
        {TEXT_CORRECT, OS_FONT_14_BOLD, 145, 0},
        {TEXT_WRONG, OS_FONT_14_BOLD, 145, 0},
        {TEXT_REVEAL, OS_FONT_12_BOLD, 216, 0},
        {TEXT_GRADE, OS_FONT_12_BOLD, 216, 0},
    };
    picker_fits();
    WORDS_FIT(places);
}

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
    for (int i = 0; i < LANGUAGES; i++) {
        stage_language(languages[i]);
        stage_open(&app_flashcards);
        CHECK(pictured("example", languages[i]));
        stage_close();
    }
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
    stage_file("/work/week/a.tsv", "4+5\t9\r\nDog\tPies\n");
    stage_opened("/work/week/a.tsv");
    stage_open(&app_flashcards);
    CHECK(stage_picture("done")); /* The deck's own progress, without the sample. */
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    stage_file("/bad.TSV", "wrong");
    stage_opened("/bad.TSV");
    stage_open(&app_flashcards);
    CHECK(!stage_typing());
    stage_file("/bad.TSV", "hello\thej\n");
    stage_press('r', 0);
    CHECK(stage_typing());
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    stage_opened("/gone.tsv");
    stage_open(&app_flashcards);
    CHECK(!stage_typing());
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    words();
    TEST_END();
}
