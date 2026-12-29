#include "test.h"
#include "stage/stage.h"
#include "words.h"

extern const os_app_t app_metronome;

enum { HIGH = 1760, LOW = 880 };

/* As the app saves it. */
typedef struct {
    uint8_t version, bar, accent, settings;
    uint16_t bpm;
} saved_t;

static saved_t reopen(void)
{
    saved_t s = {0};
    stage_close();
    CHECK(os_load("settings", &s, sizeof s) == sizeof s);
    stage_open(&app_metronome);
    return s;
}

static int tempo(void)
{
    return reopen().bpm;
}

/* When beat n is due after a start at `start`. */
static int64_t beat(int64_t start, int n, int bpm)
{
    return start + ((int64_t)n * 60000000 + bpm - 1) / bpm;
}

/* Nothing sounds until the beat, and then it does, with one picture. */
static void hear(int64_t at, unsigned hz)
{
    stage_run(at - 1);
    stage_tone();
    unsigned drawn = stage_drawn();
    stage_run(at);
    CHECK(stage_tone() == hz);
    CHECK(stage_drawn() == drawn + 1);
}

static int64_t start(void)
{
    int64_t at = stage_now();
    stage_press(' ', 0);
    return at;
}

/* Taps are presses alone: a release draws as well, which would move the clock by a frame. */
static void tap_with(unsigned code, int times, int ms)
{
    stage_wait(100);
    int64_t at = stage_now();
    for (int i = 0; i < times; i++) {
        stage_run(at + (int64_t)i * ms * 1000);
        stage_key(code, 0, OS_PRESS);
    }
}

static void tap(int times, int ms)
{
    tap_with('t', times, ms);
}

static void fresh(const void *value, size_t size)
{
    stage_close();
    os_save("settings", value, size);
    stage_open(&app_metronome);
    CHECK(stage_picture("stopped"));
}

static void approved_in_polish(void)
{
    stage_language("pl");
    stage_open(&app_metronome);
    start();
    CHECK(stage_picture("pl-one"));
    stage_wait(1250);
    CHECK(stage_picture("pl-three"));
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("pl-settings"));
    stage_press(OS_KEY_RIGHT, 0);
    stage_hold(OS_KEY_UP, 5000);
    CHECK(stage_picture("pl-fastest"));
    stage_press(OS_KEY_TAB, 0);
    stage_close();
    stage_language("en");
}

static void no_drift(void)
{
    /* 97 does not divide a minute, so gaps added up would wander off. */
    stage_type("97");
    int64_t t0 = start();
    CHECK(stage_tone() == HIGH);
    for (int n = 1; n <= 400; n++)
        hear(beat(t0, n, 97), n % 4 ? LOW : HIGH);
    stage_press(' ', 0);
    unsigned drawn = stage_drawn();
    stage_wait(5000);
    CHECK(stage_drawn() == drawn);
    CHECK(stage_tone() == 0);
}

static void tempo_while_playing(void)
{
    stage_type("120");
    int64_t t0 = start();
    stage_run(t0 + 700000);
    /* Slower: beat 1 keeps its time, beat 2 comes a second after it. */
    stage_type("60");
    hear(t0 + 1500000, LOW);
    /* Much faster: the next beat is already due, so it comes at once, then every 250 ms. */
    stage_run(t0 + 2400000);
    stage_type("24");
    int64_t typed = stage_now();
    stage_tone();
    stage_type("0");
    CHECK(stage_tone() == LOW);
    hear(typed + 250000, HIGH);
    hear(typed + 500000, LOW);
    /* Holding Space stops it once, its repeats do nothing. */
    stage_hold(' ', 600);
    unsigned drawn = stage_drawn();
    stage_wait(1000);
    CHECK(stage_drawn() == drawn);
    CHECK(stage_tone() == 0);
}

/* The device draws for the moment a picture will be seen, so a key can be a little older than the
 * last picture. A beat that has sounded does not sound again. */
static void key_behind_the_picture(void)
{
    static int64_t memory[64];
    static uint16_t pixels[GFX_W * GFX_ROWS];
    const os_app_t *a = &app_metronome;
    gfx_surface_t s;
    gfx_surface_init(&s, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    CHECK(a->memory <= sizeof memory);
    stage_close();
    stage_forget();
    a->open(memory, 0);
    a->key(memory, &(os_key_t){' ', 0, OS_PRESS}, 0);
    CHECK(a->draw(memory, &s, 0) == 625000);
    CHECK(a->draw(memory, &s, 625000) == 1250000);
    CHECK(stage_tone() == LOW);
    a->key(memory, &(os_key_t){OS_KEY_DOWN, 0, OS_PRESS}, 620000);
    CHECK(a->draw(memory, &s, 641800) == beat(625000, 1, 95));
    CHECK(stage_tone() == 0);
    stage_open(a);
}

static void typing(void)
{
    stage_type("96");
    stage_type("1");
    CHECK(stage_picture("typing"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
    CHECK(stage_picture("stopped"));

    stage_type("99");
    CHECK(tempo() == 99);
    stage_type("31");
    CHECK(tempo() == 31);
    stage_type("300");
    CHECK(tempo() == 300);
    stage_type("5\n");
    CHECK(tempo() == 20);
    stage_type("0");
    CHECK(tempo() == 20);

    /* 25 could still become 250, so it waits, then takes it and rests. */
    stage_type("25");
    stage_wait(1900);
    CHECK(stage_picture("typing-25"));
    stage_wait(200);
    unsigned drawn = stage_drawn();
    stage_wait(5000);
    CHECK(stage_drawn() == drawn);
    CHECK(tempo() == 25);

    stage_type("12");
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("slow"));
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(tempo() == 25);
}

static void arrows(void)
{
    stage_type("96");
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(tempo() == 102);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_DOWN, 0);
    CHECK(tempo() == 95);
    /* One, nine repeats of one, then ten of five. */
    stage_hold(OS_KEY_UP, 2000);
    CHECK(tempo() == 155);
    stage_hold(OS_KEY_UP, 5000);
    CHECK(tempo() == 300);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(tempo() == 300);
    stage_hold(OS_KEY_DOWN, 8000);
    CHECK(tempo() == 20);
    stage_press(OS_KEY_LEFT, 0);
    CHECK(tempo() == 20);
}

static void tapping(void)
{
    tap(4, 500);
    CHECK(tempo() == 120);
    /* A pause of more than 2 seconds starts over. */
    tap(2, 400);
    stage_wait(2100);
    tap(3, 750);
    CHECK(tempo() == 80);
    /* Only the last four gaps count. */
    tap(2, 300);
    stage_wait(900);
    tap(4, 1000);
    CHECK(tempo() == 60);
    /* One tap alone changes nothing, nor do two at the same moment. */
    tap(1, 0);
    CHECK(tempo() == 60);
    tap(2, 0);
    CHECK(tempo() == 60);
}

static void settings(void)
{
    stage_type("96");
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("settings"));
    /* Space taps here, and the settings stay open next time. */
    tap_with(' ', 3, 500);
    saved_t s = reopen();
    CHECK(s.bpm == 120 && s.settings == 1 && s.bar == 2 && s.accent == 1);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_LEFT, 0);
    CHECK(stage_picture("accent-off"));
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_LEFT, 0);
    CHECK(reopen().bar == 0);
    for (int i = 0; i < 5; i++)
        stage_press(OS_KEY_RIGHT, 0);
    CHECK(reopen().bar == 3);
    stage_hold(OS_KEY_UP, 5000);
    CHECK(stage_picture("fastest"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
    CHECK(reopen().settings == 0);
}

/* 6/8 with the accent off: every beat sounds and looks the same. */
static void six_eight(void)
{
    stage_type("120");
    int64_t t0 = start();
    for (int n = 1; n < 6; n++)
        hear(beat(t0, n, 120), LOW);
    CHECK(stage_picture("six-eight"));
    hear(beat(t0, 6, 120), LOW);
    CHECK(stage_picture("six-eight-one"));
    stage_press(' ', 0);
}

static void three_four(void)
{
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_TAB, 0);
    int64_t t0 = start();
    CHECK(stage_picture("three-four"));
    hear(beat(t0, 1, 120), LOW);
    hear(beat(t0, 2, 120), LOW);
    hear(beat(t0, 3, 120), HIGH);
    stage_press(' ', 0);
    CHECK(stage_picture("three-four-stopped"));
}

/* Every text has room where it stands. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_ENTER_SETS, OS_FONT_12, 216, 0},
        {TEXT_SPACE_STOPS, OS_FONT_12, 216, 0},
        {TEXT_SPACE_STARTS, OS_FONT_12, 216, 0},
        {TEXT_ACCENT, OS_FONT_15_BOLD, 174, 0},
        {TEXT_TAP, OS_FONT_12, 216, 0},
    };
    WORDS_FIT(places);
    char line[48];
    for (int l = 0; l < TEXT_LANGUAGES; l++) {
        /* Beside the longest name of a tempo. */
        text_per_minute(text_codes[l], line, sizeof line, 300);
        CHECK(fits(text_codes[l], line, OS_FONT_14, 208 - text_wide("Prestissimo", OS_FONT_15_BOLD),
                   0));
    }
}

int main(void)
{
    approved_in_polish();
    stage_forget();
    stage_open(&app_metronome);
    CHECK(stage_picture("stopped"));

    no_drift();
    tempo_while_playing();
    key_behind_the_picture();
    typing();
    arrows();
    tapping();
    settings();
    six_eight();
    three_four();

    /* Saved values that are wrong start fresh. */
    saved_t good = {1, 2, 1, 0, 120};
    fresh(&good, sizeof good - 1);
    saved_t wrong[] = {{2, 2, 1, 0, 120}, {1, 4, 1, 0, 120}, {1, 2, 2, 0, 120},
                       {1, 2, 1, 2, 120}, {1, 2, 1, 0, 19},  {1, 2, 1, 0, 301}};
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++)
        fresh(&wrong[i], sizeof wrong[i]);

    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    words();
    TEST_END();
}
