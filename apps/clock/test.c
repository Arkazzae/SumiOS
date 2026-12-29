#include <string.h>

#include "stage/stage.h"
#include "test.h"
#include "text.h"
#include "words.h"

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

static const os_card_t *card_is(const char *title, const char *line, const char *alert, int minutes)
{
    const os_card_t *card = stage_home_card();
    CHECK(card);
    if (!card)
        return NULL;
    CHECK(!strcmp(card->title, title) && !strcmp(card->line, line) && !strcmp(card->alert, alert));
    CHECK_EQ((card->end - card->start) / 60000000, minutes);
    return card;
}

/* What was drawn bit by bit is what it draws at once. */
static void same_when_drawn_again(void)
{
    static uint16_t before[GFX_W * GFX_H];
    memcpy(before, stage_pixels(), sizeof before);
    stage_close();
    stage_open(&app_clock);
    CHECK(!memcmp(stage_pixels(), before, sizeof before));
}

static void to_pomodoro(void)
{
    stage_close();
    stage_forget();
    at(14, 5);
    stage_open(&app_clock);
    stage_press(OS_KEY_LEFT, 0);
}

static void pomodoro(void)
{
    /* The stopwatch says where it is until somebody has been there. */
    to_pomodoro();
    CHECK(!stage_typing());
    CHECK(stage_picture("pomodoro-new"));
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_LEFT, 0);

    /* Letters name it, the arrows set the length of the blocks, from 15 to 50 minutes. */
    stage_type(" Report");
    for (int i = 0; i < 9; i++)
        stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("pomodoro-longest"));
    for (int i = 0; i < 9; i++)
        stage_press(OS_KEY_LEFT, 0);
    CHECK(stage_picture("pomodoro-shortest"));
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_type("ss");
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("pomodoro-named"));
    /* The end of the plan moves on while nothing runs. */
    at(14, 6);
    stage_wait(60000);
    CHECK(stage_picture("pomodoro-minute-later"));
    at(14, 5);

    /* The background is the block that runs, the strip the whole plan. */
    stage_press(OS_KEY_ENTER, 0);
    card_is("Report", "1 of 4", "Time for a break", 25);
    stage_wait(9 * 60000 + 7300);
    CHECK(stage_picture("pomodoro"));
    unsigned drawn = stage_drawn();
    stage_wait(10000);
    CHECK(stage_drawn() - drawn <= 10 * 5);
    same_when_drawn_again();
    CHECK(stage_home_card());
    stage_press('x', 0);
    CHECK(stage_home_card());

    /* The arrows lead away as on the other screens and the block goes on. */
    stage_press(OS_KEY_LEFT, 0);
    stage_wait(1000);
    stage_press(OS_KEY_RIGHT, 0);
    card_is("Report", "1 of 4", "Time for a break", 25);

    /* Paused, it leaves no card and stands still. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!stage_home_card());
    CHECK(stage_picture("pomodoro-paused"));
    stage_close();
    stage_wait(3600000);
    stage_open(&app_clock);
    CHECK(stage_picture("pomodoro-paused"));
    stage_press(OS_KEY_ENTER, 0);

    /* One block follows the other on its own while the clock is open, with three tones. */
    stage_press(OS_KEY_LEFT, 0);
    stage_wait(16 * 60000);
    CHECK_EQ(stage_tone(), 1320);
    CHECK(stage_picture("pomodoro-break"));
    card_is("Break", "of 5:00", "Back to work", 5);
    stage_wait(2000);
    CHECK_EQ(stage_tone(), 0);
    same_when_drawn_again();
    stage_wait(5 * 60000);
    card_is("Report", "2 of 4", "Time for a break", 25);
    stage_wait(2000);

    /* Space goes to the next block, which runs if this one did. */
    stage_press(' ', 0);
    card_is("Break", "of 5:00", "Back to work", 5);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(' ', 0);
    CHECK(!stage_home_card());
    CHECK(stage_picture("pomodoro-waits"));
    stage_press(' ', 0);
    stage_press(' ', 0);
    stage_press(' ', 0);
    stage_press(OS_KEY_ENTER, 0);
    card_is("Long break", "of 15:00", "All four blocks are done", 15);
    stage_wait(5 * 60000);
    CHECK(stage_picture("pomodoro-long-break"));

    /* The strip is right also where the number does not reach. */
    stage_wait(3 * 60000);
    same_when_drawn_again();

    /* After the long break it is ready for another round, with the same name. */
    stage_wait(7 * 60000);
    CHECK(!stage_home_card());
    CHECK_EQ(stage_tone(), 1760);
    at(14, 5);
    stage_press(OS_KEY_UP, 0);
    CHECK(stage_picture("pomodoro-named"));

    /* Backspace gives a paused one up and leaves the name alone, however long it is held. */
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_home_card());
    stage_press(OS_KEY_ENTER, 0);
    stage_hold(OS_KEY_BACKSPACE, 1000);
    CHECK(stage_picture("pomodoro-named"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

/* While the clock is closed the system rings once, and the next block waits for its start. */
static void pomodoro_closed(void)
{
    to_pomodoro();
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(1000);
    stage_close();
    stage_tone();
    stage_wait(40 * 60000);
    stage_open(&app_clock);
    CHECK(!stage_home_card());
    CHECK_EQ(stage_tone(), 0);
    CHECK(stage_picture("pomodoro-break-waits"));
    stage_press(OS_KEY_ENTER, 0);
    card_is("Break", "of 5:00", "Back to work", 5);

    /* A plan that was paused, given up and made shorter is still a valid one. */
    to_pomodoro();
    for (int i = 0; i < 5; i++)
        stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    for (int i = 0; i < 7; i++)
        stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_close();
    stage_open(&app_clock);
    card_is("Focus", "1 of 4", "Time for a break", 15);

    /* After a restart the clock of the device says how much time has passed. */
    to_pomodoro();
    stage_press(OS_KEY_ENTER, 0);
    stage_close();
    at(14, 15);
    stage_open(&app_clock);
    CHECK(stage_picture("pomodoro-restarted"));
    stage_close();

    /* When it does not know, the block is paused with what was left as the clock closed. Here `now`
     * was an hour further before the restart. */
    unsigned char saved[256];
    int64_t closed[2], end;
    size_t size = os_load("clock", saved, sizeof saved);
    memcpy(closed, saved + size - sizeof closed, sizeof closed);
    closed[0] += 3600000000;
    closed[1] = 0;
    memcpy(saved + size - sizeof closed, closed, sizeof closed);
    os_save("clock", saved, size);
    size = os_load("pomodoro", saved, sizeof saved);
    memcpy(&end, saved + 40, sizeof end);
    end += 3600000000;
    memcpy(saved + 40, &end, sizeof end);
    os_save("pomodoro", saved, size);
    stage_time(NULL);
    stage_open(&app_clock);
    CHECK(!stage_home_card());
    CHECK(stage_picture("pomodoro-lost"));
    stage_close();

    /* A saved plan that makes no sense starts fresh, and the cities stay. */
    size = os_load("pomodoro", saved, sizeof saved);
    saved[1] = 17;
    os_save("pomodoro", saved, size);
    at(14, 5);
    stage_open(&app_clock);
    CHECK(!stage_home_card());
    CHECK(stage_picture("pomodoro-new"));
}

/* There is one card, so only one of the two runs. */
static void one_at_a_time(void)
{
    to_pomodoro();
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(60000);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_LEFT, 0);
    stage_type("1000Tea\n");
    card_is("Tea", "of 10:00", "Time is up", 10);
    stage_wait(60000);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("pomodoro-for-timer"));
    stage_press(OS_KEY_ENTER, 0);
    card_is("Focus", "1 of 4", "Time for a break", 25);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_ENTER, 0);
    card_is("Tea", "of 10:00", "Time is up", 10);

    /* A timer that has rung in the open clock leaves no card for later, and it ends the search for
     * a city. */
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("Os");
    stage_wait(9 * 60000 + 1000);
    CHECK(!stage_home_card());
    CHECK_EQ(stage_tone(), 1760);
    stage_press('a', 0);
    stage_press(OS_KEY_TAB, 0);
    CHECK(!stage_typing());
}

/* `now` starts again after the device restarts. The clock of the device says how much time passed.
 */
static void restart(void)
{
    at(12, 0);
    stage_open(&app_clock);
    stage_press(OS_KEY_TAB, 0);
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

    stage_press(OS_KEY_TAB, 0);
    stage_type("Raport");
    CHECK(stage_picture("pl-pomodoro"));
    stage_press(OS_KEY_ENTER, 0);
    card_is("Raport", "1 z 4", "Czas na przerwę", 25);
    stage_wait(8 * 60000);
    CHECK(stage_picture("pl-pomodoro-runs"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("pl-pomodoro-paused"));
    for (int i = 0; i < 7; i++)
        stage_press(' ', 0);
    CHECK(stage_picture("pl-pomodoro-waits"));
    stage_close();
}

/* Every line fits its place in every language, also the longest difference of time. */
static void texts(void)
{
    static const text_t lines[] = {
        TEXT_SILENCE, TEXT_TAKE_LAP,      TEXT_RESET,      TEXT_START,    TEXT_PAUSE,
        TEXT_RESUME,  TEXT_START_OR_SKIP, TEXT_TYPE_TIMER, TEXT_PLAN_DONE,
    };
    const gfx_font_t *small = os_font(OS_FONT_12), *bold = os_font(OS_FONT_12_BOLD),
                     *name = os_font(OS_FONT_17_BOLD), *middle = os_font(OS_FONT_15_BOLD);
    for (int k = 0; k < TEXT_LANGUAGES; k++) {
        const char *lang = text_codes[k], *t;
        for (size_t i = 0; i < sizeof lines / sizeof *lines; i++) {
            t = text_in(lang, lines[i]);
            CHECK(gfx_text_width(bold, t, strlen(t), 0) <= 216);
        }
        t = text_in(lang, TEXT_SET_TIME);
        CHECK(gfx_text_width(middle, t, strlen(t), 0) <= 228);
        char out[64];
        text_both_behind(lang, out, sizeof out, 12, 45);
        CHECK(gfx_text_width(small, out, strlen(out), 0) <= 131);
        t = text_in(lang, TEXT_STOPWATCH);
        int room = 216 - gfx_text_width(name, t, strlen(t), 0) - 4;
        t = text_in(lang, TEXT_TAB_POMODORO);
        CHECK(gfx_text_width(bold, t, strlen(t), 0) <= room);
        text_lap(lang, out, sizeof out, 99, "9:59.99");
        CHECK(gfx_text_width(middle, out, strlen(out), 0) <= room);
        t = text_in(lang, TEXT_LONG_BREAK);
        room = 216 - gfx_text_width(name, t, strlen(t), 0) - 4;
        text_total(lang, out, sizeof out, "15:00");
        CHECK(gfx_text_width(middle, out, strlen(out), 0) <= room);
    }
    /* Without room beside the key the app leaves out when a block ends, as in Polish and Russian. */
    static const char *const shown[] = {"en", "es", "fr"};
    for (size_t k = 0; k < sizeof shown / sizeof *shown; k++) {
        char ends[64];
        text_ends(shown[k], ends, sizeof ends, "14:05");
        CHECK(text_wide(text_in(shown[k], TEXT_PAUSE), OS_FONT_14_BOLD) + 12 +
                  text_wide(ends, OS_FONT_14) <=
              216);
    }
    both_fit(TEXT_TIMER, OS_FONT_17_BOLD, TEXT_TAB_STOPWATCH, OS_FONT_12_BOLD, 212);
    both_fit(TEXT_TIMER, OS_FONT_17_BOLD, TEXT_TIME_UP, OS_FONT_15_BOLD, 212);
}

int main(void)
{
    texts();
    world();
    timer();
    stopwatch();
    pomodoro();
    pomodoro_closed();
    one_at_a_time();
    restart();
    polish();
    TEST_END();
}
