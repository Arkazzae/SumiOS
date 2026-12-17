#include "system/settings.h"

#include <string.h>

#include "cardos/system.h"
#include "esp_log.h"
#include "nvs_flash.h"

#define STILL_US (1000 * 1000)

static const char TAG[] = "settings", PARTITION[] = "settings";

static nvs_handle_t store;
static bool ready;
static settings_t stored, pending;
static int64_t due = INT64_MAX;

static bool is_language(const char *code)
{
    return code[0] >= 'a' && code[0] <= 'z' && code[1] >= 'a' && code[1] <= 'z' && !code[2];
}

void settings_load(settings_t *s)
{
    *s = (settings_t){.brightness = 7, .language = "en"};
    /* Whatever is wrong with the contents, starting again with defaults is better than nothing. */
    esp_err_t err = nvs_flash_init_partition(PARTITION);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "erasing the settings: %s", esp_err_to_name(err));
        nvs_flash_erase_partition(PARTITION);
        err = nvs_flash_init_partition(PARTITION);
    }
    ready = err == ESP_OK &&
            nvs_open_from_partition(PARTITION, "system", NVS_READWRITE, &store) == ESP_OK;
    if (ready) {
        uint8_t brightness;
        if (nvs_get_u8(store, "brightness", &brightness) == ESP_OK && brightness >= 1 &&
            brightness <= 10)
            s->brightness = brightness;
        char language[sizeof s->language];
        size_t size = sizeof language;
        if (nvs_get_str(store, "language", language, &size) == ESP_OK && is_language(language))
            memcpy(s->language, language, sizeof language);
    }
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
    if (pending.brightness != stored.brightness)
        nvs_set_u8(store, "brightness", pending.brightness);
    if (strcmp(pending.language, stored.language))
        nvs_set_str(store, "language", pending.language);
    if (nvs_commit(store) == ESP_OK)
        stored = pending;
    return due;
}

const char *os_language(void)
{
    return pending.language;
}
