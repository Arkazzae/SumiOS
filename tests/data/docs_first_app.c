/* Runs the app of docs/first-app.md after step STEP. tests/test_docs.py builds it. */
#include "stage/stage.h"
#include "test.h"

extern const os_app_t app_tally;

int main(void)
{
    stage_open(&app_tally);
    CHECK(stage_picture(STEP < 4 ? "zero" : "ring-zero"));
    for (int i = 0; i < 7; i++)
        stage_press(OS_KEY_ENTER, 0);
    stage_wait(500);
    CHECK(stage_picture(STEP < 2 ? "zero" : STEP < 4 ? "seven" : "ring-seven"));
    unsigned drawn = stage_drawn();
    stage_wait(1000);
    CHECK_EQ(stage_drawn(), drawn); /* Nothing moves, so nothing is drawn. */
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());

    stage_open(&app_tally);
    CHECK(stage_picture(STEP < 3 ? "zero" : STEP < 4 ? "seven" : "ring-seven"));
    TEST_END();
}
