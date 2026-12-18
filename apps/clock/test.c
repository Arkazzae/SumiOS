#include <string.h>

#include "stage/stage.h"
#include "test.h"

extern const os_app_t app_clock;

static void at(int hour, int minute)
{
    stage_time(&(os_time_t){2026, 12, 17, 3, (uint8_t)hour, (uint8_t)minute, 0, 60});
}

static void world(void)
{
    /* The first time it says where the other screens are. */
    stage_open(&app_clock);
    CHECK(!stage_typing());
    CHECK(stage_picture("first"));

    /* The sky follows the time of day in each city. */
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_LEFT, 0);
    CHECK(stage_picture("world"));
    at(17, 40);
    stage_wait(60000);

    /* Enter adds a city, found by the start of its name. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing());
    stage_type("sax");
    CHECK(stage_picture("no-city"));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_type("o");
    CHECK(stage_picture("search"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!stage_typing());
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_UP, 0);
    CHECK(stage_picture("scrolled"));

    /* Where you are can only be a city with the time of the device. */
    stage_press(OS_KEY_ENTER, 0);
    stage_type("Tokyo");
    CHECK(stage_picture("not-here"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("Kath\n");
    stage_press(OS_KEY_DOWN, 0);

    /* Backspace asks first, on Keep. Enter, Esc and any other key keep the city. */
    static uint16_t before[GFX_W * GFX_H];
    memcpy(before, stage_pixels(), sizeof before);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("remove"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!memcmp(stage_pixels(), before, sizeof before));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!memcmp(stage_pixels(), before, sizeof before));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_TAB, 0);
    CHECK(!memcmp(stage_pixels(), before, sizeof before));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("remove-chosen"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("changed"));

    /* Without the time there is nothing to show. */
    stage_time(NULL);
    stage_wait(60000);
    CHECK(stage_picture("no-time"));
    at(14, 5);
    stage_wait(1000);
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

static void timer(void)
{
    stage_open(&app_clock);
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_typing());
    CHECK(stage_picture("timer-new"));

    /* Digits set the time like on a microwave oven, letters the name. */
    stage_type("100Pasta0");
    CHECK(stage_picture("timer-typed"));
    stage_press(OS_KEY_ENTER, 0);
    const os_card_t *card = stage_home_card();
    CHECK(card && !strcmp(card->title, "Pasta") && card->end - card->start == 600000000);

    /* The orange part is the time that is left. */
    stage_wait(328000);
    CHECK(stage_picture("timer"));
    /* What it drew bit by bit is what it draws at once. */
    stage_close();
    stage_open(&app_clock);
    CHECK(stage_picture("timer"));
    unsigned drawn = stage_drawn();
    stage_wait(10000);
    CHECK(stage_drawn() - drawn <= 10 * 8);

    /* It goes on while the app is closed. */
    stage_close();
    stage_wait(100000);
    stage_open(&app_clock);
    CHECK(stage_home_card());
    CHECK(stage_picture("timer-later"));

    /* Paused, it leaves no card. Backspace sets it back, and Enter starts the same again. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!stage_home_card());
    CHECK(stage_picture("timer-paused"));
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("timer-typed"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_home_card());

    /* At the end it says so, and rings for a minute unless a key stops it. */
    stage_press(OS_KEY_TAB, 0);
    stage_wait(600000);
    CHECK(stage_picture("timer-done"));
    CHECK_EQ(stage_tone(), 1760);
    stage_wait(2000);
    CHECK_EQ(stage_tone(), 1760);
    stage_press('a', 0);
    stage_wait(3000);
    CHECK_EQ(stage_tone(), 0);
    CHECK(stage_picture("timer-again"));

    /* A long name gives way, Backspace takes back what was typed. */
    stage_type("Soft-boiled eggs for everyone 4530");
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("timer-long"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("timer-again"));
}

static void stopwatch(void)
{
    stage_open(&app_clock);
    stage_press(OS_KEY_TAB, 0);
    CHECK(!stage_typing());
    CHECK(stage_picture("stopwatch-new"));

    /* Hundredths while it runs, and Space takes a lap. */
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(21400);
    stage_press(' ', 0);
    stage_wait(62050);
    CHECK(stage_picture("stopwatch"));
    unsigned drawn = stage_drawn();
    stage_wait(1000);
    CHECK(stage_drawn() - drawn >= 55);

    /* It goes on while the app is closed. */
    stage_close();
    stage_wait(3600000);
    stage_open(&app_clock);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("stopwatch-hour"));
    drawn = stage_drawn();
    stage_wait(1000);
    CHECK_EQ(stage_drawn(), drawn);
    stage_press(' ', 0);
    CHECK(stage_picture("stopwatch-hour"));
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("stopwatch-new"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

/* `now` starts again after the device restarts. The clock of the device says how much time passed.
 */
static void restart(void)
{
    at(12, 0);
    stage_open(&app_clock);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_TAB, 0);
    stage_type("1000\n");
    stage_close();
    at(12, 2);
    stage_open(&app_clock);
    CHECK(stage_picture("timer-restarted"));
    stage_close();

    /* A saved value that makes no sense means starting fresh. */
    unsigned char saved[1024];
    size_t size = os_load("clock", saved, sizeof saved);
    saved[3] = 200;
    os_save("clock", saved, size);
    at(14, 5);
    stage_open(&app_clock);
    CHECK(stage_picture("first"));
    stage_close();
    os_save("clock", saved, 1);
    stage_open(&app_clock);
    CHECK(stage_picture("first"));
}

static void polish(void)
{
    stage_close();
    stage_forget();
    stage_language("pl");
    stage_open(&app_clock);
    CHECK(stage_picture("pl-world"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("pl-type-city"));
    stage_type("Londyn\n");
    CHECK(!stage_typing());
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("pl-remove"));
    stage_press(OS_KEY_ESC, 0);

    stage_press(OS_KEY_TAB, 0);
    stage_type("130\n");
    const os_card_t *card = stage_home_card();
    CHECK(card && !strcmp(card->title, "Minutnik") && !strcmp(card->line, "z 1:30") &&
          !strcmp(card->alert, "Czas minął"));
    stage_wait(5000);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("pl-paused"));

    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(21340);
    stage_press(' ', 0);
    CHECK(stage_picture("pl-stopwatch"));
    stage_close();
}

int main(void)
{
    world();
    timer();
    stopwatch();
    restart();
    polish();
    TEST_END();
}
