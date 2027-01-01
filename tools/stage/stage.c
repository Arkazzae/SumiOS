#include "stage/stage.h"
#include "../../components/system/include/system/steps.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/picture.h"
#include "gfx/assets.h"
#include "stage/internal.h"

#include "../../sdk/large.h"

enum {
    REFRESH = 16812, /* Microseconds between two pictures on the panel. */
    REPEAT_AFTER = 350 * 1000,
    REPEAT_EVERY = 90 * 1000,
    VALUE_MAX = 1024,
};

static os_forecast_t forecast;
static os_weather_state_t weather_state;

void stage_weather(const os_forecast_t *f, os_weather_state_t state)
{
    forecast = f ? *f : (os_forecast_t){0};
    weather_state = state;
}

bool os_weather_request(const os_place_t *place)
{
    if (!place || weather_state == OS_WEATHER_LOADING)
        return false;
    weather_state = OS_WEATHER_OFFLINE;
    return true;
}

os_weather_state_t os_weather_read(os_forecast_t *out)
{
    if (out)
        *out = forecast;
    return weather_state;
}

static uint16_t artwork[OS_ALBUM_SIZE * OS_ALBUM_SIZE];
static char album_title[OS_SAYS_MAX + 1];
static int album_track;

void stage_album(int track, const char *says, const uint16_t *pixels)
{
    album_track = track;
    snprintf(album_title, sizeof album_title, "%s", says && pixels ? says : "");
    if (pixels)
        memcpy(artwork, pixels, sizeof artwork);
}

bool os_play_album(const os_playing_t *expected, uint16_t *out)
{
    os_playing_t p;
    if (!expected) {
        stage_album(0, NULL, NULL);
        return false;
    }
    if (!*album_title || !os_playing(&p) || !p.live || p.state != OS_PLAYING ||
        p.track != album_track || expected->track != album_track ||
        strcmp(p.says, album_title) || strcmp(expected->says, album_title))
        return false;
    if (out)
        memcpy(out, artwork, sizeof artwork);
    return true;
}

void stage_require(bool ok, const char *why)
{
    if (ok)
        return;
    printf("%s: %s\n", APP_FOLDER, why);
    exit(EXIT_FAILURE);
}

/* --- The app and its time --- */

static const char *app_id;

void stage_id(const char *id)
{
    app_id = id;
}

bool stage_is(const char *id)
{
    const char *folder = strrchr(APP_FOLDER, '/');
    return !strcmp(app_id ? app_id : folder ? folder + 1 : APP_FOLDER, id);
}

static const os_app_t *app, *package; /* The open table, and the one that stage_open was given. */
static void *memory, *block; /* The block of a large app, NULL in any other. */
static uint32_t block_size;
static uint16_t *pixels;
static gfx_surface_t screen;
static int64_t now = 5000000, drawn_at, next_at;
static unsigned drawn, tone, tone_ms, changes;
static bool typing, in_key, in_draw;
static bool stale; /* A key that is down since before a change is not for the new table. */
static const os_app_t *wanted; /* The table that the open one has asked for with os_become. */
static os_became_t became;
static char kept[OS_KEPT_MAX]; /* What the table before has kept for the open one. */
static size_t kept_size;
static stage_room_t room;
static steps_t walker;
static void sample_steps(void);

bool os_steps(int action, os_steps_t *out)
{
    if (!app || !stage_is("pedometer") || !out || !steps_change(&walker, action))
        return false;
    steps_day(&walker, now);
    *out = steps_status(&walker);
    return true;
}

static void start(const os_app_t *which)
{
    os_asks_t asks;
    os_asks(which->memory, &asks);
    stale = became != OS_BECAME_NOTHING;
    app = which;
    memory = calloc(1, asks.state);
    if (asks.block) {
        block = calloc(1, block_size = asks.block);
        stage_require(block, "no memory");
        stage_play_forget(); /* The device needs the player's memory for the block. */
    }
    pixels = aligned_alloc(16, GFX_W * GFX_ROWS * sizeof *pixels);
    stage_require(memory && pixels, "no memory");
    memset(pixels, 0, GFX_W * GFX_ROWS * sizeof *pixels);
    gfx_surface_init(&screen, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    typing = false;
    drawn = 0;
    app->open(memory, now);
}

static void forget_kept(void)
{
    memset(kept, 0, sizeof kept);
    kept_size = 0;
}

static void end(void)
{
    app->close(memory);
    if (wanted && kept_size)
        stage_card_release_named();
    else
        stage_card_release();
    os_cancel();
    os_notes(NULL, 0, OS_SINE);
    os_voice(OS_VOICE_OFF);
    os_hid(OS_HID_OFF);
    os_chat_select(OS_CHAT_CUSTOM);
    stage_flash_end();
    free(memory);
    free(block);
    free(pixels);
    memory = block = pixels = NULL;
    block_size = 0;
    app = wanted = NULL;
}

/* A device waits up to a second for the memory of a large table. Here it is there at once, or not. */
static bool gets(const os_app_t *which)
{
    os_asks_t asks;
    os_asks(which->memory, &asks);
    return !asks.block || room == STAGE_ROOM;
}

static void change(void)
{
    const os_app_t *to = wanted, *from = app;
    end();
    became = OS_BECAME_THIS;
    if (!gets(to)) {
        became = OS_BECAME_BACK;
        to = from;
    }
    if (gets(to))
        start(to);
    else {
        stage_card_release(); /* What stayed open for it. */
        forget_kept();
        stage_handed_end(); /* Neither of them has room, and the app is closed. */
    }
}

/* The next picture. A table that asked for another one while it drew the last has shown that one. */
static void draw(void)
{
    if (wanted)
        change();
    if (!app)
        return;
    if (now < drawn_at + REFRESH)
        now = drawn_at + REFRESH;
    sample_steps();
    gfx_surface_clip(&screen, NULL);
    in_draw = true;
    next_at = app->draw(memory, &screen, now);
    in_draw = false;
    stage_require(next_at >= now, "draw() asked for a time in the past");
    if (wanted)
        next_at = now;
    drawn_at = now;
    drawn++;
}

void stage_open(const os_app_t *which)
{
    os_asks_t asks;
    stage_close();
    stage_require(which->api == SUMIOS_API, "built for another interface");
    stage_require(os_asks(which->memory, &asks), "asks for too much memory");
    package = which;
    became = OS_BECAME_NOTHING;
    stage_handed_start();
    start(which);
    draw();
}

void stage_close(void)
{
    if (!app)
        return;
    wanted = NULL;
    end();
    forget_kept();
    stage_handed_end();
}

void stage_room(stage_room_t is)
{
    room = is;
}

/* A device looks for the table among the constants of the package. Here the memory that the app got is
 * where it must not be. */
static bool constant(const os_app_t *which)
{
    os_asks_t asks;
    uintptr_t at = (uintptr_t)which, state = (uintptr_t)memory, all = (uintptr_t)block;
    os_asks(app->memory, &asks);
    return at % _Alignof(os_app_t) == 0 && at - state >= asks.state && (!block || at - all >= block_size);
}

bool os_become(const os_app_t *next)
{
    os_asks_t asks;
    if ((!in_key && !in_draw) || wanted || !next || !constant(next) || next->api != SUMIOS_API ||
        !os_asks(next->memory, &asks) || !next->open || !next->close || !next->key || !next->draw ||
        (asks.block && room == STAGE_PORTAL))
        return false;
    wanted = next;
    forget_kept();
    return true;
}

bool os_become_with(const os_app_t *next, const void *data, size_t size)
{
    if (!data || !size || size > sizeof kept || !os_become(next))
        return false;
    memcpy(kept, data, size);
    kept_size = size;
    return true;
}

size_t os_kept(void *out, size_t space)
{
    size_t size = app && !wanted && out && kept_size <= space ? kept_size : 0;
    if (size) {
        memcpy(out, kept, size);
        forget_kept();
    }
    return size;
}

os_became_t os_became(void)
{
    return became;
}

bool os_frame_bgr555(unsigned y, const uint16_t *line)
{
    (void)y;
    (void)line;
    return false;
}

bool os_frame_ready(void)
{
    return true;
}

void os_frame_acquire(void)
{
    /* Frame presentation is synchronous on the host. */
}

void *os_memory(size_t *size)
{
    if (size)
        *size = block_size;
    return block;
}

bool stage_large(void)
{
    return block;
}

bool stage_is_open(void)
{
    return app;
}

void *stage_state(void)
{
    return memory;
}

const os_app_t *stage_app(void)
{
    return app;
}

const os_app_t *stage_package(void)
{
    return app ? package : NULL;
}

int64_t stage_run(int64_t until)
{
    int64_t at = OS_NEVER;
    while (app && next_at != OS_NEVER) {
        at = next_at > drawn_at + REFRESH ? next_at : drawn_at + REFRESH;
        if (at > until)
            break;
        now = at > now ? at : now;
        draw();
        at = OS_NEVER;
    }
    now = until > now ? until : now;
    sample_steps();
    return at;
}

int64_t stage_now(void)
{
    return now;
}

void stage_wait(int ms)
{
    stage_run(now + (int64_t)ms * 1000);
}

bool stage_in_key(void)
{
    return in_key;
}

void stage_key(unsigned code, unsigned held, os_key_kind_t kind)
{
    if (wanted)
        draw(); /* The other table gets the key. */
    stale = stale && kind != OS_PRESS;
    if (!app || stale)
        return;
    if (typing && code >= OS_KEY_UP)
        held |= OS_FN;
    if ((code > 0x400 && code < 0x452) || code == 0x2116)
        held |= OS_CYRILLIC;
    os_key_t event = {(uint16_t)code, (uint8_t)held, kind};
    in_key = true;
    bool used = app->key(memory, &event, now);
    in_key = false;
    if (stage_hands() || (!used && !wanted && code == OS_KEY_ESC && kind == OS_PRESS))
        stage_close();
    else
        draw();
}

void stage_press(unsigned code, unsigned held)
{
    stage_key(code, held, OS_PRESS);
    stage_key(code, held, OS_RELEASE);
}

void stage_hold(unsigned code, int ms)
{
    int64_t start = now, end = now + (int64_t)ms * 1000, at = start + REPEAT_AFTER;
    stage_key(code, 0, OS_PRESS);
    for (; at <= end; at += REPEAT_EVERY) {
        if (at > now)
            stage_wait((int)((at - now) / 1000));
        stage_key(code, 0, OS_REPEAT);
    }
    if (end > now)
        stage_wait((int)((end - now) / 1000));
    stage_key(code, 0, OS_RELEASE);
}

void stage_type(const char *text)
{
    static const char accents[] = "ąćęłńóśźżĄĆĘŁŃÓŚŹŻ";
    const char *end = text + strlen(text);
    for (uint32_t c; (c = gfx_utf8(&text, end));) {
        unsigned held = c >= 'A' && c <= 'Z' ? OS_SHIFT : 0;
        stage_require(typing || c > 127 || !strchr(";,./`:<>?~", (int)c),
                      "these keys are arrows until os_typing(true)");
        if ((c >= 0x410 && c <= 0x44f) || c == 0x401 || c == 0x451 || c == 0x2116) {
            if (c <= 0x42f || c == 0x2116)
                held |= OS_SHIFT;
            if (c == 0x401 || c == 0x451)
                held |= OS_FN;
        } else if (c >= 127) {
            const char *a = accents;
            int place = 0;
            for (uint32_t k; (k = gfx_utf8(&a, accents + sizeof accents - 1)) && k != c;)
                place++;
            stage_require(place < 18, "there is no key for this character");
            held = OS_ALT | (place < 9 ? 0 : OS_SHIFT);
        }
        stage_press(c == '\n' ? OS_KEY_ENTER : c, held);
    }
}

bool stage_picture(const char *name)
{
    char path[256];
    stage_require(app, "a picture needs an open app");
    snprintf(path, sizeof path, "%s/pictures/%s.png", APP_FOLDER, name);
    return picture_same(path, pixels, GFX_W, GFX_H);
}

const uint16_t *stage_pixels(void)
{
    return app ? pixels : NULL;
}

unsigned stage_drawn(void)
{
    return drawn;
}

void os_typing(bool on)
{
    typing = on;
}

bool stage_typing(void)
{
    return typing;
}

/* --- Text, time, sound, sensor --- */

const gfx_font_t *os_font(os_font_t font)
{
    static const gfx_font_t *const fonts[] = {
        &gfx_font_inter_12_500, &gfx_font_inter_12_600, &gfx_font_inter_14_500,
        &gfx_font_inter_14_600, &gfx_font_inter_15_500, &gfx_font_inter_15_600,
        &gfx_font_inter_17_600, &gfx_font_inter_19_700, &gfx_font_mono_13,
    };
    stage_require((unsigned)font < sizeof fonts / sizeof *fonts, "there is no such font");
    return fonts[font];
}

static os_time_t clock_time = {2026, 12, 17, 3, 14, 5, 0, 60};
static bool clock_known = true;
static int64_t clock_at = 5000000;

void stage_time(const os_time_t *time)
{
    clock_known = time;
    clock_at = now;
    if (time)
        clock_time = *time;
}

static int month_days(int year, int month)
{
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (year % 4 == 0 && year % 100) || year % 400 == 0;
    return days[month - 1] + (month == 2 && leap);
}

bool os_time(os_time_t *out)
{
    if (!clock_known)
        return false;
    *out = clock_time;
    int64_t s = clock_time.hour * 3600 + clock_time.minute * 60 + clock_time.second;
    s += (now - clock_at) / 1000000;
    for (; s >= 86400; s -= 86400) {
        out->weekday = (uint8_t)((out->weekday + 1) % 7);
        if (++out->day <= month_days(out->year, out->month))
            continue;
        out->day = 1;
        if (++out->month > 12) {
            out->month = 1;
            out->year++;
        }
    }
    out->hour = (uint8_t)(s / 3600);
    out->minute = (uint8_t)(s / 60 % 60);
    out->second = (uint8_t)(s % 60);
    return true;
}

static char language[3] = "en";

void stage_language(const char *code)
{
    stage_require(!app, "the language changes only while no app is open");
    stage_require(strlen(code) == 2, "a language is a code of two letters");
    memcpy(language, code, sizeof language);
}

const char *os_language(void)
{
    return language;
}

/* Warsaw's summer time, from the zone the clock was given, so that the two agree now. */
int os_zone_offset(int64_t utc)
{
    enum { WARSAW = 0 };
    os_time_t t;
    if (!os_time(&t))
        return os_city_offset(WARSAW, utc);
    int64_t utc_now = (int64_t)stage_seconds() - t.zone * 60;
    return t.zone + os_city_offset(WARSAW, utc) - os_city_offset(WARSAW, utc_now);
}

uint32_t stage_seconds(void)
{
    os_time_t t;
    if (!os_time(&t))
        return 0;
    int days = t.day - 1;
    for (int y = 1970; y < t.year; y++)
        days += month_days(y, 2) + 337;
    for (int m = 1; m < t.month; m++)
        days += month_days(t.year, m);
    return (uint32_t)days * 86400 + t.hour * 3600u + t.minute * 60u + t.second;
}

void os_tone(unsigned hz, unsigned ms)
{
    tone = hz;
    tone_ms = ms;
}

unsigned stage_tone(void)
{
    unsigned hz = tone;
    tone = 0;
    return hz;
}

unsigned stage_tone_ms(void)
{
    return tone_ms;
}

static os_tilt_t tilt = {0, 0, 1000};
static bool tilt_known = true;

static void sample_steps(void)
{
    if (steps_running(&walker, app && stage_is("pedometer")))
        steps_sample(&walker, tilt_known ? &tilt : NULL, now);
}

void stage_tilt(const os_tilt_t *to)
{
    tilt_known = to;
    if (to)
        tilt = *to;
}

bool os_tilt(os_tilt_t *out)
{
    if (tilt_known)
        *out = tilt;
    return tilt_known;
}

static uint32_t seed = 1;

void stage_random(uint32_t to)
{
    seed = to ? to : 1;
    stage_entropy(to);
}

uint32_t os_random(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

/* --- Saved values and the card on the home screen --- */

static struct value {
    char name[16];
    uint8_t data[VALUE_MAX];
    size_t size;
} values[32];

/* The saved value `name`, or an empty place for it. NULL when there is none and no place. */
static struct value *value(const char *name)
{
    size_t n = strlen(name);
    stage_require(n && n < sizeof values->name, "a value needs a name of 1 to 15 characters");
    struct value *empty = NULL;
    for (size_t i = 0; i < sizeof values / sizeof *values; i++) {
        if (values[i].size && !strcmp(values[i].name, name))
            return &values[i];
        if (!values[i].size && !empty)
            empty = &values[i];
    }
    if (empty)
        strcpy(empty->name, name);
    return empty;
}

static bool full;

void stage_values_full(bool is)
{
    full = is;
}

bool os_save(const char *name, const void *data, size_t size)
{
    stage_require(size <= VALUE_MAX, "a value has at most 1024 bytes");
    struct value *v = value(name);
    stage_require(v, "too many saved values");
    if (full)
        return false;
    memcpy(v->data, data, size);
    v->size = size;
    changes++;
    return true;
}

void os_forget(const char *name)
{
    struct value *v = value(name);
    if (v)
        v->size = 0;
    changes++;
}

size_t os_load(const char *name, void *data, size_t size)
{
    const struct value *v = value(name);
    if (!v)
        return 0;
    memcpy(data, v->data, v->size < size ? v->size : size);
    return v->size;
}

static os_card_t home_card;
static char card_text[3][128];
static bool has_card;

static const char *keep(char *to, const char *text)
{
    if (!text)
        return NULL;
    snprintf(to, sizeof card_text[0], "%s", text);
    return to;
}

void os_card(const os_card_t *card)
{
    has_card = card;
    if (!card)
        return;
    stage_require(card->title && card->line, "a card needs two lines of text");
    home_card = *card;
    home_card.title = keep(card_text[0], card->title);
    home_card.line = keep(card_text[1], card->line);
    home_card.alert = keep(card_text[2], card->alert);
}

void *stage_values(size_t *size)
{
    *size = sizeof values;
    return values;
}

void stage_changed(void)
{
    changes++;
}

unsigned stage_changes(void)
{
    return changes;
}

const os_card_t *stage_home_card(void)
{
    return has_card ? &home_card : NULL;
}

static unsigned selected = OS_CHAT_CUSTOM;
static bool overridden[OS_CHAT_PROFILES];
static os_chat_settings_t fixtures[OS_CHAT_PROFILES];

void stage_chat_profile(unsigned profile, const char *url, const char *model, bool key)
{
    stage_require(profile < OS_CHAT_PROFILES, "chat profile");
    overridden[profile] = true;
    os_chat_settings_t *s = &fixtures[profile];
    snprintf(s->url, sizeof s->url, "%s", url ? url : "");
    snprintf(s->model, sizeof s->model, "%s", model ? model : "");
    s->key = key;
}

bool os_chat_select(unsigned profile)
{
    if (!stage_is("chat"))
        return false;
    os_chat_cancel();
    selected = profile;
    return profile < OS_CHAT_PROFILES;
}

static char answer[OS_CHAT_REPLY], sent_text[OS_CHAT_CONTEXT + OS_CHAT_MESSAGES];
static os_chat_message_t sent[OS_CHAT_MESSAGES];
static unsigned sent_count;
static os_chat_state_t response = OS_CHAT_CONFIG, chat_state;

void stage_forget(void)
{
    walker = (steps_t){0};
    memset(values, 0, sizeof values);
    has_card = false;
    stage_notices_forget();
    stage_album(0, NULL, NULL);
    stage_play_forget();
    stage_vpn(NULL);
    os_chat_cancel();
    stage_chat(NULL, OS_CHAT_CONFIG);
    sent_count = 0;
    selected = OS_CHAT_CUSTOM;
    memset(overridden, 0, sizeof overridden);
}

void stage_chat(const char *text, os_chat_state_t state)
{
    snprintf(answer, sizeof answer, "%s", text ? text : "");
    response = state;
}

unsigned stage_chat_sent(os_chat_message_t *out)
{
    if (out)
        memcpy(out, sent, sent_count * sizeof *sent);
    return sent_count;
}

bool os_chat_settings(os_chat_settings_t *out)
{
    if (!stage_is("chat"))
        return false;
    *out = (os_chat_settings_t){0};
    if (selected >= OS_CHAT_PROFILES || response == OS_CHAT_CONFIG)
        return false;
    if (overridden[selected]) {
        *out = fixtures[selected];
        return out->url[0] != 0;
    }
    *out = (os_chat_settings_t){"https://example.test/v1/chat/completions", "demo", true};
    return true;
}

os_chat_state_t os_chat_send(const os_chat_message_t *messages, unsigned count)
{
    if (!stage_is("chat"))
        return OS_CHAT_FAILED;
    if (chat_state == OS_CHAT_LOADING)
        return OS_CHAT_BUSY;
    os_chat_settings_t settings;
    if (!os_chat_settings(&settings))
        return OS_CHAT_CONFIG;
    if (!messages || !count || count > OS_CHAT_MESSAGES)
        return OS_CHAT_LIMIT;
    size_t total = 0;
    for (unsigned i = 0; i < count; ++i)
        if (!messages[i].text || !*messages[i].text ||
            (total += strlen(messages[i].text)) > OS_CHAT_CONTEXT)
            return OS_CHAT_LIMIT;
    char *at = sent_text;
    for (unsigned i = 0; i < count; ++i) {
        strcpy(at, messages[i].text);
        sent[i] = (os_chat_message_t){messages[i].assistant, at};
        at += strlen(at) + 1;
    }
    sent_count = count;
    chat_state = OS_CHAT_LOADING;
    return chat_state;
}

os_chat_state_t os_chat_read(char *out, unsigned capacity)
{
    if (!stage_is("chat"))
        return OS_CHAT_IDLE;
    if (chat_state == OS_CHAT_LOADING)
        chat_state = response;
    if (out && capacity)
        snprintf(out, capacity, "%s", chat_state == OS_CHAT_IDLE ? "" : answer);
    return chat_state;
}

void os_chat_cancel(void)
{
    chat_state = OS_CHAT_IDLE;
}
