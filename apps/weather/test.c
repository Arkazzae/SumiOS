/* The app is compiled into this test a second time, so that the test can look at its memory. */
#define app_weather app_seen
#include "app.c"
#undef app_weather

#include "made.h"
#include "network.h"
#include "samples.h"
#include "stage/stage.h"
#include "test.h"
#include "words.h"

extern const os_app_t app_weather;

/* --- Between the stage and the app --- */

static weather_t *mind;      /* The memory of the open app. */
static int64_t drawn_now;    /* The time of the last picture. */
static uint16_t before[GFX_W * GFX_ROWS];
static bool unmarked;        /* Pixels changed in columns that were not marked. */

static void spy_open(void *app, int64_t now)
{
    mind = app;
    app_seen.open(app, now);
}

static int64_t spy_draw(void *app, gfx_surface_t *s, int64_t now)
{
    memcpy(before, s->pixels, sizeof before);
    gfx_surface_clean(s);
    int64_t next = app_seen.draw(app, s, now);
    const uint16_t *p = s->pixels;
    for (int i = 0; i < GFX_W * GFX_ROWS; i++)
        if (p[i] != before[i] && (i % GFX_W < s->dirty_x0 || i % GFX_W >= s->dirty_x1))
            unmarked = true;
    drawn_now = now;
    return next;
}

static os_app_t spy;

static void begin(void)
{
    spy = app_seen;
    spy.open = spy_open;
    spy.draw = spy_draw;
    stage_open(&spy);
}

/* Whether the screen shows what a whole new picture of the same state would. */
static bool as_new(void)
{
    static weather_t copy;
    static uint16_t pixels[GFX_W * GFX_ROWS];
    gfx_surface_t s;
    copy = *mind;
    copy.dirty = true;
    memset(pixels, 0x5a, sizeof pixels);
    gfx_surface_init(&s, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    app_seen.draw(&copy, &s, drawn_now);
    return !memcmp(pixels, stage_pixels(), GFX_W * GFX_H * sizeof *pixels);
}

static void press(unsigned code, int times)
{
    while (times--)
        stage_press(code, 0);
    stage_wait(700);
}

static void body(const char *text)
{
    stage_http_text(200, "application/json", text);
    stage_wait(150);
}

/* The answer for the other places, each with weather of its own, told apart by its place. */
static const char *made_others(const made_t *m)
{
    static made_t all[PLACES - 1];
    for (int i = 0; i < mind->others_count; i++) {
        const place_t *p = &mind->others[i];
        made_t *o = &all[i];
        int zone = (p->longitude + (p->longitude < 0 ? -7500 : 7500)) / 15000;
        int colder = p->latitude / 1000 - 46 - p->longitude / 20000;
        *o = *m;
        o->hours = 24;
        o->days = 1;
        o->offset = p->longitude < 0 || p->longitude > 30000 ? zone * 3600 : m->offset;
        o->day = (m->first + o->offset) / 86400 * 86400 - o->offset;
        for (int h = 0; h < 24; h++) {
            o->temperature[h] -= p->land == HILLS ? 8 : colder;
            o->code[h] = p->land == HILLS ? N : i % 3 ? m->code[(h + 5 * i) % 24] : m->code[h];
        }
    }
    return made_rows(all, mind->others_count);
}

/* The same without an answer for the other places, so that their rows stay as they are. */
static void download_one(const made_t *m)
{
    stage_press(OS_KEY_ENTER, 0);
    body(made_forecast(m));
    body(made_air(m));
    if (mind->job == GET_OTHERS)
        stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(150);
}

/* Enter, the forecast, the air and, when they are asked for, the other places. */
static void download(const made_t *m)
{
    stage_press(OS_KEY_ENTER, 0);
    body(made_forecast(m));
    body(made_air(m));
    if (mind->job == GET_OTHERS)
        body(made_others(m));
}

static bool asked(const char *part)
{
    const os_http_t *r = stage_http_sent(NULL);
    return r && strstr(r->url, part);
}

static void clock_at(int year, int month, int day, int weekday, int hour, int minute, int zone)
{
    stage_time(&(os_time_t){(int16_t)year, (uint8_t)month, (uint8_t)day, (uint8_t)weekday,
                            (uint8_t)hour, (uint8_t)minute, 0, (int16_t)zone});
}

/* The device's clock in Warsaw, by the time in UTC. */
static void clock_utc(int64_t utc, int zone)
{
    int64_t t = utc + zone * 60, days = t / 86400;
    int year = 1970;
    for (int n; days >= (n = 365 + (year % 4 == 0)); days -= n)
        year++;
    static const int lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int month = 0;
    for (int n; days >= (n = lengths[month] + (month == 1 && year % 4 == 0)); days -= n)
        month++;
    clock_at(year, month + 1, (int)days + 1, (int)(t / 86400 + 3) % 7, (int)(t / 3600 % 24),
             (int)(t / 60 % 60), zone);
}

static void fresh(void)
{
    stage_close();
    stage_forget();
    stage_weather(NULL, OS_WEATHER_IDLE);
}

/* --- The reader --- */

/* In memory of exactly that size, so that a byte too far is noticed. */
static int rows_wanted;
static row_t rows_read[PLACES];

static bool reads(int which, const char *text, size_t size, forecast_t *f, air_t *a)
{
    static found_t found[FOUND];
    char *copy = malloc(size ? size : 1);
    memcpy(copy, text, size);
    memset(f, 0, sizeof *f);
    memset(a, 0, sizeof *a);
    bool ok = which == 0   ? read_forecast(copy, size, f)
              : which == 1 ? read_air(copy, size, a)
              : which == 3 ? read_rows(copy, size, rows_wanted, rows_read)
                           : read_places(copy, size, found) >= 0;
    if (ok && which == 0) {
        for (int i = 0; i < HOURS; i++)
            CHECK(f->hours[i].code < 100 && f->hours[i].temperature >= -100 &&
                  (f->hours[i].rain <= 100 || f->hours[i].rain == NO_BYTE));
        CHECK(f->first && f->days[1].start > f->first);
    }
    free(copy);
    return ok;
}

static void test_answers(void)
{
    static const char *const answers[][2] = {{forecast_gdansk, forecast_new_york},
                                             {air_gdansk, air_new_york},
                                             {search_berlin, search_none}};
    static char text[8192];
    forecast_t f;
    air_t a;
    for (int which = 0; which < 3; which++) {
        for (int k = 0; k < 2; k++) {
            const char *whole = answers[which][k];
            size_t size = strlen(whole);
            CHECK(reads(which, whole, size, &f, &a));
            for (size_t n = 0; n < size; n++)
                CHECK(!reads(which, whole, n, &f, &a));
            if (k)
                continue;
            static const char other[] = "\"0-},]\\n9e. \xff{";
            for (size_t n = 0; n < size; n++)
                for (size_t i = 0; i < sizeof other; i++) { /* The zero at the end too. */
                    memcpy(text, whole, size);
                    text[n] = other[i];
                    reads(which, text, size, &f, &a);
                }
        }
        CHECK(!reads(which, service_error, strlen(service_error), &f, &a));
    }

    CHECK(reads(0, forecast_gdansk, strlen(forecast_gdansk), &f, &a));
    CHECK_EQ(f.first, 1797908400);
    CHECK_EQ(f.offset, 3600);
    CHECK_EQ(f.hours[0].temperature, 5);
    CHECK_EQ(f.hours[7].feels, 3);
    CHECK_EQ(f.hours[3].code, 45);
    CHECK_EQ(f.hours[24].rain, 18);
    CHECK_EQ(f.hours[47].wind, 7);
    CHECK_EQ(f.days[4].high, 11);
    CHECK_EQ(f.days[6].rain, 29);
    CHECK_EQ(f.days[0].rise, 1797923096);
    CHECK(reads(1, air_new_york, strlen(air_new_york), &f, &a));
    CHECK_EQ(a.index, 61);
    CHECK_EQ(a.part[2], 62);
    for (int i = 0; i < POLLEN; i++)
        CHECK_EQ(a.pollen[i], NO_VALUE);
}

static void test_other_places(void)
{
    static char text[8192];
    forecast_t f;
    air_t a;
    size_t size = strlen(forecast_eight);
    rows_wanted = 8;
    CHECK(reads(3, forecast_eight, size, &f, &a));
    CHECK_EQ(rows_read[0].first, 1797912000);
    CHECK_EQ(rows_read[0].temperature[0], 5);
    CHECK_EQ(rows_read[0].temperature[1], 4); /* 3.6 of the third hour. */
    CHECK_EQ(rows_read[0].temperature[2], 3);
    CHECK_EQ(rows_read[0].temperature[11], 6);
    CHECK_EQ(rows_read[0].code[2], 45);
    CHECK_EQ(rows_read[0].code[9], 3);
    CHECK_EQ(rows_read[0].code[10], 61);
    CHECK_EQ(rows_read[1].day.rise, 1797921194);
    CHECK_EQ(rows_read[3].offset, -18000);
    CHECK_EQ(rows_read[4].day.start, 1797865200);
    CHECK_EQ(rows_read[7].day.set, 1797951274);
    for (size_t n = 0; n < size; n++)
        CHECK(!reads(3, forecast_eight, n, &f, &a));
    for (rows_wanted = 1; rows_wanted < 8; rows_wanted++)
        CHECK(!reads(3, forecast_eight, size, &f, &a));

    /* Two of them, and one alone, which is an object and not an array. */
    const char *second = strstr(forecast_eight, "},{") + 2;
    const char *third = strstr(second, "},{") + 1;
    size_t one = (size_t)(second - 1 - forecast_eight - 1);
    CHECK(reads(3, forecast_eight + 1, one, &f, &a) == false);
    rows_wanted = 1;
    CHECK(reads(3, forecast_eight + 1, one, &f, &a));
    CHECK_EQ(rows_read[0].code[2], 45);
    size = (size_t)snprintf(text, sizeof text, "[%.*s]", (int)one, forecast_eight + 1);
    CHECK(!reads(3, text, size, &f, &a));
    size = (size_t)snprintf(text, sizeof text, "%.*s]", (int)(third - forecast_eight),
                            forecast_eight);
    rows_wanted = 2;
    CHECK(reads(3, text, size, &f, &a));
    static const char other[] = "\"0-},]\\n9e. \xff{";
    for (size_t n = 0; n < size; n++) {
        char was = text[n];
        for (size_t i = 0; i < sizeof other; i++) {
            text[n] = other[i];
            if (reads(3, text, size, &f, &a))
                CHECK(rows_read[1].first && rows_read[1].code[STEPS - 1] < 100);
        }
        text[n] = was;
    }
    CHECK(!reads(3, "[]", 2, &f, &a));
    CHECK(!reads(3, service_error, strlen(service_error), &f, &a));
    rows_wanted = 1;
    CHECK(!reads(3, service_error, strlen(service_error), &f, &a));

    /* As strict as the forecast. The sun may be missing. */
    made_t m[2] = {winter, winter};
    m[0].hours = m[1].hours = 24;
    m[0].days = m[1].days = 1;
    rows_wanted = 2;
#define MADE reads(3, made_rows(m, 2), strlen(made_rows(m, 2)), &f, &a)
    CHECK(MADE);
    m[1].rise = m[1].set = 0;
    CHECK(MADE);
    CHECK_EQ(rows_read[1].day.rise, 0);
    CHECK(rows_read[0].day.rise);
    strcpy(text, made_rows(m, 2));
    char *key = strstr(text, "sunrise");
    CHECK(key);
    if (key)
        *key = 'x';
    CHECK(reads(3, text, strlen(text), &f, &a) && !rows_read[0].day.rise);
    for (int i = 0; i < 9; i++) {
        made_t was = m[1];
        m[1].hours += i == 0 ? 1 : i == 1 ? -1 : 0;
        m[1].days += i == 2;
        m[1].temperature[23] = i == 3 ? 81 : i == 4 ? -101 : i == 5 ? -999 : 0;
        m[1].code[0] = i == 6 ? 100 : 0;
        m[1].day += i == 7 ? 86400 : i == 8 ? -86400 : 0;
        CHECK(!MADE);
        m[1] = was;
    }
    m[1].offset = 54001;
    CHECK(!MADE);
    strcpy(text, made_rows(&winter, 1)); /* 48 hours. */
    rows_wanted = 1;
    CHECK(!reads(3, text, strlen(text), &f, &a));
    m[0].offset = 3600;
    strcpy(text, made_rows(m, 1));
    CHECK(reads(3, text, strlen(text), &f, &a));
    char *hour = strstr(text, "1797948000");
    CHECK(hour);
    if (hour)
        hour[9] = '1';
    CHECK(!reads(3, text, strlen(text), &f, &a));
#undef MADE
}

/* null in place of each number in turn: it is unknown, or the answer is refused. */
static void test_null(void)
{
    forecast_t f;
    air_t a;
    static char text[8192];
    for (int which = 0; which < 2; which++) {
        const char *whole = which ? made_air(&winter) : made_forecast(&winter);
        const char *rows = strstr(whole, which ? "\"current\"" : "\"hourly\"");
        int refused = 0, taken = 0;
        for (const char *p = strchr(rows, '{'); *p;) {
            if (*p == '"') { /* Past a key. */
                p = strchr(p + 1, '"') + 1;
                continue;
            }
            size_t n = strspn(p, "-0123456789.");
            if (!n) {
                p++;
                continue;
            }
            snprintf(text, sizeof text, "%.*snull%s", (int)(p - whole), whole, p + n);
            if (reads(which, text, strlen(text), &f, &a))
                taken++;
            else
                refused++;
            p += n;
        }
        /* 48 hours have three rows that must be there and three that need not, 7 days have four
         * and four. The interval of the air is not read. */
        CHECK_EQ(refused, which ? 1 : 3 * 48 - 0 + 4 * 7);
        CHECK_EQ(taken, which ? 12 : 3 * 48 - 0 + 4 * 7 - 0);
    }
    CHECK(!reads(0, "null", 4, &f, &a));
}

static void test_rows(void)
{
    forecast_t f;
    air_t a;
    static const char *const keys[] = {"time", "temperature_2m", "apparent_temperature",
                                       "precipitation_probability", "weather_code", "wind_speed_10m",
                                       "temperature_2m_max", "temperature_2m_min",
                                       "precipitation_probability_max", "wind_speed_10m_max"};
    static char text[8192];
    made_t m = winter;
    for (int n = 46; n < 51; n++) {
        m.hours = n;
        CHECK_EQ(reads(0, made_forecast(&m), strlen(made_forecast(&m)), &f, &a), n == 48);
    }
    m = winter;
    for (int n = 1; n < 8; n++) {
        m.days = n;
        if (n < 7)
            CHECK(!reads(0, made_forecast(&m), strlen(made_forecast(&m)), &f, &a));
    }
    for (unsigned i = 0; i < sizeof keys / sizeof *keys; i++) {
        /* A key that is missing, each time it is there. */
        strcpy(text, made_forecast(&winter));
        char quoted[48];
        snprintf(quoted, sizeof quoted, "\"%s\":[", keys[i]);
        for (char *p = text; (p = strstr(p, quoted)); p++) {
            p[1] ^= 1;
            CHECK(!reads(0, text, strlen(text), &f, &a));
            p[1] ^= 1;
        }
    }
    /* An hour that is not there, and days that are not those of the hours. */
    m = winter;
    m.first += 86400 * 2;
    CHECK(!reads(0, made_forecast(&m), strlen(made_forecast(&m)), &f, &a));
    strcpy(text, made_forecast(&winter));
    strstr(text, "1797948000")[9] = '1';
    CHECK(!reads(0, text, strlen(text), &f, &a));
}

static void check_number(const char *text, bool ok, int64_t want)
{
    int64_t v = 0;
    char object[128];
    snprintf(object, sizeof object, "{\"v\":%s}", text);
    const char *end = object + strlen(object);
    bool got = json_whole(object, end) && json_milli(json_find(object, end, "v"), end, &v);
    if (got != ok || (ok && v != want)) {
        printf("number %s: %d %lld\n", text, got, (long long)v);
        CHECK(false);
    }
}

static void check_text(const char *text, size_t size, const char *want)
{
    char object[256], out[64];
    snprintf(object, sizeof object, "{\"v\":\"%s\"}", text);
    const char *end = object + strlen(object);
    bool ok = json_whole(object, end) && json_string(json_find(object, end, "v"), end, out, size);
    if (ok != (want != NULL) || (ok && strcmp(out, want))) {
        printf("text %s: %s\n", text, ok ? out : "refused");
        CHECK(false);
    }
}

static void test_values(void)
{
    check_number("0", true, 0);
    check_number("-0.0", true, 0);
    check_number("5.1", true, 5100);
    check_number("-12.3456", true, -12346);
    check_number("1e3", true, 1000000);
    check_number("-2.5E+1", true, -25000);
    check_number("125e-2", true, 1250);
    check_number("0.0004", true, 0);
    check_number("0.00051", true, 1);
    check_number("1e-999999999999", true, 0);
    check_number("0e999999999999", true, 0);
    check_number("1797908400", true, INT64_C(1797908400000));
    check_number("1.00000000000000000000000000000000001", true, 1000);
    check_number("1e14", true, INT64_C(100000000000000000));
    check_number("1e40", false, 0);
    check_number("123456789012345678901234567890", false, 0);
    static const char *const wrong[] = {"",   "-",  "01",  "1.",   ".5",   "+1", "1e",   "1e+",
                                        "NaN", "nul", "0x1", "1 2", "--1", "1.e1", "null", "\"1\"",
                                        "true", "[1]"};
    for (unsigned i = 0; i < sizeof wrong / sizeof *wrong; i++)
        check_number(wrong[i], false, 0);

    check_text("Łódź", 32, "Łódź");
    check_text("a\\\"b\\\\c\\/d\\n", 32, "a\"b\\c/d ");
    check_text("\\u0141\\u00f3d\\u017A", 32, "Łódź");
    check_text("\\ud83c\\udf27!", 32, "\xf0\x9f\x8c\xa7!");
    check_text("\\ud83cx", 32, "\xef\xbf\xbdx");
    check_text("\\udf27\\ud83c", 32, "\xef\xbf\xbd\xef\xbf\xbd");
    check_text("\\ud83c\\u0041", 32, "\xef\xbf\xbd" "A");
    check_text("\\u0000a", 32, "\xef\xbf\xbd" "a");
    check_text("a\xff", 32, "a\xef\xbf\xbd");
    check_text("ąąąą", 8, "ąąą");
    check_text("ąąąą", 9, "ąąąą");
    check_text("a\\ud83c\\udf27", 5, "a");
    check_text("\\u12", 32, NULL);
    check_text("\\x", 32, NULL);
    check_text("a\nb", 32, NULL);

    /* Nesting has an end, and so has the text. */
    char deep[64];
    memset(deep, '[', sizeof deep);
    memcpy(deep, "{\"a\":", 5);
    CHECK(!json_whole(deep, deep + sizeof deep));
    static const char twice[] = "{} {}", spaced[] = " \n{ \"a\" : [ 1 , 2 ] } \r\t";
    CHECK(!json_whole(twice, twice + 5));
    CHECK(json_whole(spaced, spaced + sizeof spaced - 1));
    int64_t two[2];
    CHECK(json_row(spaced + 2, spaced + sizeof spaced - 1, "a", 2, 0, 9, NULL, two));
    CHECK_EQ(two[1], 2);
}

static void test_places(void)
{
    found_t f[FOUND];
    CHECK_EQ(read_places(search_berlin, strlen(search_berlin), f), 4);
    CHECK(!strcmp(f[0].place.name, "Berlin") && !strcmp(f[0].region, "Land Berlin, Niemcy"));
    CHECK_EQ(f[0].place.latitude, 52524);
    CHECK_EQ(f[1].place.longitude, -71185);
    CHECK_EQ(read_places(search_none, strlen(search_none), f), 0);
    static const char five[] =
        "{\"results\":[{\"name\":\"A\",\"latitude\":-1.5,\"longitude\":0.0004,\"elevation\":1500},"
        "{\"name\":\"Zażółć gęślą jaźń Zażółć gęślą\",\"latitude\":1,\"longitude\":2,"
        "\"country\":\"Zażółć gęślą jaźń Zażółć gęślą\","
        "\"admin1\":\"Zażółć gęślą jaźń Zażółć gęślą\",\"elevation\":9999},"
        "{\"name\":\"C\",\"latitude\":1,\"longitude\":2,\"country\":null},"
        "{\"name\":\"D\",\"latitude\":1,\"longitude\":2},{\"name\":5}]}";
    CHECK_EQ(read_places(five, strlen(five), f), 4);
    CHECK_EQ(f[0].place.latitude, -1500);
    CHECK_EQ(f[0].place.longitude, 0);
    CHECK_EQ(f[0].place.land, HILLS);
    CHECK_EQ(f[1].place.land, CITY);
    CHECK(strlen(f[1].place.name) == 31 && valid_utf8(f[1].place.name, 31));
    CHECK(strlen(f[1].region) < REGION && valid_utf8(f[1].region, strlen(f[1].region)));
    CHECK(!f[2].region[0]);
    static const char *const bad[] = {
        "{\"results\":5}", "{\"results\":[5]}", "{\"results\":[{\"name\":\"\"}]}",
        "{\"results\":[{\"name\":\"A\",\"latitude\":91,\"longitude\":2}]}",
        "{\"results\":[{\"name\":\"A\",\"latitude\":null,\"longitude\":2}]}",
        "{\"results\":[{\"name\":\"A\",\"latitude\":1}]}"};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++)
        CHECK_EQ(read_places(bad[i], strlen(bad[i]), f), -1);
}

/* A space that does not break stands before the sign where the language wants one. */
static void test_percent(void)
{
    static const char *const spoken[][2] = {
        {"en", "%"}, {"de", "\u00A0%"}, {"pl", "%"}, {"ru", "\u00A0%"}, {"fr", "\u00A0%"}, {"es", "\u00A0%"}};
    for (unsigned i = 0; i < sizeof spoken / sizeof *spoken; i++) {
        stage_language(spoken[i][0]);
        CHECK(!strcmp(percent(), spoken[i][1]));
    }
    stage_language("pl");
}

/* --- Pictures --- */

static bool look(const char *name)
{
    char picture[32];
    const char *in = os_language();
    if (!strcmp(in, "pl"))
        snprintf(picture, sizeof picture, "%s", name);
    else
        snprintf(picture, sizeof picture, "%s-%s", in, name);
    CHECK(as_new());
    return stage_picture(picture);
}

/* The states of the design page in its order, and those it does not show. */
static void test_pictures(void)
{
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    CHECK(look("none"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(look("loading"));
    CHECK(asked("api.open-meteo.com/v1/forecast?latitude=54.352&longitude=18.647&hourly="));
    body(made_forecast(&winter));
    CHECK(look("loading-air"));
    CHECK(asked("air-quality-api.open-meteo.com/v1/air-quality?latitude=54.352&longitude=18.647&"));
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_IDLE);
    press(OS_KEY_DOWN, 2);
    CHECK(look("air-loading"));
    body(made_air(&winter));
    CHECK_EQ(mind->job, GET_OTHERS);
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(150);
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_OFFLINE); /* Home was asked for, last of all. */
    CHECK(look("air-winter"));
    press(OS_KEY_UP, 2);
    CHECK(look("winter"));
    press(OS_KEY_RIGHT, 6);
    CHECK(look("winter-rain"));
    press(OS_KEY_RIGHT, 8);
    CHECK(look("winter-snow"));
    press(OS_KEY_DOWN, 1);
    CHECK(look("week"));
    press(OS_KEY_RIGHT, 2);
    CHECK(look("week-thursday"));
    press(OS_KEY_DOWN, 2);
    press(OS_KEY_RIGHT, 1);
    CHECK(look("places-unknown"));

    /* The other places, colder or warmer than Gdańsk as in the design. */
    made_t m = winter;
    for (int i = 0; i < 24; i++) {
        m.temperature[i] -= 8;
        m.code[i] = m.code[i] ? N : S;
    }
    m.code[0] = N;
    download_one(&m);
    press(OS_KEY_DOWN, 3);
    press(OS_KEY_RIGHT, 1);
    m = winter;
    for (int i = 0; i < 24; i++)
        m.temperature[i] -= 3;
    download_one(&m);
    press(OS_KEY_DOWN, 3);
    press(OS_KEY_LEFT, 1);
    CHECK(look("places"));
    stage_type("gd");
    CHECK(look("search"));
    CHECK(!asked("geocoding"));
    stage_close();

    fresh();
    clock_at(2026, 6, 22, 0, 14, 5, 120);
    begin();
    download(&summer);
    CHECK(look("summer"));
    press(OS_KEY_RIGHT, 3);
    CHECK(look("summer-cloud"));
    press(OS_KEY_RIGHT, 2);
    CHECK(look("summer-storm"));
    press(OS_KEY_RIGHT, 10);
    CHECK(look("summer-dawn"));
    press(OS_KEY_DOWN, 1);
    press(OS_KEY_RIGHT, 1);
    CHECK(look("week-summer"));
    press(OS_KEY_DOWN, 1);
    CHECK(look("air-summer"));
    stage_close();

    /* Fog and a clear day, and the numbers that need the most room. */
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    m = winter;
    for (int i = 0; i < 24; i++) {
        m.temperature[i] = i < 12 ? -45 : 48;
        m.code[i] = F;
        m.rain[i] = 100;
    }
    for (int i = 0; i < 7; i++) {
        m.daily[i][1] = 48 - i;
        m.daily[i][2] = -45 + i;
        m.daily[i][3] = 100;
        m.daily[i][4] = 154;
    }
    m.feels = -52;
    m.index = 134;
    m.part[0] = 999;
    m.pollen[0] = m.pollen[5] = 300;
    m.pollen[3] = 10;
    m.pollen[1] = 1;
    m.pollen[4] = 200;
    download(&m);
    CHECK(look("fog-extreme"));
    press(OS_KEY_DOWN, 1);
    press(OS_KEY_RIGHT, 6);
    CHECK(look("week-extreme"));
    press(OS_KEY_DOWN, 1);
    CHECK(look("air-extreme"));
    press(OS_KEY_DOWN, 1);
    CHECK(look("places-extreme"));
    press(OS_KEY_UP, 3);
    m.code[0] = S;
    m.temperature[0] = 0;
    download(&m);
    CHECK(look("clear"));
    stage_close();

    /* A day as it came from the service. */
    fresh();
    clock_utc(1797908400 + 1800, 60);
    begin();
    stage_press(OS_KEY_ENTER, 0);
    body(forecast_gdansk);
    body(air_gdansk);
    CHECK(look("real"));
    press(OS_KEY_DOWN, 1);
    CHECK(look("real-week"));
    stage_close();
}

/* In the languages other than Polish. The city is typed as its name starts there. */
static void test_language(const char *in, const char *city)
{
    stage_language(in);
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    CHECK(look("none"));
    download(&winter);
    CHECK(look("winter"));
    press(OS_KEY_RIGHT, 6);
    CHECK(look("winter-rain"));
    press(OS_KEY_DOWN, 1);
    CHECK(look("week"));
    press(OS_KEY_RIGHT, 1);
    CHECK(look("week-wednesday"));
    press(OS_KEY_DOWN, 1);
    CHECK(look("air-winter"));
    press(OS_KEY_DOWN, 1);
    CHECK(look("places"));
    stage_type(city);
    CHECK(look("search"));
    stage_agrees(false);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(look("search-denied"));
    stage_press(OS_KEY_ESC, 0);
    press(OS_KEY_RIGHT, 1);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(look("denied"));
    stage_agrees(true);
    stage_press(OS_KEY_ENTER, 0);
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(150);
    CHECK(look("offline"));
    stage_close();
    fresh();
    clock_at(2026, 6, 22, 0, 14, 5, 120);
    begin();
    download(&summer);
    press(OS_KEY_DOWN, 2);
    CHECK(look("air-summer"));
    stage_close();
    stage_language("pl");
}

/* --- What goes wrong --- */

static void test_troubles(void)
{
    static const struct {
        const char *name;
        int status, length;
    } troubles[] = {{"offline", 0, OS_OFFLINE},         {"failed", 0, OS_FAILED_REQUEST},
                    {"failed", 0, OS_TOO_LARGE},        {"failed", 400, 1},
                    {"failed", 500, 1},                 {"busy", 429, 1},
                    {"denied", 0, OS_DENIED},           {"failed", 200, 1}};
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    for (unsigned i = 0; i < sizeof troubles / sizeof *troubles; i++) {
        stage_press(OS_KEY_ENTER, 0);
        stage_http(troubles[i].status, "application/json", "{", troubles[i].length);
        stage_wait(150);
        CHECK(look(troubles[i].name));
    }
    /* Longer than the limit: the whole forecast twice over. */
    static char large[ANSWER + 2];
    memset(large, ' ', sizeof large);
    stage_press(OS_KEY_ENTER, 0);
    stage_http(200, "application/json", large, sizeof large);
    stage_wait(150);
    CHECK(look("failed"));
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_IDLE);

    /* Nothing takes away a forecast that is there. */
    download(&winter);
    CHECK_EQ(mind->saved.forecast.hours[0].temperature, 5);
    for (unsigned i = 0; i < sizeof troubles / sizeof *troubles; i++) {
        forecast_t was = mind->saved.forecast;
        stage_press(OS_KEY_ENTER, 0);
        stage_http(troubles[i].status, "application/json", "{", troubles[i].length);
        stage_wait(150);
        CHECK(!memcmp(&was, &mind->saved.forecast, sizeof was));
        CHECK_EQ(mind->look.trouble, FINE);
    }
    stage_press(OS_KEY_ENTER, 0);
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(150);
    CHECK(look("winter-offline"));
    press(OS_KEY_RIGHT, 1); /* Any key takes the sentence away. */
    press(OS_KEY_LEFT, 1);
    CHECK(look("winter"));
    press(OS_KEY_DOWN, 1);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(look("week-loading"));
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(150);
    CHECK(look("week-offline"));

    /* Only the air fails: only its view says so, and the last one stays. */
    press(OS_KEY_UP, 1);
    stage_press(OS_KEY_ENTER, 0);
    body(made_forecast(&winter));
    stage_http(500, "text/html", "", 0);
    stage_wait(150);
    CHECK(look("winter"));
    CHECK_EQ(mind->saved.forecast.air.index, 47);
    press(OS_KEY_DOWN, 2);
    CHECK(look("air-failed"));
    stage_close();
    fresh();
    stage_weather(NULL, OS_WEATHER_IDLE);
    begin();
    press(OS_KEY_DOWN, 2);
    CHECK(look("air-none")); /* As the other views without a forecast. */
    stage_press(OS_KEY_ENTER, 0);
    body(made_forecast(&winter));
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(150);
    CHECK(look("air-unknown"));
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_OFFLINE);

    /* Outside Europe. */
    stage_press(OS_KEY_ENTER, 0);
    body(made_forecast(&winter));
    body(air_new_york);
    mind->saved.forecast.air.time = (uint32_t)winter.first;
    mind->dirty = true;
    stage_wait(150);
    press(OS_KEY_UP, 1);
    press(OS_KEY_DOWN, 1);
    CHECK(look("air-no-pollen"));

    /* No room to keep it. */
    press(OS_KEY_UP, 2);
    stage_values_full(true);
    download(&winter);
    CHECK(look("not-saved"));
    stage_values_full(false);
    stage_close();
}

/* --- Time --- */

static void test_times(void)
{
    static const struct {
        int hours;
        const char *name;
        trouble_t trouble;
    } ages[] = {{1, "hour-later", FINE}, {23, "day-later", FINE}, {24, NULL, FINE},
                {25, "old", OLD},       {60, "old", OLD},       {-3, "clock-wrong", CLOCK_WRONG}};
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    download(&winter);
    stage_close();
    for (unsigned i = 0; i < sizeof ages / sizeof *ages; i++) {
        clock_utc(winter.first + 300 + ages[i].hours * 3600, 60);
        begin();
        CHECK_EQ(mind->look.trouble, ages[i].trouble);
        if (ages[i].name)
            CHECK(look(ages[i].name));
        if (ages[i].hours == 23) {
            press(OS_KEY_RIGHT, 23);
            CHECK_EQ(mind->hour.to, 23);
            CHECK(as_new());
            press(OS_KEY_DOWN, 1);
            CHECK(look("week-six-days"));
            press(OS_KEY_RIGHT, 9);
            CHECK_EQ(mind->day.to, 5);
            press(OS_KEY_DOWN, 1);
            CHECK(look("air-yesterday"));
        }
        if (ages[i].hours == 25) {
            press(OS_KEY_DOWN, 3);
            CHECK(look("places-later")); /* The whole forecast of Gdańsk still has the hour. */
        }
        stage_close();
    }
    stage_time(NULL);
    begin();
    CHECK(look("clock-unset"));
    download(&winter); /* It is kept, without a time of its download. */
    CHECK_EQ(mind->saved.forecast.stamp, 0);
    CHECK_EQ(mind->look.trouble, CLOCK_UNSET);
    press(OS_KEY_DOWN, 3);
    CHECK(look("places-no-clock"));
    unsigned drawn = stage_drawn();
    stage_wait(3600 * 1000);
    CHECK_EQ(stage_drawn(), drawn);
    stage_close();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    CHECK(look("no-stamp"));
    stage_close();

    /* A clock that is a day ahead. The service knows better. */
    fresh();
    clock_at(2026, 12, 23, 2, 18, 5, 60);
    begin();
    download(&winter);
    CHECK_EQ(mind->saved.forecast.stamp, 0);
    CHECK(look("clock-wrong"));
    stage_close();

    /* Over midnight: tomorrow becomes today, and today's download yesterday's. */
    fresh();
    made_t m = winter;
    m.first += 9 * 3600; /* 23:00 */
    clock_at(2026, 12, 22, 1, 23, 50, 60);
    begin();
    download(&m);
    press(OS_KEY_RIGHT, 1);
    CHECK_EQ(mind->look.tomorrow, 1);
    drawn = stage_drawn();
    stage_wait(9 * 60 * 1000);
    CHECK_EQ(stage_drawn(), drawn);
    stage_wait(60 * 1000);
    CHECK_EQ(stage_drawn(), drawn + 1);
    CHECK_EQ(mind->look.tomorrow, 0);
    CHECK_EQ(mind->look.base, 1);
    press(OS_KEY_LEFT, 1);
    CHECK_EQ(mind->look.yesterday, 1);
    CHECK(look("yesterday"));
    /* The next change is at every quarter of an hour of the sun, or the hour. */
    drawn = stage_drawn();
    stage_wait(3600 * 1000);
    CHECK(stage_drawn() - drawn <= 5);
    CHECK_EQ(mind->look.base, 2);
    CHECK(as_new());
    /* A day later there is nothing left to wait for. */
    stage_wait(30 * 3600 * 1000);
    CHECK_EQ(mind->look.trouble, OLD);
    CHECK(as_new());
    drawn = stage_drawn();
    stage_wait(48 * 3600 * 1000);
    CHECK_EQ(stage_drawn(), drawn);
    stage_close();
}

/* New York, Tokyo and a place with half an hour, with the device in Warsaw. */
static void test_zones(void)
{
    static const struct {
        const char *name;
        int offset, quarter, tomorrow_at;
    } zones[] = {{"new-york", -18000, 32, 16}, {"tokyo", 32400, 88, 2}, {"kolkata", 19800, 74, 6}};
    for (unsigned i = 0; i < sizeof zones / sizeof *zones; i++) {
        fresh();
        clock_at(2026, 12, 22, 1, 14, 5, 60); /* 13:05 UTC */
        begin();
        made_t m = winter;
        m.offset = zones[i].offset;
        m.day = 1797897600 - m.offset; /* Midnight there. */
        m.first = 1797944400 - (m.offset % 3600 ? 1800 : 0);
        download(&m);
        CHECK(look(zones[i].name));
        CHECK_EQ(mind->look.quarter, zones[i].quarter);
        CHECK_EQ(mind->look.today, 0);
        for (int hour = 1; hour < 24; hour++) {
            stage_press(OS_KEY_RIGHT, 0);
            CHECK_EQ(mind->look.tomorrow, hour >= zones[i].tomorrow_at);
        }
        stage_close();
    }

    /* Polar day and night: no sunrise, or one at the moment of the sunset. */
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    made_t m = winter;
    m.rise = m.set = 0;
    for (int i = 0; i < 24; i++)
        m.code[i] = S;
    download(&m);
    CHECK(look("polar-night"));
    press(OS_KEY_DOWN, 1);
    CHECK(as_new());
    m.rise = m.set = 11.5;
    download(&m);
    press(OS_KEY_UP, 1);
    CHECK(look("polar-night"));
    m = summer;
    m.rise = m.set = 0;
    stage_close();
    fresh();
    clock_at(2026, 6, 22, 0, 14, 5, 120);
    begin();
    download(&m);
    CHECK(look("polar-day"));
    press(OS_KEY_RIGHT, 10); /* Midnight. */
    CHECK(look("midnight-sun"));
    stage_close();
    static char text[8192]; /* The two keys are not there at all. */
    forecast_t f;
    air_t a;
    strcpy(text, made_forecast(&summer));
    strstr(text, "sunrise")[0] = strstr(text, "sunset")[0] = 'x';
    CHECK(reads(0, text, strlen(text), &f, &a));
    CHECK_EQ(f.days[3].rise, 0);
    f.place.latitude = 70000;
    CHECK(sun_of(&f, 0).set == 24);
    f.place.latitude = -70000;
    CHECK(sun_of(&f, 0).set < 0);
    CHECK_EQ(month_of(1782079200 + 43200), 6);
    CHECK_EQ(month_of(1797897600), 12);
    CHECK_EQ(month_of(1709164800), 2); /* 29 February 2024 */
    CHECK_EQ(month_of(1709251200), 3);
}

/* When rain, snow or a storm falls: by the code of the hour alone. */
static void test_heading(void)
{
    static const struct {
        int code[24];
        const char *want;
    } days[] = {
        {{S}, "Pogodnie"},
        {{C, C, C, R, R}, "Deszcz od 17:00"},
        {{R, R, S}, "Deszcz do 16:00"},
        {{R, R, N, N}, "Deszcz do 16:00"},
        {{F, [23] = N}, "Śnieg od 13:00"},
        {{F, [22] = T, N}, "Burza od 12:00"},
        {{T, S}, "Burza do 15:00"},
        {{86, 85, 77, 71, 80, S}, "Śnieg do 18:00"},
        {{S, 51}, "Deszcz od 15:00"},
        {{48, 2, 99}, "Burza od 16:00"},
        {{R, R, R, R, R, R, R, R, R, R, R, R, R, R, R, R, R, R, R, R, R, R, R, R}, "Deszcz"},
    };
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    for (unsigned i = 0; i < sizeof days / sizeof *days; i++) {
        made_t m = winter;
        char text[48];
        memcpy(m.code, days[i].code, sizeof m.code);
        memset(m.rain, 0, sizeof m.rain); /* The chance does not count. */
        download(&m);
        heading(mind, text, sizeof text);
        if (strcmp(text, days[i].want)) {
            printf("heading %u: %s, want %s\n", i, text, days[i].want);
            CHECK(false);
        }
    }
    stage_close();
    static const uint8_t kinds[] = {SUN, SUN, CLOUD, CLOUD, FOG,  FOG,  RAIN, RAIN,
                                    RAIN, SNOW, SNOW, RAIN, RAIN, SNOW, SNOW, STORM, STORM};
    static const uint8_t codes[] = {0,  1,  2,  3,  45, 48, 51, 57, 67,
                                    71, 77, 80, 82, 85, 86, 95, 99};
    for (unsigned i = 0; i < sizeof codes; i++)
        CHECK_EQ(kind_of(codes[i]), kinds[i]);
}

static void test_pollen(void)
{
    /* The lowest count of each level, from the two sources in the README. */
    static const int limits[POLLEN][4] = {{1, 11, 70, 300}, {1, 20, 50, 150}, {1, 6, 15, 50},
                                          {1, 11, 70, 250}, {1, 51, 201, 70000}, {1, 6, 11, 40}};
    for (int kind = 0; kind < POLLEN; kind++) {
        CHECK_EQ(pollen_level(kind, 0), 0);
        CHECK_EQ(pollen_level(kind, NO_VALUE), 0);
        for (int i = 0; i < 4 && limits[kind][i] < NO_VALUE; i++) {
            CHECK_EQ(pollen_level(kind, limits[kind][i] - 1), i);
            CHECK_EQ(pollen_level(kind, limits[kind][i]), i + 1);
        }
    }
    CHECK_EQ(pollen_level(4, 60000), 3);
}

/* --- Places and search --- */

static const char *place_name(int i)
{
    return mind->list.entry[i].place.name;
}

static void answer_place(const char *name, double north, double east)
{
    char text[256];
    snprintf(text, sizeof text,
             "{\"results\":[{\"name\":\"%s\",\"latitude\":%.3f,\"longitude\":%.3f,"
             "\"elevation\":20,\"admin1\":\"Pomorskie\",\"country\":\"Polska\"}]}",
             name, north, east);
    body(text);
}

static void test_search(void)
{
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    CHECK_EQ(mind->list.count, 5);
    stage_type("lodz"); /* Without case and accents. */
    CHECK_EQ(search_rows(mind), 2);
    CHECK(!strcmp(mind->query, "Lodz"));
    press(OS_KEY_ENTER, 1);
    CHECK(!strcmp(place_name(0), "Łódź"));
    CHECK_EQ(mind->list.count, 6);
    CHECK(asked("latitude=51.759&longitude=19.456"));
    body(made_forecast(&winter));
    body(made_air(&winter));
    CHECK_EQ(mind->view, VIEW_HOURS);
    CHECK_EQ(mind->look.trouble, FINE);

    /* A letter with an accent, a second word, the end of the list. */
    stage_press(0x141, 0); /* Ł */
    CHECK_EQ(search_rows(mind), 4); /* Łódź, Lublin, London, the internet. */
    press(OS_KEY_BACKSPACE, 1);
    CHECK_EQ(mind->view, VIEW_SEARCH);
    CHECK(look("search-empty"));
    CHECK_EQ(search_rows(mind), LATIN);
    press(OS_KEY_DOWN, 30);
    CHECK_EQ(mind->pick, LATIN - 1);
    CHECK(look("search-end"));
    press(OS_KEY_BACKSPACE, 1);
    CHECK_EQ(mind->view, VIEW_PLACES);
    stage_type("york");
    CHECK_EQ(search_rows(mind), 2);
    press(OS_KEY_ESC, 1);
    CHECK_EQ(mind->view, VIEW_PLACES);

    /* The internet, only with Enter on its row. The name goes as UTF-8 with percents. */
    stage_type("s o-p");
    press(OS_KEY_DOWN, 5);
    CHECK(!asked("geocoding"));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(0x142, 0); /* ł */
    stage_press('\'', 0);
    stage_press('7', 0); /* No name has digits. */
    CHECK(!strcmp(mind->query, "S o-ł'"));
    CHECK_EQ(search_rows(mind), 1);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(asked("https://geocoding-api.open-meteo.com/v1/search?name=S%20o%2D%C5%82%27&count=4&"
                "language=pl&format=json"));
    CHECK(look("searching"));
    stage_press(OS_KEY_ENTER, 0); /* Once is enough. */
    body(search_none);
    CHECK(look("not-found"));
    press(OS_KEY_BACKSPACE, 1);
    CHECK_EQ(mind->answered, false);
    stage_press(OS_KEY_ENTER, 0);
    body(search_berlin);
    CHECK(look("found"));
    press(OS_KEY_DOWN, 9);
    CHECK_EQ(mind->pick, 3);
    press(OS_KEY_UP, 2);
    press(OS_KEY_ENTER, 1);
    CHECK(asked("latitude=44.469&longitude=-71.185"));
    CHECK_EQ(mind->list.count, 7);
    CHECK_EQ(mind->list.entry[0].place.land, CITY);
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(150);

    /* The same city again goes to the front with what it had. */
    stage_type("Lodz\n");
    CHECK_EQ(mind->list.count, 7);
    CHECK(!strcmp(place_name(0), "Łódź") && !strcmp(place_name(1), "Berlin"));
    CHECK_EQ(mind->list.entry[0].temperature[0], 5);
    CHECK_EQ(mind->look.trouble, FINE); /* The forecast is still there while it loads. */
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(150);

    /* A search that fails. */
    stage_type("Xy\n");
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(150);
    CHECK(look("search-offline"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->job, GET_PLACES);

    /* Typing drops the request, and an answer to it is never taken. */
    stage_type("z");
    CHECK_EQ(mind->job, NO_JOB);
    CHECK_EQ(mind->answered, false);
    stage_type("\n");
    answer_place("Zażółć gęślą jaźń Zażółć gęślą jaźń", 54.1, 18.1);
    press(OS_KEY_ENTER, 1);
    CHECK_EQ(strlen(place_name(0)), 31);
    CHECK_EQ(mind->list.count, 8);
    body(made_forecast(&winter));
    body(made_air(&winter));
    CHECK(look("long-name"));
    press(OS_KEY_DOWN, 3);
    CHECK(look("places-long-name"));
    press(OS_KEY_RIGHT, 7);
    CHECK_EQ(mind->cursor, 7);
    CHECK(look("places-end"));
    CHECK(!strcmp(place_name(7), "Tokyo"));

    /* A ninth takes the place of the last. */
    stage_type("Pra\n");
    CHECK_EQ(mind->list.count, 8);
    CHECK(!strcmp(place_name(0), "Praha") && !strcmp(place_name(7), "New York"));
    press(OS_KEY_DOWN, 3);

    /* Removing, but never the last one. That drops its request too. */
    CHECK_EQ(mind->job, GET_FORECAST);
    press(OS_KEY_BACKSPACE, 1);
    CHECK_EQ(mind->job, NO_JOB);
    CHECK_EQ(mind->list.count, 7);
    CHECK_EQ(strlen(place_name(0)), 31);
    press(OS_KEY_RIGHT, 6);
    press(OS_KEY_BACKSPACE, 1);
    CHECK_EQ(mind->cursor, 5);
    CHECK_EQ(mind->shown, 0);
    CHECK(as_new());
    stage_hold(OS_KEY_BACKSPACE, 1000); /* One for a key held down. */
    CHECK_EQ(mind->list.count, 5);
    press(OS_KEY_LEFT, 5);
    press(OS_KEY_BACKSPACE, 9);
    CHECK_EQ(mind->list.count, 1);
    CHECK(look("places-one"));
    char last[NAME];
    strcpy(last, place_name(0));
    stage_close();
    begin();
    CHECK_EQ(mind->list.count, 1);
    CHECK(!strcmp(place_name(0), last));
    stage_close();
}

/* Choosing a place: a download only when it is needed. */
static void test_choosing(void)
{
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    download(&winter);
    press(OS_KEY_DOWN, 3);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->view, VIEW_HOURS);
    CHECK_EQ(mind->job, NO_JOB); /* Fresh. */
    press(OS_KEY_DOWN, 3);
    press(OS_KEY_RIGHT, 1);
    press(OS_KEY_UP, 1); /* Without Enter nothing changes. */
    CHECK_EQ(mind->shown, 0);
    CHECK_EQ(mind->look.trouble, FINE);
    press(OS_KEY_DOWN, 1);
    press(OS_KEY_RIGHT, 1);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(asked("latitude=49.299"));
    CHECK_EQ(mind->look.trouble, NONE);
    /* Back to the first while it runs: its forecast is still there, and the request is dropped. */
    press(OS_KEY_DOWN, 3);
    press(OS_KEY_LEFT, 1);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->job, NO_JOB);
    CHECK_EQ(mind->look.trouble, FINE);
    stage_wait(61 * 60 * 1000); /* Older than an hour. */
    press(OS_KEY_DOWN, 3);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->job, GET_FORECAST);
    stage_close();
}

/* The first time, the place that home shows comes first. */
static void test_first_time(void)
{
    os_forecast_t home = {.place = {"Sopot", 54442, 18560}, .first = 1797944400};
    fresh();
    stage_weather(&home, OS_WEATHER_IDLE);
    begin();
    CHECK_EQ(mind->list.count, 6);
    CHECK(!strcmp(place_name(0), "Sopot") && !strcmp(place_name(1), "Gdańsk"));
    stage_close();
    fresh();
    home.place = (os_place_t){"Warszawa", 52230, 21012};
    stage_weather(&home, OS_WEATHER_IDLE);
    begin();
    CHECK_EQ(mind->list.count, 5);
    CHECK(!strcmp(place_name(0), "Warszawa") && !strcmp(place_name(1), "Gdańsk"));
    stage_close();

    /* Saved values that are damaged or of another version are left alone. */
    fresh();
    begin();
    download(&winter);
    stage_close();
    saved_t saved;
    list_t list;
    CHECK_EQ(os_load("forecast", &saved, sizeof saved), sizeof saved);
    size_t size = os_load("places", &list, sizeof list);
    CHECK_EQ(size, 4 + 5 * sizeof(entry_t));
    printf("saved: %zu bytes for the forecast, %zu for 5 places, %zu for 8\n", sizeof saved, size,
           sizeof list);
    for (int i = 0; i < 12; i++) {
        list_t bad = list;
        entry_t *e = &bad.entry[2];
        strcpy(bad.entry[0].place.name, "Hel");
        bad.version += i == 1;
        bad.count = i == 2 ? 0 : i == 3 ? 4 : i == 4 ? 6 : i == 5 ? 200 : bad.count;
        e->place.latitude = i == 6 ? 90001 : e->place.latitude;
        e->place.longitude = i == 7 ? -180001 : e->place.longitude;
        e->place.land = i == 8 ? CITY + 1 : e->place.land;
        e->offset = i == 9 ? -901 : e->offset;
        if (i == 10)
            e->place.name[0] = 0;
        if (i == 11)
            memset(e->place.name, 'a', NAME);
        os_save("places", &bad, size);
        begin();
        CHECK_EQ(mind->list.count, 5);
        CHECK(!strcmp(place_name(0), i ? "Gdańsk" : "Hel"));
        stage_close();
    }
    os_save("places", &list, size);
    for (int i = 0; i < 9; i++) {
        saved_t bad = saved;
        forecast_t *f = &bad.forecast;
        bad.version += i == 1;
        f->first = i == 2 ? 0 : i == 3 ? f->days[1].start : f->first;
        f->offset = i == 4 ? 54001 : f->offset;
        f->days[3].start = i == 5 ? f->days[2].start : f->days[3].start;
        f->days[6].start += i == 6 ? 7201 : 0;
        if (i == 7)
            memset(f->place.name, 'a', NAME);
        os_save("forecast", &bad, i == 8 ? sizeof bad - 4 : sizeof bad);
        begin();
        CHECK_EQ(mind->look.trouble, i ? NONE : FINE);
        stage_close();
    }
    unsigned seed = 7;
    for (int i = 0; i < 300; i++) {
        saved_t bad = saved;
        list_t bad_list = list;
        for (int n = 0; n < 3; n++) {
            seed = seed * 1664525u + 1013904223u;
            ((uint8_t *)&bad)[(seed >> 8) % sizeof bad] = (uint8_t)(seed >> 24);
            ((uint8_t *)&bad_list)[(seed >> 12) % size] = (uint8_t)(seed >> 20);
        }
        os_save("forecast", &bad, i % 5 ? sizeof bad : sizeof bad - 4);
        os_save("places", &bad_list, i % 7 ? size : size - 1);
        begin();
        stage_wait(20);
        for (int view = 0; view < 4; view++) {
            stage_press(OS_KEY_RIGHT, 0);
            stage_press(OS_KEY_DOWN, 0);
        }
        stage_close();
    }
}

/* --- Requests --- */

static void test_requests(void)
{
    /* Its memory and the largest request with its answer have to fit into the page. */
    CHECK(sizeof(weather_t) + 512 + ANSWER <= 55000);
    CHECK_EQ(app_weather.memory, sizeof(weather_t));
    printf("memory: %zu bytes\n", sizeof(weather_t));

    /* Nothing without Enter, whatever else is pressed. */
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    stage_open(&app_weather);
    stage_http_text(200, "text/plain", "x");
    const os_http_t *r = stage_http_sent(NULL);
    static char last[600];
    strcpy(last, r ? r->url : "");
    for (unsigned c = 1; c < 256; c++)
        if (c != OS_KEY_ENTER && c != OS_KEY_ESC)
            stage_press(c, 0);
    for (int i = 0; i < 5; i++) {
        stage_press(OS_KEY_DOWN, 0);
        stage_press(OS_KEY_RIGHT, 0);
    }
    r = stage_http_sent(NULL);
    CHECK(!strcmp(last, r ? r->url : ""));
    stage_close();

    /* Closing while the forecast runs, and while the air runs. */
    fresh();
    begin();
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_IDLE);
    begin();
    CHECK_EQ(mind->look.trouble, NONE);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ENTER, 0); /* A second one changes nothing. */
    body(made_forecast(&winter));
    CHECK_EQ(mind->job, GET_AIR);
    stage_press(OS_KEY_ESC, 0);
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_OFFLINE); /* Home still gets its hours. */
    begin();
    CHECK_EQ(mind->look.trouble, FINE);
    CHECK_EQ(mind->saved.forecast.air.time, 0);

    /* All keys work while a request runs, and its answer is taken in any view. */
    stage_press(OS_KEY_ENTER, 0);
    press(OS_KEY_RIGHT, 3);
    press(OS_KEY_DOWN, 1);
    press(OS_KEY_RIGHT, 2);
    CHECK_EQ(mind->job, GET_FORECAST);
    made_t m = winter;
    m.temperature[0] = 9;
    body(made_forecast(&m));
    CHECK_EQ(mind->saved.forecast.hours[0].temperature, 9);
    press(OS_KEY_DOWN, 2);
    stage_type("Lu");
    body(made_air(&m));
    CHECK_EQ(mind->saved.forecast.air.index, 47);
    CHECK(as_new());

    /* The search and a download never run at once: the later one wins. */
    stage_press(OS_KEY_ESC, 0);
    press(OS_KEY_UP, 3);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("Xx\n");
    CHECK_EQ(mind->job, GET_PLACES);
    CHECK(asked("geocoding"));
    stage_press(OS_KEY_ESC, 0);
    CHECK_EQ(mind->job, NO_JOB);
    stage_close();

    /* The longest name, all of letters with two bytes. */
    begin();
    for (int i = 0; i < 40; i++)
        stage_press(0x17c, 0);
    CHECK(strlen(mind->query) <= 39);
    press(OS_KEY_DOWN, 1);
    CHECK(look("search-longest"));
    stage_press(OS_KEY_ENTER, 0);
    r = stage_http_sent(NULL);
    CHECK(strlen(r->url) < 256 && strstr(r->url, "%BC&count=4&language=pl&format=json"));
    stage_close();

    /* The hosts of app.json are those of the test, and there are three. */
    int hosts = 0;
    char json[2048];
    FILE *f = fopen("apps/weather/app.json", "r");
    CHECK(f);
    if (f) {
        json[fread(json, 1, sizeof json - 1, f)] = 0;
        fclose(f);
        for (const char *p = app_network; *p; p += strlen(p) + 1, hosts++) {
            char quoted[80];
            snprintf(quoted, sizeof quoted, "\"%s\"", p + 1);
            CHECK(*p == 'h' && strstr(json, quoted));
        }
    }
    CHECK_EQ(hosts, 3);
}

/* --- The other places --- */

/* A download up to the point where the other places are asked for, or are not. */
static void to_others(void)
{
    stage_press(OS_KEY_ENTER, 0);
    body(made_forecast(&winter));
    body(made_air(&winter));
}

/* The longest answer that the service could give for one place. */
static int longest_row(char *out, int index)
{
    static text_out_t o;
    o.n = 0;
    add(&o, "{\"latitude\":-89.999999999,\"longitude\":-179.999999999,\"generationtime_ms\":"
            "1234.12345678901234567,\"utc_offset_seconds\":-43200,\"timezone\":"
            "\"America/Argentina/ComodRivadavia\",\"timezone_abbreviation\":\"GMT+12:45\","
            "\"elevation\":-1234.0,\"location_id\":%d,\"hourly_units\":{\"time\":\"unixtime\","
            "\"temperature_2m\":\"°C\",\"weather_code\":\"wmo code\"},\"hourly\":{\"time\":[",
        index);
    for (int i = 0; i < 24; i++)
        add(&o, "%s%d", i ? "," : "", 1797944400 + i * 3600);
    for (int i = 0; i < 24; i++)
        add(&o, "%s-10.5", i ? "," : "],\"temperature_2m\":[");
    for (int i = 0; i < 24; i++)
        add(&o, "%s95", i ? "," : "],\"weather_code\":[");
    add(&o, "]},\"daily_units\":{\"time\":\"unixtime\",\"sunrise\":\"unixtime\",\"sunset\":"
            "\"unixtime\"},\"daily\":{\"time\":[1797894000],\"sunrise\":[1797923096],"
            "\"sunset\":[1797949390]}}");
    memcpy(out, o.text, (size_t)o.n + 1);
    return o.n;
}

static void test_others(void)
{
    /* One Enter on a new device fills every row. */
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    to_others();
    CHECK_EQ(mind->job, GET_OTHERS);
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_IDLE); /* Home comes last. */
    const os_http_t *r = stage_http_sent(NULL);
    CHECK(r && !strcmp(r->url, "https://api.open-meteo.com/v1/forecast?"
                               "latitude=49.299,52.230,40.713,35.677&"
                               "longitude=19.949,21.012,-74.006,139.650&"
                               "hourly=temperature_2m,weather_code&daily=sunrise,sunset&"
                               "forecast_hours=24&forecast_days=1&timeformat=unixtime&"
                               "timezone=auto"));
    CHECK(look("winter")); /* No other view says that something is loading. */
    press(OS_KEY_DOWN, 1);
    CHECK(look("week"));
    press(OS_KEY_DOWN, 1);
    CHECK(look("air-winter"));
    press(OS_KEY_DOWN, 1);
    CHECK(look("places-coming"));
    press(OS_KEY_RIGHT, 1);
    CHECK(as_new());
    press(OS_KEY_LEFT, 1);
    body(made_others(&winter));
    CHECK_EQ(mind->job, NO_JOB);
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_OFFLINE);
    CHECK(look("places-first"));
    press(OS_KEY_RIGHT, 4);
    CHECK(look("places-first-end"));
    press(OS_KEY_LEFT, 4);
    static list_t full;
    full = mind->list;
    for (int i = 0; i < 5; i++)
        CHECK_EQ(full.entry[i].first, winter.first);
    CHECK_EQ(full.entry[1].temperature[0], -3);
    CHECK_EQ(full.entry[3].offset, -300);
    stage_close(); /* It is saved. */
    begin();
    CHECK(!memcmp(&mind->list, &full, sizeof full));

    /* Not again while every row is younger than 2 hours. */
    for (int i = 0; i < 6; i++) {
        entry_t *e = &mind->list.entry[3];
        *e = full.entry[3];
        static const int moved[] = {0, -3600, -6000, -7200, 0, 86400};
        e->first = i == 4 ? 0 : (uint32_t)((int)e->first + moved[i]);
        to_others();
        CHECK_EQ(mind->job, i < 3 ? NO_JOB : GET_OTHERS);
        if (mind->job) {
            CHECK_EQ(mind->others_count, 4); /* All of them, not only the old one. */
            body(made_others(&winter));
            CHECK_EQ(e->first, winter.first);
        }
        CHECK_EQ(os_weather_read(NULL), OS_WEATHER_OFFLINE);
    }

    /* When the air fails because there is no way out, this is not tried. */
    static const struct {
        int status, length;
        bool sent;
    } airs[] = {{0, OS_OFFLINE, false}, {0, OS_DENIED, false}, {429, 1, false},
                {500, 1, true},         {200, 1, true},        {0, OS_FAILED_REQUEST, true}};
    for (unsigned i = 0; i < sizeof airs / sizeof *airs; i++) {
        mind->list.entry[2].first = 0;
        stage_weather(NULL, OS_WEATHER_IDLE);
        stage_press(OS_KEY_ENTER, 0);
        body(made_forecast(&winter));
        stage_http(airs[i].status, "application/json", "{", airs[i].length);
        stage_wait(150);
        CHECK_EQ(mind->job, airs[i].sent ? GET_OTHERS : NO_JOB);
        if (mind->job)
            body(made_others(&winter));
        CHECK_EQ(os_weather_read(NULL), OS_WEATHER_OFFLINE);
    }

    /* Its own failure is silent and takes nothing away. The last two are one place too few and
     * one too many. */
    static made_t many[8];
    for (int i = 0; i < 8; i++) {
        many[i] = winter;
        many[i].hours = 24;
        many[i].days = 1;
        many[i].temperature[0] = 30 + i;
    }
    for (unsigned i = 0; i < sizeof airs / sizeof *airs + 2; i++) {
        mind->list = full;
        mind->list.entry[2].first -= 7200;
        list_t was = mind->list;
        stage_weather(NULL, OS_WEATHER_IDLE);
        to_others();
        CHECK_EQ(mind->job, GET_OTHERS);
        if (i < sizeof airs / sizeof *airs)
            stage_http(airs[i].status, "application/json", "{", airs[i].length);
        else
            stage_http_text(200, "application/json", made_rows(many, i % 2 ? 5 : 3));
        stage_wait(150);
        CHECK_EQ(mind->job, NO_JOB);
        CHECK(!memcmp(&mind->list, &was, sizeof was));
        CHECK(mind->trouble == FINE && mind->air_trouble == FINE);
        CHECK_EQ(os_weather_read(NULL), OS_WEATHER_OFFLINE);
        CHECK(look("winter"));
    }

    /* A place removed while it runs: each answer still goes to its own place. */
    mind->list = full;
    mind->list.entry[4].first = 0;
    to_others();
    press(OS_KEY_DOWN, 3);
    press(OS_KEY_RIGHT, 2);
    press(OS_KEY_BACKSPACE, 1); /* Warsaw, the second of the four. */
    CHECK_EQ(mind->job, GET_OTHERS);
    CHECK_EQ(mind->list.count, 4);
    body(made_rows(many, 4));
    CHECK_EQ(mind->list.entry[0].temperature[0], 5);
    CHECK_EQ(mind->list.entry[1].temperature[0], 30);
    CHECK_EQ(mind->list.entry[2].temperature[0], 32);
    CHECK_EQ(mind->list.entry[3].temperature[0], 33);
    CHECK(!strcmp(place_name(3), "Tokyo"));
    CHECK(as_new());
    /* The shown place removed as well: the others go on. */
    mind->list.entry[1].first = 0;
    press(OS_KEY_UP, 3);
    to_others();
    press(OS_KEY_DOWN, 3);
    press(OS_KEY_BACKSPACE, 1);
    CHECK_EQ(mind->job, GET_OTHERS);
    body(made_rows(many + 4, 3));
    CHECK_EQ(mind->list.entry[0].temperature[0], 34);
    CHECK_EQ(mind->list.entry[2].temperature[0], 36);

    /* Keys that start another request drop it, others do not. Its answer is never taken. */
    for (int i = 0; i < 4; i++) {
        stage_close();
        fresh();
        begin();
        to_others();
        CHECK_EQ(mind->job, GET_OTHERS);
        if (i == 0) { /* The same place again. */
            stage_press(OS_KEY_ENTER, 0);
            CHECK_EQ(mind->job, GET_FORECAST);
        } else if (i == 1) { /* Another one. */
            press(OS_KEY_DOWN, 3);
            press(OS_KEY_RIGHT, 1);
            stage_press(OS_KEY_ENTER, 0);
            CHECK_EQ(mind->job, GET_FORECAST);
            CHECK(asked("latitude=49.299&"));
        } else if (i == 2) { /* The search, but not the typing. */
            stage_type("Xyz");
            CHECK_EQ(mind->job, GET_OTHERS);
            stage_press(OS_KEY_ENTER, 0);
            CHECK_EQ(mind->job, GET_PLACES);
        } else { /* The shown place is fresh: nothing new is asked for. */
            press(OS_KEY_DOWN, 3);
            stage_press(OS_KEY_ENTER, 0);
            CHECK_EQ(mind->job, GET_OTHERS);
            body(made_others(&winter));
            CHECK_EQ(mind->list.entry[4].first, winter.first);
            continue;
        }
        stage_http(0, NULL, NULL, OS_OFFLINE);
        stage_wait(150);
        CHECK_EQ(mind->job, NO_JOB); /* It does not come back by itself. */
        CHECK_EQ(mind->list.entry[4].first, 0);
        CHECK_EQ(os_weather_read(NULL), OS_WEATHER_OFFLINE);
    }

    /* Closing the app. */
    stage_close();
    fresh();
    begin();
    to_others();
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_OFFLINE);

    /* Without a clock too, and with one other place, which is answered by an object. */
    fresh();
    begin();
    mind->list.count = 2;
    stage_time(NULL);
    to_others();
    CHECK_EQ(mind->job, GET_OTHERS);
    CHECK(asked("latitude=49.299&longitude=19.949&hourly=temperature_2m,weather_code&daily"));
    body(made_others(&winter));
    CHECK_EQ(mind->list.entry[1].first, winter.first);
    to_others();
    CHECK_EQ(mind->job, NO_JOB);
    mind->list.count = 1; /* Nobody else. */
    to_others();
    CHECK_EQ(mind->job, NO_JOB);
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_OFFLINE);
    clock_at(2026, 12, 22, 1, 14, 5, 60);

    /* Seven others with the longest address and the longest answer. */
    mind->list = full;
    mind->list.count = PLACES;
    for (int i = 1; i < PLACES; i++) {
        mind->list.entry[i] = full.entry[1];
        mind->list.entry[i].place.latitude = -89999;
        mind->list.entry[i].place.longitude = -179999;
        mind->list.entry[i].first = 0;
    }
    to_others();
    CHECK_EQ(mind->others_count, 7);
    r = stage_http_sent(NULL);
    CHECK(asked("longitude=-179.999,") && strstr(r->url, "&timezone=auto"));
    size_t url = strlen(r->url), n = 1;
    CHECK(url <= URL);
    static char answer[2 * ANSWER] = "[";
    for (int i = 0; i < 7; i++) {
        n += (size_t)longest_row(answer + n, i);
        answer[n++] = i < 6 ? ',' : ']';
    }
    printf("seven places: address %zu bytes, longest answer %zu\n", url, n);
    CHECK(n <= ANSWER);
    stage_http(200, "application/json", answer, (int)n);
    stage_wait(150);
    CHECK_EQ(mind->list.entry[1].first, winter.first);
    CHECK_EQ(mind->list.entry[1].offset, -720);
    CHECK_EQ(mind->list.entry[1].temperature[0], -11);
    stage_close();
}

/* --- Step by step --- */

static unsigned dice(unsigned below)
{
    static unsigned seed = 2026;
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 16) % below;
}

/* What the keys lead to looks like a new picture of the same state, also in the middle of a glide
 * of the hour. The days are compared once they rest: a picture that would move no edge is left
 * out. */
static void test_steps(void)
{
    static const unsigned keys[] = {OS_KEY_RIGHT, OS_KEY_RIGHT, OS_KEY_RIGHT, OS_KEY_LEFT,
                                    OS_KEY_LEFT,  OS_KEY_RIGHT, OS_KEY_DOWN,  OS_KEY_UP};
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    download(&winter);
    press(OS_KEY_DOWN, 3);
    press(OS_KEY_RIGHT, 1);
    download(&summer); /* Refused: the clock is right, the forecast is of June. */
    unmarked = false;
    int seen[5] = {0};
    for (int i = 0; i < 1200; i++) {
        unsigned key = keys[dice(8)];
        if (dice(40) == 0)
            key = dice(2) ? 'g' : OS_KEY_ESC;
        if (key == OS_KEY_ESC && mind->view != VIEW_SEARCH && !mind->hour.to)
            key = OS_KEY_DOWN;
        if (dice(2))
            stage_press(key, 0);
        else
            for (int kind = 0; kind < 3; kind++)
                stage_key(key, 0, (os_key_kind_t[]){OS_PRESS, OS_REPEAT, OS_RELEASE}[kind]);
        if (!stage_is_open())
            begin();
        stage_wait((int)dice(3) * 40);
        if (dice(60) == 0)
            stage_wait((int)dice(90) * 60000);
        if (mind->view == VIEW_WEEK)
            stage_wait(700);
        seen[mind->view]++;
        if (!as_new()) {
            printf("step %d: view %d, hour %d, day %d\n", i, mind->view, mind->hour.to,
                   mind->day.to);
            CHECK(false);
            break;
        }
    }
    for (int i = 0; i < 5; i++)
        CHECK(seen[i] > 20);
    CHECK(!unmarked);
    stage_close();

    /* At rest nothing is drawn within the minute, and a key that does nothing changes nothing. */
    fresh();
    clock_at(2026, 12, 22, 1, 14, 0, 60);
    begin();
    download(&winter);
    stage_wait(1000);
    unsigned drawn = stage_drawn();
    stage_wait(6 * 60 * 1000);
    CHECK_EQ(stage_drawn(), drawn);
    static uint16_t was[GFX_W * GFX_ROWS];
    memcpy(was, stage_pixels(), sizeof was);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_TAB, 0);
    CHECK(!memcmp(was, stage_pixels(), sizeof was));
    press(OS_KEY_RIGHT, 5);
    stage_press(OS_KEY_ESC, 0); /* Back to now, then out. */
    CHECK(stage_is_open());
    CHECK_EQ(mind->hour.to, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

static void type_cyrillic(const char *text)
{
    const char *end = text + strlen(text);
    while (text < end)
        stage_press(gfx_utf8(&text, end), 0);
}

static void test_russian(void)
{
    static const struct {
        const char *typed, *query, *found;
        int rows; /* With that of the internet. */
    } searches[] = {{"москва", "Москва", "Москва", 2},
                    {"МОСКВА", "МОСКВА", "Москва", 2},
                    {"петер", "Петер", "Санкт-Петербург", 2},
                    {"санкт-п", "Санкт-п", "Санкт-Петербург", 2},
                    {"йорк", "Йорк", "Нью-Йорк", 2},
                    {"кишинев", "Кишинев", "Кишинёв", 2},
                    {"ёреван", "Ёреван", "Ереван", 2},
                    {"дону", "Дону", "Ростов-на-Дону", 2},
                    {"gda", "Gda", "Gdańsk", 2}};
    stage_language("ru");
    fresh();
    clock_at(2026, 12, 22, 1, 14, 5, 60);
    begin();
    CHECK_EQ(mind->list.count, 5);
    CHECK(!strcmp(place_name(0), "Москва") && !strcmp(place_name(4), "Токио"));
    CHECK(stage_typing());
    type_cyrillic("ююю"); /* The key of Down. */
    CHECK_EQ(mind->view, VIEW_PLACES);
    stage_press('.', OS_CYRILLIC); /* The key of Right. */
    CHECK_EQ(mind->cursor, 1);
    type_cyrillic("Б");
    CHECK_EQ(mind->cursor, 0);
    stage_press('/', 0); /* The same four in Latin, right away. */
    stage_press(',', 0);
    CHECK_EQ(mind->cursor, 0);
    stage_press(';', 0);
    CHECK_EQ(mind->view, VIEW_AIR);
    stage_press('.', 0);
    CHECK_EQ(mind->view, VIEW_PLACES);
    for (unsigned i = 0; i < sizeof searches / sizeof *searches; i++) {
        type_cyrillic(searches[i].typed);
        CHECK(stage_typing()); /* The Cyrillic layout is there only then. */
        CHECK(!strcmp(mind->query, searches[i].query));
        CHECK_EQ(search_rows(mind), searches[i].rows);
        uint8_t fits[CITIES];
        CHECK_EQ(fitting_cities(mind->query, fits), 1);
        CHECK(!strcmp(cities[fits[0]].place.name, searches[i].found));
        stage_press(OS_KEY_ESC, 0);
    }

    /* Without a query all are there, the Russian ones first. */
    type_cyrillic("м");
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK_EQ(search_rows(mind), CITIES);
    press(OS_KEY_DOWN, CITIES + 5);
    CHECK_EQ(mind->pick, CITIES - 1);
    uint8_t fits[CITIES];
    fitting_cities("", fits);
    CHECK_EQ(fits[0], LATIN);
    stage_press(OS_KEY_ESC, 0);

    type_cyrillic("сочи");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(place_name(0), "Сочи"));
    CHECK_EQ(mind->list.entry[0].place.land, SEA);
    CHECK(asked("latitude=43.600&longitude=39.730"));
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(150);

    /* The internet gets the name in percents and answers in Russian. */
    type_cyrillic("тверь");
    CHECK_EQ(search_rows(mind), 1);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(asked("search?name=%D0%A2%D0%B2%D0%B5%D1%80%D1%8C&count=4&language=ru&format=json"));
    answer_place("Тверь", 56.858, 35.9);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(place_name(0), "Тверь"));
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(150);
    for (int i = 0; i < 40; i++)
        type_cyrillic("щ");
    CHECK_EQ(strlen(mind->query), 62);
    stage_press(OS_KEY_ENTER, 0);
    const os_http_t *r = stage_http_sent(NULL);
    CHECK(strlen(r->url) < 320 && strstr(r->url, "%89&count=4&language=ru&format=json"));
    stage_close();

    /* In the other languages the Russian names stay away. */
    stage_language("en");
    begin();
    CHECK(!stage_typing());
    stage_type("x");
    CHECK(mind->view == VIEW_SEARCH && !stage_typing());
    stage_close();
    CHECK_EQ(fitting_cities("", fits), LATIN);
    CHECK_EQ(fitting_cities("Москва", fits), 0);
    stage_language("ru");

    /* Every name of a pollen fits its column, and the rows of a trouble the screen. */
    for (int i = 0; i < POLLEN; i++)
        CHECK(width(text_in("ru", (text_t)(TEXT_BIRCH + i)), Caption) <= 60);
    for (int i = 0; i < 7; i++) {
        CHECK(width(text_in("ru", (text_t)(TEXT_MONDAY_SHORT + i)), CaptionB) <= 24);
        CHECK(width(text_in("ru", (text_t)(TEXT_MONDAY + i)), SmallB) <= 70);
    }
    CHECK(width(T(OFF_SEASON_HINT), Caption) <= 216);
    CHECK(chosen_place(5, T(NOW)) - width(T(NOW), CaptionB) / 2 >= 0);
    stage_language("pl");
}

int main(void)
{
    stage_declares(app_network, sizeof app_network);
    stage_services(true); /* A request waits until the test has an answer. */
    stage_language("pl");
    test_values();
    test_answers();
    test_other_places();
    test_null();
    test_rows();
    test_places();
    test_percent();
    test_pictures();
    test_language("en", "lisbon");
    for (int i = 0; i < LANGUAGES; i++)
        test_language(languages[i], "lis");
    test_troubles();
    test_times();
    test_zones();
    test_heading();
    test_pollen();
    test_search();
    test_choosing();
    test_first_time();
    test_requests();
    test_others();
    test_steps();
    test_russian();
    TEST_END();
}
