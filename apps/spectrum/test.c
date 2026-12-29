#include "test.h"
#include "sound.h"
#include "stage/stage.h"
#include "words.h"
#include <string.h>

extern const os_app_t app_spectrum;

enum { HOP = POINTS / 2, VISIBLE = GFX_W * GFX_H, VERSION = 1 };
typedef enum { VIEW_BARS, VIEW_WAVE, VIEW_FALL } view_t;

/* As the app saves it. */
typedef struct {
    uint8_t version, view;
    int8_t gain;
} saved_t;

/* --- Sounds --- */

static uint32_t seed = 1;

static uint32_t chance(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static float noise(void)
{
    return (float)(chance() % 20001) / 10000 - 1;
}

static int16_t pcm(double v)
{
    return (int16_t)lround(fmax(-32768, fmin(32767, v * 32768)));
}

/* A tone and one overtone, at `times` its frequency. */
static void sing(int16_t *out, int count, double hz, double loud, int times, double harmonic)
{
    for (int i = 0; i < count; i++) {
        double t = 2 * M_PI * hz * i / OS_VOICE_RATE;
        out[i] = pcm(loud * sin(t + 0.3) + harmonic * sin(times * t + 1));
    }
}

/* Someone whistles a tune over a low hum. `now` is the number of the first sample. */
static void whistle(int16_t *out, int count, int now)
{
    static const int16_t tune[][2] = {
        {392, 440}, {523, 380}, {587, 220}, {659, 640}, {587, 260}, {523, 380}, {440, 520},
        {392, 700}, {0, 420},   {784, 380}, {659, 380}, {587, 700}, {0, 300},
    };
    for (int i = 0; i < count; i++) {
        double u = (double)(now + i) / OS_VOICE_RATE, ms = fmod(u * 1000, 5720);
        int n = 0;
        while (ms >= tune[n][1])
            ms -= tune[n++][1];
        double loud = fmin(1, fmin(ms / 40, (tune[n][1] - ms) / 90));
        double t = 2 * M_PI * tune[n][0] * u + 0.5 * sin(u * 34);
        double v = 0.42 * sin(t) + 0.16 * sin(2 * t) + 0.07 * sin(3 * t) + 0.03 * sin(4 * t);
        double hum = 0.035 * sin(u * 2 * M_PI * 118) + 0.006 * noise();
        out[i] = pcm(hum + (tune[n][0] ? loud * v : 0));
    }
}

/* --- The mathematics --- */

static float sines[SINES], work[POINTS];

static float heard(const int16_t *samples)
{
    transform(samples, 0, sines, work);
    return loudest(work);
}

/* The transform against the sum that defines it, from any place in the ring. */
static void compare(const int16_t *samples, int from)
{
    static int16_t ring[POINTS];
    for (int i = 0; i < POINTS; i++)
        ring[(from + i) % POINTS] = samples[i];
    transform(ring, from, sines, work);
    double worst = 0;
    for (int k = 0; k < BINS; k++) {
        double re = 0, im = 0;
        for (int i = 0; i < POINTS; i++) {
            double v = samples[i] / 32768.0 * (0.5 - 0.5 * cos(2 * M_PI * i / POINTS));
            re += v * cos(2 * M_PI * (k * i % POINTS) / POINTS);
            im -= v * sin(2 * M_PI * (k * i % POINTS) / POINTS);
        }
        worst = fmax(worst, fabs(work[k] - hypot(re, im) / (POINTS / 4)));
    }
    CHECK(worst < 2e-6);
}

static void test_transform(void)
{
    static int16_t samples[POINTS];
    make_sines(sines);
    for (int i = 0; i < POINTS; i++)
        samples[i] = pcm(noise());
    compare(samples, 0);
    compare(samples, 1);
    compare(samples, 777);
    whistle(samples, POINTS, 3000);
    compare(samples, 512);
    for (int i = 0; i < POINTS; i++)
        samples[i] = i % 50 < 25 ? INT16_MIN : INT16_MAX;
    compare(samples, 0);
    memset(samples, 0, sizeof samples);
    samples[300] = INT16_MAX;
    compare(samples, 0);
}

static void test_tones(void)
{
    int16_t samples[POINTS];
    double low = 0, high = 0;
    for (double hz = 162; hz < 5480; hz *= 1.0021) {
        for (int quiet = 0; quiet < 2; quiet++) {
            sing(samples, POINTS, hz, quiet ? 0.02 : 0.9, 1, 0);
            double off = fabs(heard(samples) - hz);
            if (hz < 200)
                low = fmax(low, off);
            else
                high = fmax(high, off);
        }
    }
    printf("tones: off by %.2f Hz at most from 200 Hz up, %.2f Hz from 162 to 200 Hz\n", high, low);
    CHECK(high < 1);
    CHECK(low < 1);
    /* A tone below the limit is not mistaken for one above it. */
    for (double hz = 40; hz < 150; hz += 1.7) {
        sing(samples, POINTS, hz, 0.1, 1, 0);
        CHECK(heard(samples) == 0);
    }
    /* A louder tone wins over what sounds above it, and a louder overtone over its base. */
    for (double hz = 180; hz < 1300; hz *= 1.07) {
        for (int times = 2; times <= 4; times++) {
            sing(samples, POINTS, hz, 0.4, times, 0.3);
            CHECK(fabs(heard(samples) - hz) < 3);
            sing(samples, POINTS, hz, 0.3, times, 0.4);
            CHECK(fabs(heard(samples) - times * hz) < 3);
        }
    }
}

static void test_quiet_and_loud(void)
{
    int16_t samples[POINTS] = {0};
    CHECK(heard(samples) == 0);
    for (int k = 0; k < BINS; k++)
        CHECK(work[k] == 0);
    sing(samples, POINTS, 1000, 0.014, 1, 0);
    CHECK(heard(samples) == 0);
    sing(samples, POINTS, 1001.3, 0.018, 1, 0);
    CHECK(fabsf(heard(samples) - 1001.3f) < 1);
    for (int i = 0; i < 200; i++) {
        for (int k = 0; k < POINTS; k++)
            samples[k] = pcm(noise() * 0.05);
        CHECK(heard(samples) == 0);
        for (int k = 0; k < POINTS; k++)
            samples[k] = pcm(noise());
        float hz = heard(samples);
        CHECK(hz > 150 && hz < OS_VOICE_RATE / 2);
        for (int k = 0; k < BINS; k++)
            CHECK(work[k] >= 0 && work[k] < 1);
    }
    /* A square wave between the ends of the numbers. The largest negative one has no positive. */
    for (int i = 0; i < POINTS; i++)
        samples[i] = i / 8 % 2 ? INT16_MIN : INT16_MAX;
    CHECK(fabsf(heard(samples) - OS_VOICE_RATE / 16.0f) < 3);
    CHECK(work[POINTS / 16] > 1.2f && work[POINTS / 16] < 1.3f); /* 4 / pi. */
    for (int i = 0; i < POINTS; i++)
        samples[i] = INT16_MIN;
    CHECK(heard(samples) == 0);
}

/* --- The app --- */

/* The app gets `count` samples as they would come, and draws. */
static void hear(const int16_t *samples, int count)
{
    for (int n; count; samples += n, count -= n) {
        n = count < HOP ? count : HOP;
        stage_mic(samples, (size_t)n);
        stage_wait(47);
    }
}

static void hear_tone(double hz, double loud)
{
    int16_t samples[4 * HOP];
    sing(samples, 4 * HOP, hz, loud, 2, loud / 4);
    hear(samples, 4 * HOP);
}

static void hear_tune(int from_ms, int ms)
{
    static int16_t samples[20 * OS_VOICE_RATE];
    int count = (int)((int64_t)ms * OS_VOICE_RATE / 1000);
    whistle(samples, count, (int)((int64_t)from_ms * OS_VOICE_RATE / 1000));
    hear(samples, count);
}

/* Draws the same picture once more, over a colour the app does not use, to see how many pixels it
 * paints. That picture takes the samples, so they come again for the real one. */
static const int16_t *coming;
static size_t coming_count;
static int painted, most_painted;

static int64_t draw_counted(void *app, gfx_surface_t *s, int64_t now)
{
    enum { GREEN = 0x07e0 };
    static _Alignas(16) uint8_t state[16384];
    static _Alignas(16) uint16_t pixels[GFX_W * GFX_ROWS];
    gfx_surface_t other;
    CHECK(app_spectrum.memory <= sizeof state);
    memcpy(state, app, app_spectrum.memory);
    for (int i = 0; i < GFX_W * GFX_ROWS; i++)
        pixels[i] = GREEN;
    gfx_surface_init(&other, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    app_spectrum.draw(state, &other, now);
    painted = 0;
    for (int i = 0; i < VISIBLE; i++)
        painted += pixels[i] != GREEN;
    most_painted = painted > most_painted ? painted : most_painted;
    if (coming_count)
        stage_mic(coming, coming_count);
    coming_count = 0;
    return app_spectrum.draw(app, s, now);
}

static bool cleared, watched;

/* After the app has closed, before the system tidies up: the microphone is off and none of the
 * sound is left in memory. */
static void close_watched(void *app)
{
    app_spectrum.close(app);
    watched = true;
    cleared = !stage_voice();
    for (uint32_t i = 0; i < app_spectrum.memory; i++)
        if (((const uint8_t *)app)[i])
            cleared = false;
}

static void open_watched(void)
{
    static os_app_t app;
    app = app_spectrum;
    app.close = close_watched;
    stage_open(&app);
}

static void start(int view, int gain)
{
    stage_close();
    saved_t s = {VERSION, (uint8_t)view, (int8_t)gain};
    os_save("settings", &s, sizeof s);
    open_watched();
    seed = 1;
}

static saved_t finish(void)
{
    saved_t s = {0};
    watched = false;
    stage_close();
    CHECK(watched && cleared);
    CHECK_EQ(os_load("settings", &s, sizeof s), sizeof s);
    return s;
}

static void test_pictures(void)
{
    start(VIEW_BARS, 0);
    CHECK(stage_voice() == OS_MICROPHONE);
    CHECK(stage_picture("quiet"));
    hear_tune(1900, 780);
    CHECK(stage_picture("bars"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("bars-frozen"));

    start(VIEW_WAVE, 0);
    CHECK(stage_picture("wave-quiet"));
    hear_tune(1300, 480);
    CHECK(stage_picture("wave"));
    stage_press(OS_KEY_UP, 0);
    CHECK(stage_picture("wave-gain"));
    hear_tone(277.2, 0.98);
    CHECK(stage_picture("wave-full"));

    start(VIEW_FALL, 0);
    hear_tune(0, 7400);
    CHECK(stage_picture("waterfall"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("waterfall-frozen"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("waterfall"));

    start(VIEW_BARS, 4);
    hear_tone(466.2, 0.9);
    CHECK(stage_picture("b-flat"));
    start(VIEW_BARS, -4);
    hear_tone(3951, 0.9);
    CHECK(stage_picture("b"));

    stage_close();
    stage_language("pl");
    start(VIEW_BARS, 0);
    hear_tone(466.2, 0.5);
    CHECK(stage_picture("pl-bars"));
    start(VIEW_WAVE, -1);
    hear_tone(493.9, 0.7);
    CHECK(stage_picture("pl-wave"));
    start(VIEW_FALL, 0);
    hear_tune(600, 5300);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("pl-waterfall-frozen"));
    finish();
    stage_language("en");
}

/* No tone may fall between two bars or two rows of the waterfall. */
static void test_every_tone(void)
{
    enum { RED = 0xf800 };
    int missing = 0, row_missing = 0;
    for (double hz = 92; hz < 5390; hz *= 1.013) {
        double octaves = log(hz / 90) / log(60);
        start(VIEW_BARS, 0);
        int16_t samples[POINTS];
        sing(samples, POINTS, hz, 0.5, 1, 0);
        hear(samples, POINTS);
        int bar = (int)(octaves * 47);
        missing += stage_pixels()[(121 - 75) * GFX_W + 5 * bar + 1] == gfx_rgb(0x16, 0x0b, 0x33);
        stage_press(OS_KEY_TAB, 0);
        stage_press(OS_KEY_TAB, 0);
        int row = (int)lround(octaves * 44), y = (int)lround(138 - (row + 1) * 105.0 / 45) - 1;
        row_missing += (stage_pixels()[(y < 134 ? y : 134) * GFX_W] & RED) != RED;
    }
    CHECK_EQ(missing, 0);
    CHECK_EQ(row_missing, 0);
}

/* Tab three times draws the same state from nothing. */
static bool same_when_fresh(void)
{
    static uint16_t was[VISIBLE];
    memcpy(was, stage_pixels(), sizeof was);
    for (int i = 0; i < 3; i++)
        stage_press(OS_KEY_TAB, 0);
    return !memcmp(was, stage_pixels(), sizeof was);
}

/* Sound in pieces of any size, keys between them, and after each a look at the whole picture. */
static void test_changes_only(void)
{
    static int16_t samples[600 * 1024];
    whistle(samples, 200 * 1024, 0);
    for (int i = 200 * 1024; i < 400 * 1024; i++)
        samples[i] = pcm(noise() * (i / 5000 % 2 ? 1 : 0.1));
    whistle(samples + 400 * 1024, 200 * 1024, 9000);
    for (int view = VIEW_BARS; view <= VIEW_FALL; view++) {
        start(view, 0);
        const int16_t *next = samples;
        int bad = 0;
        for (int i = 0; i < 600; i++) {
            int n = i % 3 ? HOP : (int)(chance() % 1024) + 1;
            stage_mic(next, (size_t)n);
            next += n;
            stage_wait(47);
            if (i % 11 == 5)
                stage_press(chance() % 2 ? OS_KEY_UP : OS_KEY_DOWN, 0);
            if (i % 17 == 3 || i % 17 == 6)
                stage_press(OS_KEY_ENTER, 0);
            bad += !same_when_fresh();
        }
        CHECK_EQ(bad, 0);
    }
}

/* What a picture costs at most. The panel has 32,400 pixels. */
static void test_painted(void)
{
    static const int limits[] = {[VIEW_BARS] = 9000, [VIEW_WAVE] = 27000, [VIEW_FALL] = 4000};
    static const char *const names[] = {"bars", "wave", "waterfall"};
    static os_app_t app;
    app = app_spectrum;
    app.draw = draw_counted;
    for (int view = VIEW_BARS; view <= VIEW_FALL; view++) {
        saved_t is = {VERSION, (uint8_t)view, 0};
        stage_close();
        os_save("settings", &is, sizeof is);
        stage_open(&app);
        CHECK(painted > VISIBLE * 3 / 4); /* The first one is whole. */
        most_painted = 0;
        for (int i = 0; i < 400; i++) {
            static int16_t samples[HOP];
            if (i < 200)
                whistle(samples, HOP, i * HOP);
            for (int k = 0; i >= 200 && k < HOP; k++)
                samples[k] = pcm(noise() * (i / 5 % 2 ? 1 : 0.05));
            stage_mic(samples, HOP);
            coming = samples;
            coming_count = HOP;
            stage_wait(47);
        }
        printf("%s: at most %d pixels a picture\n", names[view], most_painted);
        CHECK(most_painted > 0 && most_painted <= limits[view]);
    }
    stage_close();
}

static void test_freeze(void)
{
    static uint16_t was[VISIBLE];
    for (int view = VIEW_BARS; view <= VIEW_FALL; view++) {
        start(view, 0);
        hear_tune(0, 1500);
        stage_press(OS_KEY_ENTER, 0);
        memcpy(was, stage_pixels(), sizeof was);
        unsigned drawn = stage_drawn();
        hear_tune(1500, 1500);
        CHECK_EQ(stage_drawn(), drawn);
        CHECK(!memcmp(was, stage_pixels(), sizeof was));
        /* A held Enter does not go on again. */
        stage_key(OS_KEY_ENTER, 0, OS_REPEAT);
        CHECK(!memcmp(was, stage_pixels(), sizeof was));
        CHECK(same_when_fresh());
        stage_press(OS_KEY_ENTER, 0);
        hear_tune(3000, 1000);
        CHECK(memcmp(was, stage_pixels(), sizeof was));
        CHECK(stage_drawn() > drawn + 15);
    }
}

static void test_keys(void)
{
    start(VIEW_BARS, 0);
    for (int i = 0; i < 3; i++)
        stage_press(OS_KEY_UP, 0);
    CHECK_EQ(finish().gain, 3);
    start(VIEW_BARS, 3);
    stage_hold(OS_KEY_UP, 1500);
    CHECK_EQ(finish().gain, 4);
    start(VIEW_BARS, 4);
    for (int i = 0; i < 12; i++)
        stage_press(OS_KEY_DOWN, 0);
    CHECK_EQ(finish().gain, -4);

    /* Tab goes round, and the next start shows the same view. */
    start(VIEW_BARS, 0);
    for (int i = 1; i <= 4; i++) {
        stage_press(OS_KEY_TAB, 0);
        CHECK_EQ(finish().view, i % 3);
        open_watched();
        CHECK_EQ(finish().view, i % 3);
        start(i % 3, 0);
    }
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());

    /* Values that no version has saved. */
    static const saved_t wrong[] = {{2, 1, 1}, {VERSION, 3, 0}, {VERSION, 1, 5}, {VERSION, 1, -5}};
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        os_save("settings", &wrong[i], sizeof wrong[i]);
        open_watched();
        saved_t s = finish();
        CHECK(s.version == VERSION && s.view == VIEW_BARS && s.gain == 0);
    }
}

static void refused(const char *language)
{
    stage_id("level");
    stage_language(language);
    start(VIEW_BARS, 0);
    CHECK(pictured("refused", language));
    finish();
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_ERROR, OS_FONT_19_BOLD, 218, 0},
        {TEXT_RETRY, OS_FONT_14, 218, 0},
    };
    static const int sides[] = {TEXT_FROZEN, TEXT_BARS, TEXT_WAVE, TEXT_WATERFALL, TEXT_GAIN};
    WORDS_FIT(places);
    for (size_t i = 0; i < sizeof sides / sizeof *sides; i++)
        both_fit(TEXT_QUIET, OS_FONT_19_BOLD, sides[i], OS_FONT_12, 218);
}

static void test_microphone(void)
{
    stage_id("level"); /* Has no right to the microphone. */
    start(VIEW_WAVE, 0);
    CHECK(stage_picture("refused"));
    unsigned drawn = stage_drawn();
    stage_wait(3000);
    CHECK_EQ(stage_drawn(), drawn);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_UP, 0);
    CHECK(stage_picture("refused"));
    stage_id(NULL);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_voice() == OS_MICROPHONE);
    CHECK(stage_picture("wave-quiet"));
    hear_tune(1300, 480);
    CHECK(stage_picture("wave"));

    /* Something else takes the microphone while the app is open. */
    stage_id("level");
    stage_wait(900);
    CHECK(stage_picture("wave"));
    stage_wait(200);
    CHECK(stage_picture("refused"));
    stage_id(NULL);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(same_when_fresh());
    finish();
    refused("pl");
    for (int i = 0; i < LANGUAGES; i++)
        refused(languages[i]);
    stage_language("en");
    stage_id(NULL);
}

int main(void)
{
    test_transform();
    test_tones();
    test_quiet_and_loud();
    test_pictures();
    test_every_tone();
    test_changes_only();
    test_painted();
    test_freeze();
    test_keys();
    test_microphone();
    words();
    TEST_END();
}
