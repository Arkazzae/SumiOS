#include "test.h"
#include "app.h"
#include "stage/stage.h"
#include "words.h"

extern const os_app_t app_nightsky;

/* PyEphem 4.2.1, pressure=0, sea level. Each pair is azimuth, altitude. */
static void check_sky(int64_t utc, int lat, int lon, const float expected[17])
{
    sky_t sky;
    sky_compute(&sky, utc, &(os_place_t){"", lat, lon});
    for (int i = 0; i < BODIES; i++) {
        ray_t actual = sky.body[i], want = look(expected[2 * i], expected[2 * i + 1]).y;
        CHECK(dot(want, actual) > cosf(.13f * RAD));
    }
    CHECK(fabsf(sky.light - expected[16]) < .012f);
    CHECK(fabsf(dot(sky.horizon.x, sky.horizon.z)) < 1e-5f);
}

static void positions(void)
{
    CHECK_EQ(sky_utc(&(os_time_t){.year = 1970, .month = 1, .day = 1}), 0);
    CHECK_EQ(sky_utc(&(os_time_t){.year = 2024, .month = 2, .day = 29, .hour = 17, .zone = -240}),
             1709240400);
    CHECK_EQ(sky_utc(&(os_time_t){.year = 2027, .month = 1, .day = 1, .zone = 60}), 1798758000);
    check_sky(1798142400, 52230, 21012,
              (float[]){104.283, 42.819, 14.423, -50.700, 77.845, 7.587, 69.699, -1.463, 233.096,
                        26.018, 303.839, -52.233, 169.152, 57.941, 238.239, 21.473, .9901});
    check_sky(1805172600, -33869, 151209,
              (float[]){47.700, 8.595, 263.746, 19.302, 83.416, -20.246, 85.045, -25.268, 325.833,
                        46.672, 271.644, 26.138, 25.297, 31.425, 310.545, 43.754, .5601});
    check_sky(1709240400, 0, 0,
              (float[]){106.748, -12.141, 234.634, -60.412, 284.831, 14.510, 228.389, -62.298,
                        257.475, -41.424, 258.817, -39.486, 288.757, 21.934, 267.299, -26.653,
                        .7643});
}

static void catalogue(void)
{
    /* The same Warsaw observation as above, including both hemispheres. */
    static const struct {
        const char *name;
        float az, alt;
    } refs[] = {{"Sirius", 134.500f, 9.816f},
                {"Vega", 326.022f, 9.115f},
                {"Polaris", 359.872f, 52.844f},
                {"Canopus", 154.453f, -20.618f}};
    night_t a = {0};
    sky_compute(&a.sky, 1798142400, &(os_place_t){"", 52230, 21012});
    CHECK_EQ(ITEMS(stars) - ITEMS(unlit), STARS);
    for (int i = 0; i < ITEMS(stars); i++)
        unpack(a.xyz[i], stars[i]);
    for (int i = 0; i < ITEMS(refs); i++) {
        int j = BODIES;
        while (j < FIRST_FIGURE && strcmp(object_name(j, "en"), refs[i].name))
            j++;
        CHECK(j < FIRST_FIGURE &&
              dot(object(&a, j), look(refs[i].az, refs[i].alt).y) > cosf(.10f * RAD));
    }
    for (int i = 0; i < ITEMS(figures); i++)
        CHECK(figures[i].start < ITEMS(strokes) && strokes[figures[i].start] < 0);
    for (int i = 0; i < ITEMS(strokes); i++)
        CHECK(strokes[i] >= -VERTICES && strokes[i] < VERTICES);
}

static void tracking(void)
{
    tracker_t t = {0};
    int16_t rate[] = {2, 3, -4};
    os_tilt_t flat = {0, 0, 1000};
    for (int i = 1; i <= 200; i++)
        sky_sample(&t, flat, rate, i * 10000);
    CHECK(!t.ready);
    sky_sample(&t, flat, (int16_t[]){100, 0, 0}, 2010000);
    CHECK(!t.ready);
    for (int i = 202; i <= 409; i++)
        sky_sample(&t, flat, rate, i * 10000);
    CHECK(t.ready && fabsf(t.bias.z + 4 / 16.4f) < 1e-5f);
    ray_t target = look(350, 30).y;
    CHECK(!sky_align(&t, target));
    os_tilt_t tilted = {0, 500, 866};
    for (int i = 410; i <= 480; i++)
        sky_sample(&t, tilted, rate, i * 10000);
    CHECK(!sky_align(&t, look(10, 89).y));
    CHECK(!sky_align(&t, look(350, 34).y));
    CHECK(sky_align(&t, target));
    CHECK(dot(t.view.y, target) > .99999f);
    /* 90 degrees clockwise around the vertical, board pitched up 30 degrees. */
    for (int i = 481; i <= 580; i++)
        sky_sample(&t, tilted, (int16_t[]){2, 3 - 738, -4 - 1278}, i * 10000);
    sky_sample(&t, tilted, rate, 5810000);
    CHECK(fabsf(azimuth(t.view.y) - 80) < .1f);
    CHECK(fabsf(altitude(t.view.y) - 30) < .1f);
    for (int i = 582; i <= 6582; i++)
        sky_sample(&t, tilted, rate, i * 10000);
    CHECK(fabsf(azimuth(t.view.y) - 80) < .1f);
    sky_sample(&t, tilted, rate, 67000000);
    CHECK(!t.tracking);
    /* The same sighting with the left edge up. */
    for (int i = 1; i <= 100; i++)
        sky_sample(&t, (os_tilt_t){866, 500, 0}, rate, 67000000 + i * 10000);
    CHECK(sky_align(&t, target));
    CHECK(dot(t.view.y, target) > .99999f && t.view.x.z < -.86f);
    CHECK(dot(cross(t.view.x, t.view.y), t.view.z) > .99999f);
}

static void pitch_and_roll(void)
{
    tracker_t t = {0};
    int16_t rest[3] = {0};
    os_tilt_t gravity = {0, 500, 866};
    int64_t now = 0;
    for (int i = 0; i < 215; i++)
        sky_sample(&t, gravity, rest, now += 10000);
    CHECK(sky_align(&t, look(127, 30).y));
    /* Raise the edge to 75 degrees, then roll by 90 degrees about the line of sight. */
    for (int i = 1; i <= 100; i++) {
        float h = (30 + i * .45f) * RAD;
        gravity = (os_tilt_t){0, lroundf(1000 * sinf(h)), lroundf(1000 * cosf(h))};
        sky_sample(&t, gravity, (int16_t[]){738, 0, 0}, now += 10000);
    }
    sky_sample(&t, gravity, rest, now += 10000);
    CHECK(dot(t.view.y, look(127, 75).y) > cosf(.4f * RAD));
    for (int i = 1; i <= 100; i++) {
        float roll = i * .9f * RAD;
        gravity = (os_tilt_t){lroundf(259 * sinf(roll)), 966, lroundf(259 * cosf(roll))};
        sky_sample(&t, gravity, (int16_t[]){0, 1476, 0}, now += 10000);
    }
    for (int i = 0; i < 100; i++)
        sky_sample(&t, gravity, rest, now += 10000);
    frame_t level = look(127, 75);
    CHECK(t.tracking && dot(t.view.y, level.y) > cosf(.4f * RAD));
    CHECK(dot(t.view.z, level.x) > cosf(.4f * RAD));
}

static void press(unsigned code)
{
    stage_press(code, 0);
}

static void demo(const char *lang)
{
    stage_language(lang);
    stage_forget();
    stage_time(&(os_time_t){.year = 2026, .month = 12, .day = 24, .hour = 21, .zone = 60});
    stage_weather(&(os_forecast_t){.first = 100, .place = {"Warszawa", 52230, 21012}},
                  OS_WEATHER_IDLE);
    stage_tilt(&(os_tilt_t){0, 0, 1000});
    stage_turn(0, 0, 0);
    stage_open(&app_nightsky);
    CHECK(pictured("sky", lang));
    press(' '); /* Even in full screen, selecting an object restores the guide. */
    press('f');
    CHECK(stage_typing());
    CHECK(pictured("find", lang));
    stage_type("orion\n");
    CHECK(!stage_typing());
    press('z');
    CHECK(pictured("orion", lang));
    press('z');
    press('z');
    press(OS_KEY_ESC);
    press('c');
    stage_wait(2200);
    press(OS_KEY_ENTER); /* Horizontal, still too low to point at the Moon. */
    stage_tilt(&(os_tilt_t){0, 681, 732});
    stage_wait(700);
    CHECK(pictured("align", lang));
    press(OS_KEY_ENTER);
    CHECK(pictured("moon", lang));
    press('f');
    stage_type("jup\n");
    CHECK(pictured("guide", lang));
    press('n');
    CHECK(pictured("night", lang));
    for (int i = 0; i < 240 * 135; i++)
        CHECK(!(stage_pixels()[i] & 2047));
    press('n');
    press('c');
    press(OS_KEY_RIGHT);
    press(OS_KEY_LEFT);
    press(OS_KEY_ENTER);
    stage_turn(0, 560, 600);
    stage_wait(490);
    stage_turn(0, 0, 0);
    stage_wait(500);
    CHECK(pictured("turned", lang));
    stage_tilt(NULL);
    stage_wait(300);
    CHECK(pictured("offline", lang));
    press(OS_KEY_ESC);
    press('m');
    press('t');
    for (int k = 0; k < 4; k++)
        press(OS_KEY_UP);
    CHECK(pictured("later", lang));
    press(OS_KEY_ENTER);
    press('0');
    press(OS_KEY_TAB);
    CHECK(pictured("menu", lang));
    press(OS_KEY_ESC);
    press(OS_KEY_ESC);
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
}

static void locations(void)
{
    stage_forget();
    stage_weather(NULL, OS_WEATHER_IDLE);
    stage_language("pl");
    stage_open(&app_nightsky);
    CHECK(stage_typing());
    CHECK(stage_picture("cities"));
    stage_type("war\n");
    CHECK(!stage_typing());
    press('p');
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    stage_type("99 21\n");
    CHECK(stage_typing());
    press(OS_KEY_ESC);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    stage_type("-33.869 151.209\n");
    CHECK(!stage_typing());
    CHECK(stage_picture("south"));
    stage_open(&app_nightsky);
    CHECK(stage_picture("south"));
    stage_time(NULL);
    stage_wait(1100);
    CHECK(stage_picture("clock"));
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
}

int main(void)
{
    positions();
    catalogue();
    tracking();
    pitch_and_roll();
    demo("en");
    demo("pl");
    locations();
    static const text_place_t space[] = {
        {TEXT_AIM, OS_FONT_14, 216, 0},         {TEXT_ZERO, OS_FONT_15_BOLD, 216, 0},
        {TEXT_SENSOR, OS_FONT_17_BOLD, 216, 0}, {TEXT_CLOCK, OS_FONT_17_BOLD, 216, 0},
        {TEXT_RAISE, OS_FONT_15_BOLD, 216, 0},  {TEXT_LOWER, OS_FONT_15_BOLD, 216, 0},
        {TEXT_CHANGE, OS_FONT_12, 216, 0},      {TEXT_CONFIRM, OS_FONT_15_BOLD, 216, 0},
        {TEXT_RETRY, OS_FONT_14, 216, 0},       {TEXT_LOST, OS_FONT_17_BOLD, 216, 0}};
    WORDS_FIT(space);
    TEST_END();
}
