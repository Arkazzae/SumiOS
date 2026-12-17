#include "system/settings.h"

#include "esp_log.h"
#include "nvs_flash.h"

#define STILL_US (1000 * 1000)

static const char TAG[] = "settings", PARTITION[] = "settings";

static nvs_handle_t store;
static bool ready;
static settings_t stored, pending;
static int64_t due = INT64_MAX;

void settings_load(settings_t *s)
{
    *s = (settings_t){.brightness = 7};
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
    if (nvs_commit(store) == ESP_OK)
        stored = pending;
    return due;
}
