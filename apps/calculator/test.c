#include <string.h>

#include "stage/stage.h"
#include "test.h"

extern const os_app_t app_calculator;

static void clear(void)
{
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
}

/* The saved tape without the version byte and the line being typed. */
static size_t saved(char *tape)
{
    char value[1024];
    size_t size = os_load("tape", value, sizeof value);
    CHECK(size >= 66 && size <= 1024);
    memcpy(tape, value + 66, size - 66);
    return size - 66;
}

int main(void)
{
    stage_open(&app_calculator);
    CHECK(stage_typing());
    CHECK(stage_picture("empty"));

    /* The result follows the line, and Enter moves it up. */
    stage_type("1240/12\n103.33x1.23");
    CHECK(stage_picture("tape"));

    /* An unfinished line keeps the last result it had, dimmed. Enter says what is missing. */
    clear();
    stage_type("12*");
    CHECK(stage_picture("unfinished"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("missing"));
    /* Another operator replaces the last one, a second point is not taken. */
    stage_type("/+3..5");
    CHECK(stage_picture("replaced"));

    /* Twelve digits are enough for 0.1 + 0.2 to be 0.3. An operator goes on from the result. */
    clear();
    stage_type("0,1+0,2\n");
    CHECK(stage_picture("point-three"));
    stage_type("*1000000");
    CHECK(stage_picture("continued"));

    /* Long results get smaller type, then fewer digits, then E notation. */
    clear();
    stage_type("123456789x9");
    CHECK(stage_picture("smaller"));
    /* A digit after a finished line starts a new one. */
    stage_type("\n2/3");
    CHECK(stage_picture("thirds"));
    clear();
    stage_type("9^30");
    CHECK(stage_picture("e-notation"));

    /* Precedence, a negative result, and a percentage of what comes before it. */
    clear();
    stage_type("2+3x4^2-60\n200+10%");
    CHECK(stage_picture("percent"));

    /* Errors are said in words after Enter. */
    clear();
    stage_type("7/(2-2)\n");
    CHECK(stage_picture("division-by-zero"));
    clear();
    stage_type("10^400\n");
    CHECK(stage_picture("too-large"));
    clear();
    stage_type("(-8)^0.5\n");
    CHECK(stage_picture("not-real"));

    /* Up brings back earlier lines, Down returns to what was being typed. */
    clear();
    stage_type("5");
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_UP, 0);
    CHECK(stage_picture("recalled"));
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);

    /* A long line shows its end. */
    stage_type("(1+2+3+4+5+6+7+8+9+10+11+12+13+14+15+16+17+18+19)/1.5");
    CHECK(stage_picture("long"));
    for (int i = 0; i < 4; i++)
        stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("long-erased"));

    /* Closing keeps the tape and the line. */
    stage_close();
    stage_open(&app_calculator);
    CHECK(stage_picture("long-erased"));

    /* Esc clears the line, and on an empty line leaves. */
    clear();
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());

    /* The tape keeps as many lines as fit in one saved value, the newest. */
    char tape[1024];
    const char lines[] = "1240/12\0000.1+0.2\000123456789*9\0002+3*4^2-60\0005";
    CHECK_EQ(saved(tape), sizeof lines);
    CHECK(!memcmp(tape, lines, sizeof lines));
    stage_open(&app_calculator);
    for (int i = 0; i < 100; i++)
        stage_type("1234567+7654321\n");
    stage_close();
    size_t size = saved(tape);
    CHECK(size > 1024 - 66 - 16 && size <= 1024 - 66);
    CHECK(!memcmp(tape, "1234567+7654321", 16));

    /* A broken saved value means starting fresh. */
    char bad[70] = {1};
    memcpy(bad + 66, "1+", 3);
    os_save("tape", bad, sizeof bad);
    stage_open(&app_calculator);
    CHECK(stage_picture("empty"));
    stage_close();
    os_save("tape", "\2", 1);
    stage_open(&app_calculator);
    CHECK(stage_picture("empty"));
    TEST_END();
}
