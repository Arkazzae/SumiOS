#include "system/settings.h"

#include <stddef.h>
#include <string.h>

#include "sumios/system.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "shell/cities.h"

#define STILL_US (1000 * 1000)

static const char TAG[] = "settings", PARTITION[] = "settings";

/* The one-byte settings, by their names in the store, with their allowed ranges. */
static const struct {
    char name[11];
    uint8_t lo, hi;
    uint8_t offset;
} BYTES[] = {
    {"brightness", 1, 10, offsetof(settings_t, brightness)},
    {"volume", 0, 10, offsetof(settings_t, volume)},
    {"screen_off", 0, 4, offsetof(settings_t, screen_off)},
    {"city", 0, 255, offsetof(settings_t, city)},
    {"clock_24", 0, 1, offsetof(settings_t, clock_24)},
    {"automatic", 0, 1, offsetof(settings_t, automatic)},
    {"done", 0, 1, offsetof(settings_t, done)},
    {"wifi", 0, 1, offsetof(settings_t, wifi)},
    {"bluetooth", 0, 1, offsetof(settings_t, bluetooth)},
    {"face", 0, SHELL_LOOKS - 1, offsetof(settings_t, face)},
    {"icon_style", 0, SHELL_ICON_STYLES - 1, offsetof(settings_t, icon_style)},
    {"always_on", 0, 1, offsetof(settings_t, always_on)},
};

enum { CITY = 3, DONE = 6 };

static nvs_handle_t store;
static bool ready, marked; /* The flag of the first start is stored. */
static settings_t stored, pending;
static int64_t due = INT64_MAX;

static bool is_language(const char *code)
{
    return code[0] >= 'a' && code[0] <= 'z' && code[1] >= 'a' && code[1] <= 'z' && !code[2];
}

static uint8_t *byte(settings_t *s, int i)
{
    return (uint8_t *)s + BYTES[i].offset;
}

void settings_load(settings_t *s)
{
    *s = (settings_t){.language = "en",
                      .brightness = 7,
                      .volume = 5,
                      .screen_off = 1,
                      .clock_24 = true,
                      .automatic = true,
                      .wifi = true,
                      .bluetooth = true};
    /* Whatever is wrong with the contents, starting again with defaults is better than nothing. */
    esp_err_t err = nvs_flash_init_partition(PARTITION);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "erasing the settings: %s", esp_err_to_name(err));
        nvs_flash_erase_partition(PARTITION);
        err = nvs_flash_init_partition(PARTITION);
    }
    ready = err == ESP_OK &&
            nvs_open_from_partition(PARTITION, "system", NVS_READWRITE, &store) == ESP_OK;
    bool found = false;
    if (ready) {
        for (int i = 0; i < (int)(sizeof BYTES / sizeof *BYTES); i++) {
            uint8_t v;
            if (nvs_get_u8(store, BYTES[i].name, &v) != ESP_OK)
                continue;
            found = true;
            if (v >= BYTES[i].lo && v <= BYTES[i].hi && (i != CITY || city_name(NULL, v)))
                *byte(s, i) = v;
        }
        char language[sizeof s->language];
        size_t size = sizeof language;
        if (nvs_get_str(store, "language", language, &size) == ESP_OK) {
            found = true;
            if (is_language(language))
                memcpy(s->language, language, sizeof language);
        }
        marked = nvs_get_u8(store, "done", &(uint8_t){0}) == ESP_OK;
    }
    /* Settings stored without the flag come from before the first start, by someone who knew the
     * device already. */
    if (!marked)
        s->done = found;
    stored = pending = *s;
}

void settings_save(const settings_t *s, int64_t now)
{
    pending = *s;
    due = now + STILL_US;
}

int64_t settings_flush(int64_t now)
{
    if (now < due)
        return due;
    due = INT64_MAX;
    if (!ready)
        return due;
    /* The flag goes first: a setting stored without it would make a device in its first start look
     * like one from before. */
    if (!marked || pending.done != stored.done)
        nvs_set_u8(store, "done", pending.done);
    for (int i = 0; i < (int)(sizeof BYTES / sizeof *BYTES); i++)
        if (i != DONE && *byte(&pending, i) != *byte(&stored, i))
            nvs_set_u8(store, BYTES[i].name, *byte(&pending, i));
    if (strcmp(pending.language, stored.language))
        nvs_set_str(store, "language", pending.language);
    if (nvs_commit(store) == ESP_OK) {
        stored = pending;
        marked = true;
    }
    return due;
}

void settings_erase(void)
{
    if (ready)
        nvs_close(store);
    ready = marked = false;
    due = INT64_MAX;
    nvs_flash_deinit_partition(PARTITION);
    nvs_flash_erase_partition(PARTITION);
}

const settings_t *settings_current(void)
{
    return &pending;
}

const char *os_language(void)
{
    return pending.language;
}
