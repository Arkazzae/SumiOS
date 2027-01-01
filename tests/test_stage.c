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
    stage_type(" № Я");
    CHECK_EQ(last.held, OS_CYRILLIC | OS_SHIFT);
    stage_type("ёЁ");
    CHECK_EQ(last.held, OS_CYRILLIC | OS_FN | OS_SHIFT);
    stage_press(OS_KEY_UP, 0);
    CHECK_EQ(last.held, OS_FN); /* Arrows need Fn while typing. */
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    CHECK_EQ(os_load("text", text, sizeof text), sizeof text);
    CHECK(!strcmp(text, "Zażółć, Ł № ЯёЁ"));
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

static os_file_t *left[3];

static void leave_open(void *app)
{
    (void)app;
    left[0] = os_open("/w/old", OS_WRITE);
    left[1] = os_open("/w/new", OS_WRITE);
    left[2] = os_open("/w/more", OS_APPEND);
    CHECK(left[0] && left[1] && left[2] && os_folder_open("/w"));
    for (int i = 0; i < 3; i++)
        CHECK(os_write(left[i], "half", 4));
}

/* A file is replaced as a whole by an os_close that returns true, or not at all. */
static void test_writers(void)
{
    static char data[3072];
    uint32_t before, now, total;
    stage_card_space(8);
    stage_bytes("/w/old", data, 2048);
    stage_file("/w/more", "one ");
    CHECK(os_space(&before, &total));

    CHECK(!os_open("/named", OS_TEMP));
    os_file_t *scratch = os_open("", OS_TEMP);
    char sample[5];
    CHECK(scratch && os_write(scratch, data, 1200));
    CHECK(os_seek(scratch, 510) && os_write(scratch, "hello", 5));
    CHECK(os_seek(scratch, 510) && os_read(scratch, sample, 5) == 5);
    CHECK(!memcmp(sample, "hello", 5));
    CHECK(os_seek(scratch, 2048) && os_seek(scratch, 2043));
    CHECK(os_read(scratch, sample, 5) == 5 && !memcmp(sample, (char[5]){0}, 5));
    CHECK(os_close(scratch));
    CHECK(os_space(&now, &total) && now == before);

    /* The old content and its space stay until os_close. */
    os_file_t *file = os_open("/w/old", OS_WRITE);
    size_t size;
    CHECK(file && stage_file_bytes("/w/old", &size) && size == 2048);
    CHECK(os_write(file, data, 3072));
    CHECK(stage_file_bytes("/w/old", &size) && size == 2048);
    CHECK(os_space(&now, &total) && now == before - 3);
    CHECK(!os_open("/w/old", OS_READ) && os_error() == OS_FAILED);
    CHECK(!os_rename("/w/old", "/w/x") && !os_remove("/w/old") && os_error() == OS_FAILED);
    CHECK(os_close(file));
    CHECK(stage_file_bytes("/w/old", &size) && size == 3072);
    CHECK(os_space(&now, &total) && now == before - 1);

    /* A full card: later writes fail too, also small ones, and the file stays. */
    stage_card_space(4);
    file = os_open("/w/old", OS_WRITE);
    CHECK(file && os_write(file, data, 3072));
    CHECK(!os_write(file, data, 3072) && os_error() == OS_FULL);
    CHECK(!os_write(file, data, 1) && os_error() == OS_FULL);
    CHECK(!os_close(file) && os_error() == OS_FULL);
    CHECK(stage_file_bytes("/w/old", &size) && size == 3072);
    CHECK(os_space(&now, &total) && now == 4);

    /* A card that was out and is back has lost what was being written. */
    file = os_open("/w/old", OS_WRITE);
    CHECK(file && os_write(file, "x", 1));
    stage_card_in(false);
    stage_card_in(true);
    CHECK(!os_write(file, "y", 1) && !os_close(file) && os_error() == OS_NO_CARD);

    /* So is everything else that was open, until it is opened again. */
    os_entry_t found;
    file = os_open("/w/old", OS_READ);
    os_folder_t *folder = os_folder_open("/w");
    CHECK(file && os_read(file, data, 1) == 1 && folder && os_folder_next(folder, &found));
    stage_card_in(false);
    stage_card_in(true);
    CHECK(!os_read(file, data, 1) && os_error() == OS_NO_CARD);
    CHECK(!os_seek(file, 0) && os_error() == OS_NO_CARD);
    CHECK(!os_folder_next(folder, &found) && os_error() == OS_NO_CARD);
    CHECK(!os_close(file) && os_error() == OS_NO_CARD);
    os_folder_close(folder);
    file = os_open("/w/old", OS_READ);
    CHECK(file && os_read(file, data, 1) == 1 && os_close(file));
    CHECK(stage_file_bytes("/w/old", &size) && size == 3072);

    /* An app that closes nothing. */
    os_app_t careless = probe;
    careless.close = leave_open;
    stage_open(&careless);
    stage_close();
    CHECK(stage_file_bytes("/w/old", &size) && size == 3072);
    CHECK(!strcmp(stage_file_text("/w/new"), ""));
    CHECK(!strcmp(stage_file_text("/w/more"), "one half"));
    CHECK(os_space(&now, &total) && now == 3); /* 4 KB without the four new bytes. */
    for (int i = 0; i < 3; i++)
        CHECK((left[i] = os_open("/w/new", OS_READ)));
    file = os_open("/w/more", OS_READ);
    CHECK(file && os_close(file));
    for (int i = 0; i < 3; i++)
        CHECK(os_close(left[i]));
    stage_card_space(1u << 20);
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

/* A large app: a state and a block, both zeroed, and no music or network while it is open. */
static void *large_state;
static unsigned char *large_block;

static bool zeros(const void *p, size_t size)
{
    const unsigned char *b = p;
    for (size_t i = 0; i < size; i++)
        if (b[i])
            return false;
    return true;
}

static void large_open(void *app, int64_t now)
{
    size_t size = 0;
    (void)now;
    large_state = app;
    large_block = os_memory(&size);
    CHECK_EQ(size, 160 * 1024);
    CHECK(large_block && zeros(large_block, size) && zeros(app, 100));
    memset(large_block, 0xA5, size);
    memset(app, 0x5A, 100);
}

static void large_close(void *app)
{
    CHECK(app == large_state && os_memory(NULL) == large_block && large_block[160 * 1024 - 1] == 0xA5);
}

static bool large_key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    CHECK(app == large_state && os_memory(NULL) == large_block);
    return k->code != OS_KEY_ESC;
}

static int64_t large_draw(void *app, gfx_surface_t *s, int64_t now)
{
    CHECK(app == large_state && os_memory(NULL) == large_block);
    (void)s;
    return now;
}

static void test_large(void)
{
    static const os_app_t large = {SUMIOS_API, OS_LARGE(100, 159 * 1024 + 1), large_open, large_close,
                                   large_key, large_draw};
    static const char section[] = "ha.example\0";
    static const os_track_t song = {.title = "A", .source = "/a.mp3"};
    const os_http_t get = {.method = "GET", .url = "https://a.example/", .limit = 100};
    os_playing_t p;
    size_t size = 1;
    char out[100];
    stage_id("news");
    stage_open(&probe);
    CHECK(!os_memory(&size) && size == 0 && !os_memory(NULL));
    CHECK(os_play(&song, 1, 0) && os_playing(&p));
    stage_close();

    stage_services(true);
    stage_declares(section, sizeof section);
    for (int i = 0; i < 2; i++) {
        stage_open(&large);
        CHECK(!stage_playing(&p)); /* The music of the other app stopped too. */
        CHECK(!os_play(&song, 1, 0) && !os_play_compact(&song, 1, 0) && !os_playing(&p));
        CHECK_EQ(os_request("list", NULL, 0, 100), OS_OFFLINE);
        CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
        CHECK_EQ(os_http(&get), OS_OFFLINE);
        CHECK_EQ(os_http_read(out, sizeof out, NULL), OS_FAILED_REQUEST);
        static const uint8_t notes[] = {60};
        os_wave_t wave;
        uint8_t down[OS_NOTES_MAX];
        os_notes(notes, 1, OS_SQUARE);
        CHECK_EQ(stage_notes(down, &wave), 1);
        CHECK(os_save("large", "1", 1) && os_load("large", out, sizeof out) == 1);
        stage_wait(100);
        stage_press('a', 0);
        stage_press(OS_KEY_ESC, 0);
        CHECK(!stage_is_open() && !os_memory(&size) && size == 0);
    }
    stage_open(&probe);
    CHECK(os_play(&song, 1, 0));
    CHECK_EQ(os_request("list", NULL, 0, 100), OS_PENDING);
    stage_close();
    stage_declares(NULL, 0);
    stage_services(false);
    stage_id(NULL);
}

/* Data in flash: pieces of their own, which go with the table that made them. */
static const os_app_t flash_next;
static const uint8_t *flash_piece;

static void flash_open(void *app, int64_t now)
{
    (void)app, (void)now;
    size_t longest = 0;
    CHECK(os_flash_room(&longest) == 44 * 65536 - 16 && longest == 44 * 65536 - 16);
}

static void flash_close(void *app)
{
    (void)app;
    CHECK(!flash_piece || flash_piece[0] == 1); /* It is still there. */
}

static bool flash_key(void *app, const os_key_t *k, int64_t now)
{
    (void)app, (void)now;
    return k->code == 'b' && os_become(&flash_next);
}

static int64_t flash_draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)s, (void)now;
    return OS_NEVER;
}

static const os_app_t flash_app = {SUMIOS_API, 100, flash_open, flash_close, flash_key, flash_draw};
static const os_app_t flash_next = {SUMIOS_API, OS_LARGE(100, OS_BLOCK_MIN), flash_open, flash_close,
                                    flash_key, flash_draw};

static void test_flash(void)
{
    enum { STEP = OS_FLASH_STEP, SIZE = 2 * STEP + 5 };
    static uint8_t bytes[65536 + STEP];
    size_t longest = 1;
    const uint8_t *p = NULL;
    CHECK(!os_flash_room(&longest) && !longest && !os_flash_start(1) && !os_flash_add("x", 1));

    stage_open(&flash_app);
    size_t room = os_flash_room(NULL);
    CHECK(!os_flash_add("x", 1)); /* Nothing has begun. */
    memset(bytes, 1, SIZE);
    for (int i = 0; i < 3; i++) {
        CHECK(!os_flash_start(0) && os_flash_start(SIZE));
        CHECK_EQ(os_flash_room(NULL), room - 3 * STEP * (size_t)(i + 1));
        for (int at = 0; at < SIZE; at += STEP) {
            const uint8_t *now = os_flash_add(bytes + at, at + STEP < SIZE ? STEP : SIZE - at);
            CHECK(now && (!at || now == p) && (uintptr_t)now % STEP == 0);
            p = now;
        }
        CHECK(p && !memcmp(p, bytes, SIZE) && zeros(p + SIZE, 16) && !os_flash_add("x", 1));
        flash_piece = flash_piece ? flash_piece : p;
    }
    CHECK(flash_piece != p && !memcmp(flash_piece, bytes, SIZE));
    /* The next one gives up what is not finished. */
    CHECK(os_flash_start(SIZE) && os_flash_add(bytes, STEP));
    CHECK(!os_flash_start(room) && os_flash_room(NULL) == room - 9 * STEP && !os_flash_add(bytes, STEP));
    stage_press('b', 0);
    CHECK(stage_app() == &flash_next);
    flash_piece = NULL;
    stage_close();

    stage_open(&flash_app);
    stage_flash(3 * 65536 - 16, 65536 - 16);
    CHECK(os_flash_room(&longest) == 3 * 65536 - 16 && longest == 65536 - 16);
    CHECK(!os_flash_start(65536 - 15) && os_flash_start(65536 - 16) && os_flash_room(&longest) == 2 * 65536 - 16);
    stage_flash(0, 0);
    CHECK(!os_flash_room(&longest) && !longest && !os_flash_start(1));
    stage_flash(room, room);
    stage_flash_fails(true);
    CHECK(os_flash_start(SIZE) && !os_flash_add(bytes, STEP) && !os_flash_add(bytes, STEP));
    CHECK_EQ(os_flash_room(NULL), room - 3 * STEP);
    stage_flash_fails(false);
    CHECK(os_flash_start(1) && os_flash_add(bytes, 1));
    stage_close();

    /* The word at the start of a package, where a page starts and elsewhere. */
    stage_open(&flash_app);
    memcpy(bytes + STEP, "CAPP", 4);
    CHECK(os_flash_start(sizeof bytes) && os_flash_add(bytes, STEP) && os_flash_add(bytes + STEP, STEP));
    CHECK(os_flash_start(STEP) && !os_flash_add(bytes + STEP, STEP) && os_flash_room(NULL) == room);
    CHECK(os_flash_start(sizeof bytes));
    for (int i = 0; i < 16; i++)
        CHECK(os_flash_add(bytes, STEP));
    CHECK(!os_flash_add(bytes + STEP, STEP) && os_flash_room(NULL) == room);
    stage_close();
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
    stage_id("chat");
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
    stage_id(NULL);
}

/* os_notes is for every app, and gives way to music and the microphone as on a device. */
static void test_notes(void)
{
    static const uint8_t chord[] = {60, 64, 67}, nine[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9}, twice[] = {5, 5};
    static const os_track_t track = {.source = "/a.mp3", .title = "A"};
    uint8_t notes[OS_NOTES_MAX];
    os_wave_t wave;
    stage_id("level");
    stage_open(&probe);
    CHECK_EQ(stage_notes(notes, &wave), 0);
    CHECK(os_notes(NULL, 0, OS_SINE) && os_notes(chord, 3, OS_SAW));
    CHECK_EQ(stage_notes(notes, &wave), 3);
    CHECK(wave == OS_SAW && !memcmp(notes, chord, 3));
    /* A refusal of wrong arguments changes nothing. */
    CHECK(!os_notes(nine, 9, OS_SINE) && !os_notes(nine, -1, OS_SINE) && !os_notes(NULL, 1, OS_SINE));
    CHECK(!os_notes(twice, 2, OS_SINE) && !os_notes((uint8_t[]){128}, 1, OS_SINE));
    CHECK(!os_notes(chord, 3, (os_wave_t)4));
    CHECK_EQ(stage_notes(NULL, NULL), 3);
    CHECK(os_play(&track, 1, 0));
    CHECK_EQ(stage_notes(NULL, NULL), 0);
    CHECK(!os_notes(chord, 3, OS_SAW));
    os_stop();
    CHECK(os_notes(nine, 8, OS_SQUARE));
    CHECK_EQ(stage_notes(notes, &wave), 8);
    stage_close();
    CHECK_EQ(stage_notes(notes, &wave), 0);

    stage_id("recorder");
    stage_open(&probe);
    CHECK(os_notes(chord, 3, OS_SAW) && !os_voice(OS_MICROPHONE) && os_voice(OS_SPEAKER));
    CHECK(!os_notes(chord, 3, OS_SAW) && !stage_notes(NULL, NULL));
    CHECK(os_voice(OS_MICROPHONE) && !os_notes(NULL, 0, OS_SAW));
    stage_close();
    stage_forget();
    stage_id(NULL);
}

/* The services reserved for some apps say no to the others, as a device does. */
static void test_reserved(void)
{
    os_chat_message_t question = {false, "Hi"};
    os_chat_settings_t settings;
    os_vpn_status_t vpn;
    int16_t samples[4], turn[3];
    uint8_t bytes[32] = {0};
    char answer[4];
    stage_id("level");
    stage_open(&probe);
    stage_chat("ok", OS_CHAT_DONE);
    stage_services(true);
    CHECK(!os_voice(OS_MICROPHONE) && !os_record(samples, 4) && !os_replay(samples, 4));
    CHECK(!os_ir(1, 2, false));
    CHECK(!os_hid(OS_HID_BLE) && !os_hid_send(1, bytes, 8) && !os_turn(turn));
    CHECK_EQ(os_request("list", NULL, 0, 100), OS_DENIED);
    CHECK(!os_chat_select(OS_CHAT_GOOGLE) && !os_chat_settings(&settings));
    CHECK_EQ(os_chat_send(&question, 1), OS_CHAT_FAILED);
    CHECK_EQ(os_chat_read(answer, sizeof answer), OS_CHAT_IDLE);
    CHECK(!os_vpn_start(OS_VPN_WIREGUARD) && !os_vpn_disconnect() && !os_vpn_forget());
    os_vpn_status(&vpn);
    CHECK_EQ(vpn.state, OS_VPN_UNAVAILABLE);

    stage_id("tuner");
    CHECK(os_voice(OS_MICROPHONE) && !os_voice(OS_SPEAKER) && os_voice(OS_VOICE_OFF));
    stage_id("spectrum");
    CHECK(os_voice(OS_MICROPHONE) && !os_voice(OS_SPEAKER) && os_voice(OS_VOICE_OFF));
    static const char *const players[] = {"gameboy", "nes", "p8", "pce", "sms"};
    for (size_t i = 0; i < sizeof players / sizeof *players; i++) {
        stage_id(players[i]);
        CHECK(!os_voice(OS_MICROPHONE) && !os_voice(3) && os_voice(OS_SPEAKER));
        CHECK(!os_record(samples, 4) && os_replay(samples, 4) && os_voice(OS_VOICE_OFF));
    }
    stage_id("recorder");
    CHECK(os_voice(OS_SPEAKER) && os_voice(OS_VOICE_OFF));
    stage_id("remote");
    CHECK(os_ir(1, 2, false));
    stage_id("keyboard");
    CHECK(os_hid(OS_HID_USB) && os_turn(turn));
    stage_id("news");
    CHECK_EQ(os_request("list", NULL, 0, 100), OS_PENDING);
    stage_id("vpn");
    CHECK(os_vpn_start(OS_VPN_WIREGUARD));
    stage_close();
    stage_services(false);
    stage_forget();
    stage_id(NULL);
}

/* Sushi may type and gets random numbers. */
static void test_sushi(void)
{
    const uint8_t a[8] = {0, 0, 4}, b[8] = {2, 0, 5}, up[8] = {0}, salt[16] = {0};
    uint8_t got[8], one[64], two[64], key[32] = {0};
    int16_t turn[3];
    os_hid_t state;
    static const char *const others[] = {"level", "sushis"};
    for (size_t i = 0; i < 3; i++) {
        stage_id(i < 2 ? others[i] : "sushi");
        stage_sushi(i < 2);
        stage_open(&probe);
        stage_peer("Laptop");
        CHECK(!os_hid(OS_HID_BLE) && !os_hid(OS_HID_USB) && !os_hid_send(1, a, 8));
        os_hid_state(&state);
        CHECK(state.failed && !state.online);
        CHECK(!os_entropy(one, sizeof one) && !stage_hid_next(got));
    }
    stage_sushi(true);
    CHECK(os_hid(OS_HID_BLE) && !os_turn(turn) && !os_hid_send(2, a, 4) && !os_hid_send(1, a, 7));
    os_hid_state(&state);
    CHECK(state.online && !state.failed && !strcmp(state.peer, "Laptop"));

    /* A refused report does not arrive, and the next one does. */
    CHECK(os_hid_send(1, a, 8));
    stage_hid_refuse(2);
    CHECK(!os_hid_send(1, up, 8) && !os_hid_send(1, up, 8) && os_hid_send(1, up, 8) && os_hid_send(1, b, 8));
    CHECK(stage_hid_next(got) && !memcmp(got, a, 8));
    CHECK(stage_hid_next(got) && !memcmp(got, up, 8));
    /* A key that is down goes up with the way, and only once. */
    CHECK(os_hid(OS_HID_USB) && os_hid_send(1, a, 8));
    CHECK(stage_hid_next(got) && !memcmp(got, b, 8));
    CHECK(stage_hid_next(got) && !memcmp(got, up, 8));
    stage_close();
    CHECK(stage_hid_next(got) && !memcmp(got, a, 8));
    CHECK(stage_hid_next(got) && !memcmp(got, up, 8) && !stage_hid_next(got));

    stage_open(&probe);
    stage_hid_ways(false, true);
    CHECK(!os_hid(OS_HID_BLE) && os_hid(OS_HID_USB) && !os_hid(OS_HID_BLE) && !os_hid_send(1, a, 8));
    stage_hid_ways(true, false);
    CHECK(!os_hid(OS_HID_USB) && os_hid(OS_HID_BLE));
    stage_hid_ways(true, true);
    stage_peer("");
    CHECK(!os_hid_send(1, a, 8));

    /* The same for the same seed, and not what os_random gives. */
    stage_random(7);
    CHECK(os_entropy(one, 64) && os_entropy(two, 64) && memcmp(one, two, 64));
    stage_random(7);
    CHECK(os_entropy(two, 64) && !memcmp(one, two, 64));
    stage_random(7);
    uint32_t first = os_random();
    CHECK(memcmp(one, &first, 4));
    CHECK(!os_entropy(one, 0) && !os_entropy(one, 65) && !os_entropy(NULL, 1));
    CHECK(!os_derive("sample", salt) && os_derived(key) == -1 && !os_seal(key, salt, key, 1, one));
    CHECK(!os_unseal(key, salt, one, 1, key) && !os_totp_mac(key, 32, salt, one));
    stage_close();
    stage_random(1);
    stage_id(NULL);
}

/* The answers are canned. The refusals are the device's own, from targets/s3/svc/rules.c. */
/* An app that sends: the cookies come first, whole, and only when they are asked for. */
static void test_http_cookies(void)
{
    static const char section[] = "h*\0h+\0";
    char out[64];
    os_http_meta_t meta;
    os_http_t r = {.method = "GET", .url = "https://a.example/", .limit = 9, .flags = OS_HTTP_COOKIES | OS_HTTP_GZIP};
    stage_open(&probe);
    stage_declares(section, sizeof section);
    CHECK_EQ(os_http(&r), OS_DENIED);
    stage_http_cookies("a=1\nlong=12345\nb=2\n");
    stage_http(200, "text/html", "\x1f\x8b\0\n", 4);
    CHECK_EQ(os_http_stream(&r, 100), OS_PENDING);
    CHECK_EQ(stage_http_sent(NULL)->flags, OS_HTTP_COOKIES | OS_HTTP_GZIP);
    CHECK_EQ(os_http_read(out, sizeof out, &meta), 9);
    CHECK(meta.status == 200 && !memcmp(out, "a=1\nb=2\n\n", 9));
    CHECK_EQ(os_http_read(out, sizeof out, &meta), 4);
    CHECK(!memcmp(out, "\x1f\x8b\0\n", 4));
    CHECK_EQ(os_http_read(out, sizeof out, &meta), 0);
    stage_http_text(200, "text/html", "ab");
    CHECK_EQ(os_http_stream(&r, 100), OS_PENDING);
    CHECK(os_http_read(out, sizeof out, &meta) == 1 && *out == '\n');
    CHECK_EQ(os_http_read(out, sizeof out, &meta), 2);
    CHECK_EQ(os_http_read(out, sizeof out, &meta), 0);
    r.flags = 0;
    stage_http_cookies("a=1\n");
    stage_http_text(200, "text/html", "ab");
    CHECK_EQ(os_http_stream(&r, 100), OS_PENDING);
    CHECK_EQ(os_http_read(out, sizeof out, &meta), 2);
    stage_close();
    stage_declares(NULL, 0);
}

static void test_http(void)
{
    static const char section[] = "fserver?\0fuser?\0ftoken*\0Ha.example\0hb.example\0H{server}\0"
                                  "aAuthorization: Bearer {token}\0";
    os_http_t get = {.method = "GET", .url = "https://a.example/x", .limit = 9}, r = get;
    os_http_meta_t meta;
    char out[32];
    const char *auth;
    stage_open(&probe);
    CHECK_EQ(os_http(&r), OS_DENIED);
    CHECK(!os_account("user", out, sizeof out));
    stage_declares(section, sizeof section);
    CHECK_EQ(os_http_read(out, sizeof out, &meta), OS_FAILED_REQUEST);

    /* Without an answer the computer is offline, or the app waits for one. */
    CHECK_EQ(os_http(&r), OS_PENDING);
    CHECK_EQ(os_http(&r), OS_IN_USE);
    CHECK_EQ(os_http_read(out, sizeof out, &meta), OS_OFFLINE);
    stage_services(true);
    CHECK_EQ(os_http(&r), OS_PENDING);
    CHECK_EQ(os_http_read(out, sizeof out, &meta), OS_PENDING);
    stage_http_text(404, "text/plain", "none");
    CHECK_EQ(os_http_read(out, sizeof out, &meta), 4);
    CHECK(!memcmp(out, "none", 4) && meta.status == 404 && !strcmp(meta.type, "text/plain"));
    CHECK_EQ(os_http_read(out, sizeof out, &meta), OS_FAILED_REQUEST);
    stage_services(false);

    /* What the app sent, and the header the system adds, which needs the account. */
    r = (os_http_t){"POST", "https://a.example/x", "X-A: b\r\n", "a\0b", 3, 9, OS_HTTP_ACCOUNT};
    CHECK_EQ(os_http(&r), OS_UNCONFIGURED);
    stage_account("server=nas.example\nuser=ann\ntoken=key\n");
    stage_http(200, NULL, NULL, 0);
    CHECK_EQ(os_http(&r), OS_PENDING);
    const os_http_t *sent = stage_http_sent(&auth);
    CHECK(!strcmp(sent->method, "POST") && !strcmp(sent->url, "https://a.example/x") &&
          !strcmp(sent->headers, "X-A: b\r\n") && sent->length == 3 && !memcmp(sent->body, "a\0b", 3));
    CHECK(!strcmp(auth, "Authorization: Bearer key"));
    CHECK_EQ(os_http_read(NULL, 0, &meta), 0);
    CHECK(meta.status == 200 && !meta.type[0]);
    CHECK(os_account("user", out, sizeof out) && !strcmp(out, "ann"));
    CHECK(!os_account("token", out, sizeof out) && !*out);

    /* Refused, and the last request stays the last. */
    static const struct {
        const char *url, *headers;
        uint32_t flags;
        int want;
    } wrong[] = {
        {"https://c.example/", NULL, 0, OS_DENIED},
        {"http://a.example/", NULL, 0, OS_DENIED},
        {"https://a.example/", "Host: c.example\r\n", 0, OS_DENIED},
        {"https://a.example/", "X-A: b", 0, OS_DENIED},
        {"https://b.example/", NULL, OS_HTTP_ACCOUNT, OS_DENIED},
    };
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        r = (os_http_t){"GET", wrong[i].url, wrong[i].headers, NULL, 0, 9, wrong[i].flags};
        CHECK_EQ(os_http(&r), wrong[i].want);
    }
    CHECK(!strcmp(stage_http_sent(NULL)->method, "POST"));
    stage_agrees(false);
    CHECK_EQ(os_http(&get), OS_DENIED);
    CHECK(!os_account("user", out, sizeof out));
    stage_agrees(true);

    /* An error, more than was asked for, HEAD, a cancelled one and the app's end. */
    stage_http(0, NULL, NULL, OS_FAILED_REQUEST);
    CHECK_EQ(os_http(&get), OS_PENDING);
    CHECK_EQ(os_http_read(out, sizeof out, &meta), OS_FAILED_REQUEST);
    stage_http_text(200, NULL, "0123456789");
    CHECK_EQ(os_http(&get), OS_PENDING);
    CHECK_EQ(os_http_read(out, sizeof out, &meta), OS_TOO_LARGE);
    r = get;
    r.method = "HEAD";
    stage_http_text(200, NULL, "0123456789");
    CHECK_EQ(os_http(&r), OS_PENDING);
    CHECK_EQ(os_http_read(out, sizeof out, &meta), 0);
    stage_http_text(200, NULL, "old");
    CHECK_EQ(os_http(&get), OS_PENDING);
    os_cancel();
    CHECK_EQ(os_http_read(out, sizeof out, &meta), OS_FAILED_REQUEST);
    CHECK_EQ(os_http(&get), OS_PENDING);
    stage_close();

    /* One job for both kinds of request, and the memory an app leaves for it. */
    stage_id("news");
    stage_services(true);
    stage_open(&probe);
    CHECK_EQ(os_http(&get), OS_PENDING);
    CHECK_EQ(os_request("list", NULL, 0, 100), OS_IN_USE);
    CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
    os_cancel();
    CHECK_EQ(os_request("list", NULL, 0, 100), OS_PENDING);
    CHECK_EQ(os_http(&get), OS_IN_USE);
    stage_close();
    stage_services(false);
    stage_id(NULL);
    os_app_t large = probe;
    get.limit = OS_RESPONSE_MAX;
    /* 65,536 less the stack, the job, the URL with two ends and the answer. */
    large.memory = 65536 - 10240 - ((256 + 19 + 2 + OS_RESPONSE_MAX + 15) & ~15);
    stage_open(&large);
    CHECK_EQ(os_http(&get), OS_PENDING);
    stage_close();
    large.memory++;
    stage_open(&large);
    CHECK_EQ(os_http(&get), OS_TOO_LARGE);
    stage_close();
    stage_account(NULL);
    stage_declares(NULL, 0);
}

static void test_notices(void)
{
    static const os_time_t set = {2026, 12, 17, 3, 14, 5, 0, 60};
    const int64_t utc = 1797512700; /* The same in UTC. */
    bool waits;
    stage_forget();
    stage_time(NULL);
    CHECK(!os_notify(&(os_notice_t){.title = "a", .at = utc + 60})); /* No clock. */
    CHECK(os_notify(&(os_notice_t){.title = "a"}));
    CHECK(!stage_notice(0, NULL)->at);
    stage_time(&set);
    CHECK(!os_notify(&(os_notice_t){0}));
    CHECK(os_notify(&(os_notice_t){.title = "b", .line = "c", .at = utc + 60, .tag = 3}));
    CHECK(os_notify(&(os_notice_t){.title = "d", .at = utc + 30}));
    CHECK_EQ(stage_notice(0, &waits)->at, utc + 30);
    CHECK(waits);
    CHECK(!strcmp(stage_notice(1, &waits)->line, "c"));
    CHECK_EQ(stage_notice(1, NULL)->tag, 3);
    CHECK(!strcmp(stage_notice(2, &waits)->title, "a") && !waits);
    CHECK(!stage_notice(3, NULL) && !stage_notice(-1, NULL));
    stage_open(&probe);
    stage_wait(30000);
    stage_close();
    CHECK(!strcmp(stage_notice(1, &waits)->title, "d") && !waits);
    CHECK(!stage_notice(1, NULL)->line);
    os_notify_cancel(3);
    CHECK(!strcmp(stage_notice(0, &waits)->title, "d") && !waits);
    stage_mute(true);
    CHECK(!os_notify(&(os_notice_t){.title = "e"}));
    stage_mute(false);
    for (int i = 0; i < 8; i++)
        CHECK(os_notify(&(os_notice_t){.title = "w", .at = utc + 100 + i}));
    CHECK(!os_notify(&(os_notice_t){.title = "ninth", .at = utc + 100}));
    os_notify_cancel(0);
    CHECK(!stage_notice(0, NULL));
    os_notify(&(os_notice_t){.title = "f"});
    stage_forget();
    CHECK(!stage_notice(0, NULL));
}

/* An app that hands a file over with a key, twice, and notes what it was opened with. */
static struct {
    const char *file, *id;
    bool unread; /* Leaves the file it was opened with. */
    char opened[OS_PATH_MAX + 1];
    int asked, first, again;
} hand;

static void hand_open(void *app, int64_t now)
{
    (void)app, (void)now;
    hand.opened[0] = 0;
    hand.first = !hand.unread && os_opened(hand.opened, sizeof hand.opened);
    hand.again = !hand.unread && os_opened(hand.opened, sizeof hand.opened);
    CHECK(!os_open_with("/a.EPUB", "reader")); /* Not in a key. */
}

static void no_close(void *app)
{
    (void)app;
}

static int64_t no_draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)s, (void)now;
    return OS_NEVER;
}

static bool hand_key(void *app, const os_key_t *key, int64_t now)
{
    (void)app, (void)now;
    if (key->kind != OS_PRESS)
        return false;
    hand.asked = os_open_with(hand.file, hand.id);
    CHECK(!hand.asked || !os_open_with(hand.file, hand.id));
    CHECK(!os_opened(hand.opened, sizeof hand.opened));
    return true;
}

static const os_app_t handing = {
    .api = SUMIOS_API, .memory = 16, .open = hand_open, .close = no_close, .key = hand_key, .draw = no_draw};

static void test_open_with(void)
{
    const char *id;
    os_opener_t o;
    stage_forget();
    stage_card_in(true);
    stage_file("/a.EPUB", "x");
    stage_file("/b.txt", "x");
    CHECK(!os_opener("epub", 0, &o) && !stage_asked(NULL));
    stage_opener("epub", &(os_opener_t){.id = "reader", .name = "Reader"});
    stage_opener("txt", &(os_opener_t){.id = "reader", .name = "Reader", .state = OS_OPENER_OLD});
    stage_opener("txt", &(os_opener_t){.id = "words", .name = "Words", .state = OS_OPENER_MISSING});
    CHECK(os_opener("TXT", 1, &o) && !strcmp(o.id, "words") && o.state == OS_OPENER_MISSING);
    CHECK(!os_opener("txt", 2, &o) && !os_opener("txt", -1, &o));

    static const char *const bad[][2] = {{"a.epub", "reader"}, {"/none.epub", "reader"}, {"/a.EPUB", "words"},
                                         {"/x/../a.EPUB", "reader"}, {"/b.txt", "nobody"}};
    stage_open(&handing);
    CHECK(!hand.first && !hand.again);
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        hand.file = bad[i][0], hand.id = bad[i][1];
        stage_press('x', 0);
        CHECK(!hand.asked && stage_is_open() && !stage_asked(NULL));
    }
    hand.file = "/a.EPUB", hand.id = "reader";
    stage_press('x', 0);
    CHECK(hand.asked && !stage_is_open());
    const char *path = stage_asked(&id);
    CHECK(path && !strcmp(path, "/a.EPUB") && !strcmp(id, "reader") && !stage_asked(NULL));

    /* The other side: once, and only in the app that opens next. */
    stage_open(&handing);
    stage_opened("/a.EPUB");
    stage_open(&handing);
    CHECK(hand.first && !hand.again && !strcmp(hand.opened, "/a.EPUB"));
    stage_open(&handing);
    CHECK(!hand.first);
    stage_opened("/a.EPUB");
    hand.unread = true;
    stage_open(&handing);
    hand.unread = false;
    stage_open(&handing);
    CHECK(!hand.first);
    stage_opened("/a.EPUB");
    stage_opened(NULL);
    stage_open(&handing);
    CHECK(!hand.first);
    stage_close();
    stage_opener(NULL, NULL);
    CHECK(!os_opener("epub", 0, &o));
    stage_forget();
}

/* --- Two tables of one package --- */

static struct {
    int opens, closes, keys, others;
    os_became_t became;
    bool says, in_draw, drawn;
    const os_app_t *ask; /* For the next key or, with in_draw, the next picture. */
} change;

static void change_ask(void)
{
    if (change.ask)
        change.says = os_become(change.ask);
    change.ask = NULL;
}

static void change_open(void *app, int64_t now)
{
    (void)now;
    uint8_t *own = app;
    CHECK(!own[0] && !own[999]);
    own[0] = own[999] = 1;
    change.became = os_became();
    change.opens++;
    change.drawn = false;
    os_typing(true);
    CHECK(!os_become(stage_app()));
}

static void change_close(void *app)
{
    (void)app;
    change.closes++;
    CHECK(os_became() == change.became && !os_become(stage_app()));
}

static bool change_key(void *app, const os_key_t *key, int64_t now)
{
    (void)app, (void)now;
    ++*(key->kind == OS_PRESS ? &change.keys : &change.others);
    if (!change.in_draw)
        change_ask();
    return key->code == 'x';
}

static int64_t change_draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app;
    CHECK(change.drawn || !((const uint16_t *)s->pixels)[0]); /* Black, as for any app that opens. */
    change.drawn = true;
    gfx_clear(s, 0xFFFF);
    if (change.in_draw)
        change_ask();
    change.in_draw = false;
    return now + 1000000;
}

/* True when the open table is `t`, as the one that `became` says. */
static bool change_is(const os_app_t *t, os_became_t became)
{
    size_t size;
    bool large = t->memory > OS_MEMORY_MAX;
    return stage_app() == t && change.became == became && change.opens == change.closes + 1 &&
           !!os_memory(&size) == large && !!size == large && stage_typing();
}

static void test_become(void)
{
    static const os_app_t small = {SUMIOS_API, 1000, change_open, change_close, change_key, change_draw};
    static const os_app_t large = {SUMIOS_API, OS_LARGE(1000, 64 * 1024), change_open, change_close, change_key,
                                   change_draw};
    static const os_app_t larger = {SUMIOS_API, OS_LARGE(1000, 200 * 1024), change_open, change_close, change_key,
                                    change_draw};
    static const os_app_t old = {SUMIOS_API + 1, 1000, change_open, change_close, change_key, change_draw};
    static const os_app_t holes = {SUMIOS_API, 1000, change_open, NULL, change_key, change_draw};
    static const os_app_t greedy = {SUMIOS_API, OS_MEMORY_MAX + 1, change_open, change_close, change_key, change_draw};

    /* In a key, so at once, and the release of that key is for nobody. In a picture, and that one is
     * shown before the table ends. */
    stage_open(&small);
    CHECK(change_is(&small, OS_BECAME_NOTHING) && !os_become(&large));
    for (int i = 0; i < 25; i++) {
        const os_app_t *to = i % 2 ? &small : &large;
        int others = change.others, keys = change.keys;
        change.ask = to;
        stage_press(OS_KEY_ESC, 0); /* Not used, but the app is not done. */
        CHECK(change.says && change_is(to, OS_BECAME_THIS));
        CHECK(change.keys == keys + 1 && change.others == others);
        stage_press('x', 0);
        CHECK(change.keys == keys + 2 && change.others == others + 1);
    }
    int64_t now = stage_now();
    change.ask = &small;
    change.in_draw = true;
    stage_wait(1000);
    CHECK(change.says && stage_app() == &large && stage_pixels()[0] == 0xFFFF);
    stage_wait(20);
    CHECK(change_is(&small, OS_BECAME_THIS) && stage_now() == now + 1020000 && stage_drawn() == 1);
    /* A key finds the other table there. */
    change.ask = &large;
    change.in_draw = true;
    stage_wait(1000);
    int keys = change.keys;
    CHECK(stage_app() == &small);
    stage_press('x', 0);
    CHECK(change_is(&large, OS_BECAME_THIS) && change.keys == keys + 1);

    /* No room: back, and it knows. Between two large tables there is none for the first either. */
    change.ask = &small;
    stage_press('x', 0);
    stage_room(STAGE_NO_ROOM);
    change.ask = &large;
    stage_press('x', 0);
    CHECK(change.says && change_is(&small, OS_BECAME_BACK));
    stage_room(STAGE_ROOM);
    change.ask = &large;
    stage_press('x', 0);
    CHECK(change_is(&large, OS_BECAME_THIS));
    stage_room(STAGE_NO_ROOM);
    change.ask = &larger;
    stage_press('x', 0);
    CHECK(change.says && !stage_is_open() && change.opens == change.closes);

    /* The Portal: refused, and nothing happened. An ordinary table does not mind. */
    stage_room(STAGE_PORTAL);
    stage_open(&small);
    change.ask = &large;
    stage_press('x', 0);
    CHECK(!change.says && change_is(&small, OS_BECAME_NOTHING));
    change.ask = &small;
    stage_press('x', 0);
    CHECK(change.says && change_is(&small, OS_BECAME_THIS));
    stage_room(STAGE_ROOM);

    /* What is no table of the package. */
    _Alignas(os_app_t) char odd[sizeof small + 1];
    memcpy(odd + 1, &small, sizeof small);
    const os_app_t *bad[] = {&old, &holes, &greedy, (const os_app_t *)(const void *)(odd + 1)};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        change.ask = bad[i];
        stage_press('x', 0);
        CHECK(!change.says && change_is(&small, OS_BECAME_THIS));
    }

    /* Closed between the two, and opened as always after that. */
    change.ask = &large;
    change.in_draw = true;
    stage_wait(1000);
    CHECK(change.says && stage_app() == &small);
    stage_close();
    CHECK(!stage_is_open() && change.opens == change.closes);
    stage_open(&large);
    CHECK(change_is(&large, OS_BECAME_NOTHING));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

/* A table in the memory of the app, and a second wish. */
static void no_open(void *app, int64_t now)
{
    (void)app, (void)now;
}

static bool twice_key(void *app, const os_key_t *key, int64_t now)
{
    (void)key, (void)now;
    os_app_t *own = app;
    *own = *stage_app();
    CHECK(!os_become(own) && !os_become(NULL));
    CHECK(os_become(stage_app()) && !os_become(stage_app()));
    return true;
}

/* --- What one table keeps for the other --- */

static struct {
    os_file_t *scratch, *named;
    char text[OS_KEPT_MAX];
    size_t size, got;
    const os_app_t *ask;
    bool says;
} keep;

static void keep_open(void *app, int64_t now)
{
    (void)app, (void)now;
    memset(keep.text, 0, sizeof keep.text);
    CHECK(!keep.size || (!os_kept(keep.text, keep.size - 1) && !os_kept(NULL, sizeof keep.text)));
    keep.got = os_kept(keep.text, sizeof keep.text);
    CHECK(!os_kept(keep.text, sizeof keep.text)); /* Once. */
}

static bool keep_key(void *app, const os_key_t *key, int64_t now)
{
    (void)app, (void)key, (void)now;
    static const char bytes[OS_KEPT_MAX + 1] = "session=1";
    keep.says = os_become_with(keep.ask, bytes, keep.size);
    CHECK(!os_kept(keep.text, sizeof keep.text)); /* It is for the next table. */
    return true;
}

static void test_become_with(void)
{
    static const os_app_t small = {SUMIOS_API, 1000, keep_open, no_close, keep_key, change_draw};
    static const os_app_t large = {SUMIOS_API, OS_LARGE(1000, 64 * 1024), keep_open, no_close, keep_key, change_draw};
    char is[6];
    stage_open(&small);
    CHECK(!keep.got && !os_become_with(&large, "x", 1));
    keep.scratch = os_open("", OS_TEMP);
    keep.named = os_open("/half.txt", OS_WRITE);
    CHECK(keep.scratch && keep.named && os_write(keep.scratch, "a page", 6) && os_write(keep.named, "x", 1));
    for (int i = 0; i < 6; i++) {
        keep.ask = i % 2 ? &small : &large;
        keep.size = i < 5 ? 10 : OS_KEPT_MAX;
        stage_press('x', 0);
        CHECK(keep.says && stage_app() == keep.ask && keep.got == keep.size && !strcmp(keep.text, "session=1"));
        CHECK(os_seek(keep.scratch, 0) && os_read(keep.scratch, is, 6) == 6 && !memcmp(is, "a page", 6));
        CHECK(!*stage_file_text("/half.txt")); /* It was not finished. */
    }
    /* Too much, or nothing: refused, and the table stays. */
    for (int i = 0; i < 2; i++) {
        keep.ask = &large;
        keep.size = i ? OS_KEPT_MAX + 1 : 0;
        stage_press('x', 0);
        CHECK(!keep.says && stage_app() == &small);
    }
    /* No room: the table that asked gets its own bytes, and its file is there. */
    keep.size = 10;
    stage_room(STAGE_NO_ROOM);
    stage_press('x', 0);
    CHECK(keep.says && stage_app() == &small && os_became() == OS_BECAME_BACK && keep.got == 10);
    CHECK(os_seek(keep.scratch, 0) && os_read(keep.scratch, is, 6) == 6);
    stage_room(STAGE_ROOM);
    stage_close();
    keep.size = 0;
    stage_open(&small);
    CHECK(!keep.got);
    for (int i = 0; i < 4; i++)
        CHECK(os_open("", OS_TEMP)); /* All four places are free. */
    stage_close();
}

static void test_become_twice(void)
{
    static const os_app_t t = {SUMIOS_API, 1000, no_open, no_close, twice_key, change_draw};
    stage_open(&t);
    stage_press('x', 0);
    CHECK(stage_app() == &t && os_became() == OS_BECAME_THIS);
    stage_close();
}

int main(void)
{
    test_http();
    test_http_cookies();
    test_exports();
    test_chat();
    test_notes();
    test_reserved();
    test_sushi();
    test_card();
    test_writers();
    test_folder_as_file();
    test_weather();
    test_large();
    test_flash();
    test_life();
    test_language();
    test_values();
    test_zone();
    test_notices();
    test_open_with();
    test_become();
    test_become_with();
    test_become_twice();
    TEST_END();
}
