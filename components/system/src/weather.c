/* A single six-hour forecast shared by Weather and quiet home. Only an explicit request
 * connects. No app pointer survives the call, so Weather may close during the download. */
#include "system/forecast.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board/keyboard.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "radio/radio.h"
#include "system/services.h"
#include "system/settings.h"

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static os_forecast_t last;
static os_weather_state_t state;
static atomic_bool changed;

void weather_start(void)
{
    nvs_handle_t h;
    if (nvs_open_from_partition("settings", "weather", NVS_READONLY, &h) != ESP_OK)
        return;
    size_t n = sizeof last;
    if (nvs_get_blob(h, "forecast1", &last, &n) != ESP_OK || n != sizeof last ||
        !forecast_place(&last.place))
        memset(&last, 0, sizeof last);
    nvs_close(h);
    atomic_store(&changed, last.first != 0);
}

bool weather_changed(void)
{
    return atomic_exchange(&changed, false);
}

os_weather_state_t os_weather_read(os_forecast_t *out)
{
    taskENTER_CRITICAL(&lock);
    if (out)
        *out = last;
    os_weather_state_t s = state;
    taskEXIT_CRITICAL(&lock);
    return s;
}

static void publish(os_weather_state_t s, const os_forecast_t *forecast)
{
    taskENTER_CRITICAL(&lock);
    if (forecast) {
        last = *forecast;
        atomic_store(&changed, true);
    }
    state = s;
    taskEXIT_CRITICAL(&lock);
    keyboard_wake();
}

static bool online(void)
{
    wifi_facts_t *f = malloc(sizeof *f);
    if (!f)
        return false;
    bool ok = false;
    for (int i = 0; i < 200; i++) {
        f->version = 0;
        wifi_facts(f);
        ok = f->state == RADIO_ONLINE;
        if (ok || (i > 10 && f->state == RADIO_FAILED))
            break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    free(f);
    return ok;
}

static void fetch(void *arg)
{
    forecast_reader_t *r = arg;
    const os_place_t *p = &r->result.place;
    char url[256];
    int lat = (int)p->latitude, lon = (int)p->longitude;
    snprintf(url, sizeof url,
             "https://api.open-meteo.com/v1/forecast?latitude=%s%d.%03d&longitude=%s%d.%03d"
             "&hourly=temperature_2m,precipitation_probability,weather_code"
             "&timeformat=unixtime&forecast_hours=6",
             lat < 0 ? "-" : "", abs(lat) / 1000, abs(lat) % 1000,
             lon < 0 ? "-" : "", abs(lon) / 1000, abs(lon) % 1000);
    os_weather_state_t s = OS_WEATHER_OFFLINE;
    wifi_hold();
    if (online()) {
        download_result_t result = download(url, 8192, 15, forecast_feed, r);
        s = result == DOWNLOAD_DONE && forecast_end(r) ? OS_WEATHER_IDLE : OS_WEATHER_FAILED;
    }
    wifi_release();
    if (s == OS_WEATHER_IDLE) {
        nvs_handle_t h;
        if (nvs_open_from_partition("settings", "weather", NVS_READWRITE, &h) == ESP_OK) {
            if (nvs_set_blob(h, "forecast1", &r->result, sizeof r->result) == ESP_OK)
                nvs_commit(h);
            nvs_close(h);
        }
    }
    publish(s, s == OS_WEATHER_IDLE ? &r->result : NULL);
    free(r);
    vTaskDelete(NULL);
}

bool os_weather_request(const os_place_t *place)
{
    if (!forecast_place(place))
        return false;
    /* A closing app must leave either a worker or a terminal state behind. */
    app_hold();
    taskENTER_CRITICAL(&lock);
    bool busy = state == OS_WEATHER_LOADING;
    if (!busy)
        state = OS_WEATHER_LOADING;
    taskEXIT_CRITICAL(&lock);
    if (busy) {
        app_release();
        return false;
    }
    if (!settings_current()->wifi) {
        publish(OS_WEATHER_OFFLINE, NULL);
        app_release();
        return true;
    }
    forecast_reader_t *r = malloc(sizeof *r);
    if (r)
        forecast_start(r, place);
    if (!r || xTaskCreatePinnedToCore(fetch, "weather", 9216, r, 3, NULL, 0) != pdPASS) {
        free(r);
        publish(OS_WEATHER_FAILED, NULL);
    }
    app_release();
    return true;
}
