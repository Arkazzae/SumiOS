/* The network calls of the SDK in a build without the service layer
 * (no S3_SERVICES): the host preview, the scripted QEMU tour and the
 * sessions whose RAM leaves no room for the network. Every app that links
 * a network call still opens and draws, and each call reports what such a
 * build is: offline. Nothing is kept but a state word each. */
#include "sumios/chat.h"
#include "sumios/connect.h"
#include "sumios/http.h"
#include "sumios/weather.h"
#include "settings.h"
#include "../arena.h"
#include "../account.h"
#include "../consent.h"
#include <string.h>

int os_request(const char *action, const void *input, size_t length, size_t limit)
{
    (void)action;
    (void)input;
    (void)length;
    (void)limit;
    return OS_OFFLINE;
}

int os_response(void *out, size_t capacity)
{
    (void)out;
    (void)capacity;
    return OS_FAILED_REQUEST;
}

void os_cancel(void) {}

int os_http(const os_http_t *request)
{
    (void)request;
    return OS_OFFLINE;
}

int os_http_stream(const os_http_t *request, size_t max_bytes)
{
    (void)max_bytes;
    return os_http(request);
}

int os_http_read(void *out, size_t capacity, os_http_meta_t *meta)
{
    (void)out;
    (void)capacity;
    (void)meta;
    return OS_FAILED_REQUEST;
}

bool os_account(const char *field, char *out, size_t capacity)
{
    (void)field;
    if (out && capacity)
        out[0] = 0;
    return false;
}

#ifndef HOST /* The preview draws the page, see tests/consent_preview.h. */
/* An app that can ask nothing starts without a question. */
bool s3_consent_due(const os_app_t *app, const os_package_t *package, bool *official, int64_t now)
{
    (void)app;
    (void)package;
    (void)now;
    *official = false;
    return false;
}

bool s3_consent_listed(void)
{
    return false;
}

bool s3_consent_list(desktop_t *d)
{
    (void)d;
    return false;
}

bool s3_consent_render(const desktop_t *d)
{
    (void)d;
    return false;
}

void s3_consent_draw(gfx_surface_t *s)
{
    (void)s;
}

bool s3_consent_key(desktop_t *d, const os_key_t *event)
{
    (void)d;
    (void)event;
    return false;
}

/* The arena needs these services to let go of it (arena.c). A large app does
 * not open without them. */
s3_arena_t s3_arena_take(uint32_t now, size_t state)
{
    (void)now;
    (void)state;
    return S3_ARENA_REFUSED;
}

void s3_arena_give(void) {}

void *s3_arena(size_t *size)
{
    *size = 0;
    return NULL;
}

void *s3_arena_state(void)
{
    return NULL;
}
#endif

/* The Portal's list of accounts is empty in such a build. */
int settings_apps(uint8_t *memory, size_t room, size_t at)
{
    static const char none[] = "{\"apps\":[]}";
    if (at > room || room - at < sizeof none)
        return OS_TOO_LARGE;
    memcpy(memory + at, none, sizeof none);
    return sizeof none - 1;
}

int settings_call(uint8_t *memory, size_t room, size_t size, size_t at, bool *json)
{
    (void)memory;
    (void)room;
    (void)size;
    (void)at;
    *json = false;
    return OS_DENIED;
}

bool settings_account(const char *id, uint8_t *memory)
{
    (void)id;
    (void)memory;
    return false;
}

bool settings_files(const char *id, const os_package_t *package)
{
    (void)id;
    (void)package;
    return false;
}

bool settings_left(const char *id)
{
    (void)id;
    return false;
}

bool settings_forget(const char *id, const os_package_t *package)
{
    (void)id;
    (void)package;
    return true;
}

void settings_gone(const char *id)
{
    (void)id;
}

#ifndef HOST /* The preview has a stand-in, see tests/account_preview.h. */
/* No service, no account. */
bool s3_account_listed(void)
{
    return false;
}

bool s3_account_list(desktop_t *d)
{
    (void)d;
    return false;
}

void s3_account_first(desktop_t *d, const os_package_t *package)
{
    (void)d;
    (void)package;
}

void s3_account_render(const desktop_t *d)
{
    (void)d;
}

bool s3_account_key(desktop_t *d, const os_key_t *event)
{
    (void)d;
    (void)event;
    return false;
}

unsigned s3_account_typing(void)
{
    return 0;
}

int s3_account_over(desktop_t *d, const os_key_t *event)
{
    (void)d;
    (void)event;
    return S3_ACCOUNT_PASS;
}

bool s3_account_asked(desktop_t *d)
{
    (void)d;
    return false;
}

void s3_account_cover(gfx_surface_t *s)
{
    (void)s;
}
#endif

static os_weather_state_t weather = OS_WEATHER_IDLE;

/* As the release checks a place before it asks for anything. */
bool os_weather_request(const os_place_t *place)
{
    if (!place || !memchr(place->name, 0, sizeof place->name) || !place->name[0] ||
        place->latitude < -90000 || place->latitude > 90000 || place->longitude < -180000 ||
        place->longitude > 180000)
        return false;
    weather = OS_WEATHER_OFFLINE;
    return true;
}

os_weather_state_t os_weather_read(os_forecast_t *out)
{
    if (out)
        memset(out, 0, sizeof *out);
    return weather;
}

static os_chat_state_t chat = OS_CHAT_IDLE;

bool os_chat_settings(os_chat_settings_t *out)
{
    if (out)
        memset(out, 0, sizeof *out);
    return false;
}

bool os_chat_select(unsigned profile)
{
    chat = OS_CHAT_IDLE;
    return profile < OS_CHAT_PROFILES;
}

os_chat_state_t os_chat_send(const os_chat_message_t *messages, unsigned count)
{
    (void)messages;
    (void)count;
    chat = OS_CHAT_OFFLINE;
    return chat;
}

os_chat_state_t os_chat_read(char *out, unsigned capacity)
{
    if (out && capacity)
        out[0] = 0;
    return chat;
}

void os_chat_cancel(void)
{
    chat = OS_CHAT_IDLE;
}
