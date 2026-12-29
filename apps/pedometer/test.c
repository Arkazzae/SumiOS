#include "test.h"
#include "stage/stage.h"
#include "words.h"
extern const os_app_t app_pedometer;

static void walk(void)
{
    stage_tilt(&(os_tilt_t){0, 0, 810});
    stage_wait(130);
    stage_tilt(&(os_tilt_t){0, 0, 1240});
    stage_wait(130);
    stage_tilt(&(os_tilt_t){0, 0, 1000});
    stage_wait(210);
}

static os_steps_t read_steps(void)
{
    os_steps_t v = {0};
    CHECK(os_steps(OS_STEPS_READ, &v));
    return v;
}

/* Every text has room where it stands. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_ON, OS_FONT_12_BOLD, 106, 0},
        {TEXT_OFF, OS_FONT_12_BOLD, 106, 0},
        {TEXT_STEPS, OS_FONT_14_BOLD, 110, 0},
        {TEXT_PAUSE, OS_FONT_14_BOLD, 110, 0},
        {TEXT_REACHED, OS_FONT_12_BOLD, 110, 0},
        {TEXT_RESET, OS_FONT_12_BOLD, 216, 0},
        {TEXT_SAVE, OS_FONT_12_BOLD, 216, 0},
        {TEXT_RESUME, OS_FONT_12_BOLD, 216, 0},
        {TEXT_SENSOR, OS_FONT_12_BOLD, 216, 0},
        {TEXT_HINT, OS_FONT_12_BOLD, 216, 0},
    };
    WORDS_FIT(places);
    for (int l = 0; l < TEXT_LANGUAGES; l++) {
        char line[40];
        snprintf(line, sizeof line, "%s 8000", text_in(text_codes[l], TEXT_REMAINING));
        CHECK(fits(text_codes[l], line, OS_FONT_12, 110, 0));
    }
}

int main(void)
{
    stage_open(&app_pedometer);
    stage_wait(600);
    for (int i = 0; i < 8; i++)
        walk();
    CHECK_EQ(read_steps().count, 8);
    CHECK(stage_picture("steps"));
    stage_close();
    walk();
    stage_open(&app_pedometer);
    CHECK_EQ(read_steps().count, 8);
    stage_press('b', 0);
    CHECK(read_steps().background);
    CHECK(stage_picture("background"));
    stage_close();
    stage_wait(700);
    walk();
    walk();
    stage_language("pl");
    stage_open(&app_pedometer);
    CHECK_EQ(read_steps().count, 10);
    CHECK(stage_picture("tlo"));
    os_steps_t state;
    CHECK(!os_steps(-1, &state));
    CHECK(!os_steps(OS_STEPS_RESET, NULL));
    stage_id("clock");
    CHECK(!os_steps(OS_STEPS_RESET, &state));
    stage_id("pedometer");
    stage_press(' ', 0);
    walk();
    stage_close();
    walk();
    stage_language("en");
    stage_open(&app_pedometer);
    CHECK(read_steps().paused);
    CHECK_EQ(read_steps().count, 10);
    stage_press(' ', 0);
    stage_press('r', 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
    stage_press('r', 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(read_steps().count, 0);
    stage_wait(300);
    walk();
    CHECK_EQ(read_steps().count, 1);
    stage_close();
    stage_time(&(os_time_t){.year = 2026, .month = 12, .day = 18});
    stage_wait(1100);
    stage_open(&app_pedometer);
    CHECK_EQ(read_steps().count, 0);
    stage_press('b', 0);
    CHECK(!read_steps().background);
    stage_tilt(NULL);
    stage_wait(450);
    CHECK(stage_picture("starting"));
    stage_wait(1000);
    CHECK(stage_picture("no-sensor"));
    stage_close();
    words();
    TEST_END();
}
