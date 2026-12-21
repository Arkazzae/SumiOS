/* The stage itself, where a mistake would hide mistakes in every app. */
#include <math.h>
#include <string.h>

#include "stage/stage.h"
#include "test.h"

typedef struct {
    char text[64];
    int64_t opened;
} probe_t;

static os_key_t last;

static void open(void *app, int64_t now)
{
    probe_t *p = app;
    CHECK(!*p->text);
    p->opened = now;
    os_typing(true);
}

static void close(void *app)
{
    probe_t *p = app;
    os_save("text", p->text, sizeof p->text);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    probe_t *p = app;
    char text[4] = "";
    (void)now;
    last = *key;
    if (os_key_text(key, text))
        strcat(p->text, text);
    return key->code != OS_KEY_ESC;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    probe_t *p = app;
    (void)s;
    return now < p->opened + 1000000 ? now : OS_NEVER;
}

static const os_app_t probe = {SUMIOS_API, sizeof(probe_t), open, close, key, draw};

static void test_life(void)
{
    char text[64] = "";
    stage_open(&probe);
    stage_wait(3000);
    CHECK(stage_drawn() >= 59 && stage_drawn() <= 61); /* One second of frames, then rest. */

    stage_type("Zażółć, Ł");
    CHECK_EQ(last.held, OS_ALT | OS_SHIFT);
    CHECK_EQ(last.kind, OS_RELEASE);
    stage_press(OS_KEY_UP, 0);
    CHECK_EQ(last.held, OS_FN); /* Arrows need Fn while typing. */
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    CHECK_EQ(os_load("text", text, sizeof text), sizeof text);
    CHECK(!strcmp(text, "Zażółć, Ł"));
}

static void test_card(void)
{
    os_entry_t entry;
    stage_file("/a/b.txt", "hello");
    CHECK(os_look("/a/b.txt", &entry) && entry.size == 5);
    CHECK_EQ(entry.changed, 1797516300); /* 17 December 2026, 14:05. */
    stage_time(&(os_time_t){2024, 2, 29, 3, 23, 59, 59, 60});
    stage_file("/a/c.txt", "");
    CHECK(os_look("/a/c.txt", &entry) && entry.size == 0);
    CHECK_EQ(entry.changed, 1709251199);
    stage_time(NULL);
    stage_file("/a/d.txt", "");
    CHECK(os_look("/a/d.txt", &entry) && entry.changed == 0);

    CHECK(os_rename("/a", "/z"));
    CHECK(!os_look("/a/b.txt", &entry) && os_error() == OS_NOT_FOUND);
    CHECK(!strcmp(stage_file_text("/z/b.txt"), "hello"));
    CHECK(!os_remove("/z"));

    char data[2048] = {0};
    stage_card_space(1);
    os_file_t *file = os_open("/z/big", OS_WRITE);
    CHECK(file && !os_write(file, data, sizeof data) && os_error() == OS_FULL);
    stage_card_in(false);
    CHECK(!os_close(file) && os_error() == OS_NO_CARD);
    CHECK(!os_open("/z/b.txt", OS_READ) && os_error() == OS_NO_CARD);
    stage_card_in(true);

    size_t size = 1;
    CHECK(!stage_file_bytes("/z", &size) && !stage_file_bytes("/none", &size) && size == 1);
    const uint8_t bytes[] = {0, 255, 'a', 0};
    stage_bytes("/z/bytes", bytes, sizeof bytes);
    const uint8_t *got = stage_file_bytes("/z/bytes", &size);
    CHECK(got && size == sizeof bytes && !memcmp(got, bytes, sizeof bytes));
    stage_bytes("/z/bytes", NULL, 0);
    CHECK(stage_file_bytes("/z/bytes", &size) && size == 0);
}

/* As on a device, a folder is no file to read, and its name is taken for one to write. */
static void test_folder_as_file(void)
{
    CHECK(os_make_folder("/box"));
    CHECK(!os_open("/box", OS_READ) && os_error() == OS_NOT_FOUND);
    CHECK(!os_open("/box", OS_WRITE) && os_error() == OS_FAILED);
    CHECK(!os_open("/box", OS_APPEND) && os_error() == OS_FAILED);
    CHECK(os_remove("/box"));
}

static void test_values(void)
{
    char text[8] = "";
    stage_forget();
    CHECK(os_save("a", "one", 4) && os_save("b", "two", 4));
    os_forget("a");
    os_forget("never");
    CHECK_EQ(os_load("a", text, sizeof text), 0);
    CHECK_EQ(os_load("b", text, sizeof text), 4);
    CHECK(!strcmp(text, "two"));
    CHECK(os_save("a", "new", 4));
    CHECK_EQ(os_load("a", text, sizeof text), 4);
    CHECK(!strcmp(text, "new"));
    stage_values_full(true);
    CHECK(!os_save("a", "full", 5));
    CHECK_EQ(os_load("a", text, sizeof text), 4);
    os_forget("a");
    CHECK_EQ(os_load("a", text, sizeof text), 0);
    stage_values_full(false);
    stage_forget();
}

/* The zone follows Warsaw's summer time from what the clock says now. */
static void test_zone(void)
{
    enum { WINTER = 1797516300 - 3600, SUMMER = 1784000000, MARCH_29 = 1774746000 };
    stage_time(&(os_time_t){2026, 12, 17, 3, 14, 5, 0, 60});
    CHECK_EQ(os_zone_offset(WINTER), 60);
    CHECK_EQ(os_zone_offset(SUMMER), 120);
    CHECK_EQ(os_zone_offset(MARCH_29 - 1), 60); /* Summer time starts at 1:00 UTC. */
    CHECK_EQ(os_zone_offset(MARCH_29), 120);
    CHECK_EQ(os_zone_offset(-1), 60);

    /* A clock in New York in winter: still 5 hours behind now, an hour more in summer. */
    stage_time(&(os_time_t){2026, 12, 17, 3, 8, 5, 0, -300});
    CHECK_EQ(os_zone_offset(WINTER + 6 * 3600), -300);
    CHECK_EQ(os_zone_offset(SUMMER), -240);
    stage_time(NULL);
    CHECK_EQ(os_zone_offset(SUMMER), 120);
}

/* Every function that apps are promised exists. */
static void test_exports(void)
{
#define EXPORT(name) (void (*)(void)) name,
    static void (*const table[])(void) = {
#include "../sdk/exports.h"
    };
    for (size_t i = 0; i < sizeof table / sizeof *table; i++)
        for (size_t k = 0; k < i; k++)
            CHECK(table[i] != table[k]);
}

static void test_language(void)
{
    CHECK(!strcmp(os_language(), "en"));
    stage_language("pl");
    CHECK(!strcmp(os_language(), "pl"));
    stage_language("en");
}

static void test_weather(void)
{
    os_forecast_t forecast;
    stage_weather(&(os_forecast_t){.first = 7}, OS_WEATHER_FAILED);
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_FAILED);
    CHECK_EQ(os_weather_read(&forecast), OS_WEATHER_FAILED);
    CHECK_EQ(forecast.first, 7);
}

static void test_chat(void)
{
    char answer[20];
    char prompt[] = "Hi";
    os_chat_message_t question = {false, prompt}, sent[OS_CHAT_MESSAGES];
    os_chat_settings_t settings;
    stage_open(&probe);
    CHECK(!os_chat_settings(&settings));
    stage_chat("ok", OS_CHAT_LOADING);
    CHECK(os_chat_select(OS_CHAT_GOOGLE));
    CHECK(os_chat_settings(&settings));
    CHECK_EQ(os_chat_send(&question, 1), OS_CHAT_LOADING);
    prompt[0] = 'X';
    CHECK_EQ(stage_chat_sent(sent), 1);
    CHECK(!strcmp(sent[0].text, "Hi"));
    CHECK_EQ(os_chat_send(&question, 1), OS_CHAT_BUSY);
    CHECK_EQ(os_chat_read(answer, sizeof answer), OS_CHAT_LOADING);
    CHECK(!strcmp(answer, "ok"));
    CHECK(os_chat_select(OS_CHAT_CUSTOM));
    stage_chat("late", OS_CHAT_DONE);
    CHECK_EQ(os_chat_read(answer, sizeof answer), OS_CHAT_IDLE);
    CHECK(!*answer);
    CHECK_EQ(os_chat_send(&question, 1), OS_CHAT_LOADING);
    os_chat_cancel();
    CHECK_EQ(os_chat_read(answer, sizeof answer), OS_CHAT_IDLE);
    CHECK_EQ(os_chat_send(&question, 1), OS_CHAT_LOADING);
    stage_close();
    CHECK_EQ(os_chat_read(answer, sizeof answer), OS_CHAT_IDLE);
    stage_forget();
}

int main(void)
{
    test_exports();
    test_chat();
    test_card();
    test_folder_as_file();
    test_weather();
    test_life();
    test_language();
    test_values();
    test_zone();
    TEST_END();
}
