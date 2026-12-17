/* Joins the network that the owner types on the device, then measures connecting, setting the
 * clock, a download and 50 times off and on with a connection. The name and the password stay in
 * RAM and on the screen. The log says "joined" and times, never anything that names the network. */
#include <stdio.h>
#include <string.h>

#include "board/keyboard.h"
#include "board/panel.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gfx/assets.h"
#include "gfx/stream.h"
#include "gfx/text.h"
#include "radio/radio.h"
#include "system/keymap.h"

#define CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

enum { ROUNDS = 50, SAMPLE = 1024 * 1024 };

/* A public release, large enough to measure a download by its first megabyte. */
static const char FILE_URL[] =
    "https://github.com/espressif/esp-idf/releases/download/v5.3.1/esp-idf-v5.3.1.zip";

static _Alignas(4) uint8_t white[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
static gfx_surface_t screen;
static keymap_t keys = {.typing = true};
static wifi_facts_t wifi;
static int64_t marks[3]; /* When the radio started, associated and got an address. */

static void show(const char *title, const char *text, size_t length)
{
    gfx_style_t style = {&gfx_font_inter_15_500, GFX_LEFT, 0, {15, 255}};
    gfx_surface_init(&screen, white, GFX_W, GFX_H, GFX_WHITE4);
    gfx_clear(&screen, 0);
    gfx_text(&screen, 10, 40, title, strlen(title), &style);
    /* The end of a long text, where the cursor is. */
    size_t from = length > 26 ? length - 26 : 0;
    gfx_text(&screen, 10, 75, text + from, length - from, &style);
    gfx_scene_t scene = {.white = white};
    panel_window(0, GFX_W);
    for (int x = 0; x < GFX_W; x += GFX_STREAM_COLUMNS) {
        gfx_stream(&scene, x, GFX_STREAM_COLUMNS, panel_buffer());
        panel_send(GFX_STREAM_COLUMNS);
    }
}

/* Reads a line from the keyboard until Enter. */
static size_t ask(const char *title, char *out, size_t max)
{
    size_t n = 0;
    show(title, out, n);
    for (;;) {
        key_event_t e;
        os_key_t key;
        if (!keyboard_next(&e, 1000) || !keymap_event(&keys, e, esp_timer_get_time(), &key) ||
            key.kind == OS_RELEASE)
            continue;
        if (key.code == OS_KEY_ENTER)
            return n;
        char typed[3];
        size_t k = os_key_text(&key, typed);
        if (key.code == OS_KEY_BACKSPACE) {
            while (n && (out[n - 1] & 0xC0) == 0x80)
                n--;
            n -= n > 0;
        } else if (k && n + k <= max) {
            memcpy(out + n, typed, k);
            n += k;
        }
        show(title, out, n);
    }
}

static void heard(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    int i = base == IP_EVENT ? 2 : id == WIFI_EVENT_STA_CONNECTED ? 1 : 0;
    if (!marks[i])
        marks[i] = esp_timer_get_time();
}

static int until(int state, int seconds)
{
    int64_t start = esp_timer_get_time();
    while (esp_timer_get_time() - start < seconds * 1000000LL) {
        wifi_facts(&wifi);
        if (wifi.state == state)
            return (int)((esp_timer_get_time() - start) / 1000);
        if (wifi.state == RADIO_FAILED)
            return -wifi.reason;
        vTaskDelay(1);
    }
    return -100;
}

typedef struct {
    uint32_t bytes;
    size_t least_free, least_largest;
} sample_t;

static bool count(void *context, const uint8_t *bytes, size_t size)
{
    sample_t *s = context;
    size_t free = heap_caps_get_free_size(CAPS), largest = heap_caps_get_largest_free_block(CAPS);
    s->least_free = free < s->least_free ? free : s->least_free;
    s->least_largest = largest < s->least_largest ? largest : s->least_largest;
    s->bytes += (uint32_t)size;
    return s->bytes < SAMPLE;
}

static volatile bool fetched, daily_called;

/* A download runs in a task of its own, as an app's would, with the stack TLS needs. */
static void fetch_task(void *arg)
{
    sample_t s = {0, SIZE_MAX, SIZE_MAX};
    int64_t t = esp_timer_get_time();
    download_result_t r = download(FILE_URL, 1u << 30, 60, count, &s);
    int ms = (int)((esp_timer_get_time() - t) / 1000);
    printf(
        "radio: download ended with %d (1 is stopped after 1 MB): %lu bytes in %d ms, %lu KB/s\n",
        r, (unsigned long)s.bytes, ms, ms ? (unsigned long)(s.bytes / ms) : 0);
    printf("radio: during the download at least %u free, largest %u\n", (unsigned)s.least_free,
           (unsigned)s.least_largest);
    printf("radio: the download left %u bytes of its stack unused\n",
           (unsigned)uxTaskGetStackHighWaterMark(NULL));
    fetched = true;
    vTaskDelete(NULL);
}

static void fetch(void)
{
    xTaskCreatePinnedToCore(fetch_task, "fetch", 8192, NULL, 3, NULL, 0);
    while (!fetched)
        vTaskDelay(pdMS_TO_TICKS(100));
}

static void daily(void)
{
    daily_called = true;
}

static void again(void)
{
    size_t free = heap_caps_get_free_size(CAPS);
    int least = 1 << 30, most = 0, failed = 0;
    for (int i = 0; i < ROUNDS; i++) {
        wifi_allow(false);
        until(RADIO_OFF, 5);
        wifi_allow(true);
        int ms = until(RADIO_ONLINE, 20);
        if (ms < 0) {
            failed++;
            continue;
        }
        least = ms < least ? ms : least;
        most = ms > most ? ms : most;
    }
    printf("radio: off and online again %d times: %d to %d ms, %d failed\n", ROUNDS, least, most,
           failed);
    printf("radio: lost %ld bytes\n", (long)free - (long)heap_caps_get_free_size(CAPS));
}

void app_main(void)
{
    static char name[RADIO_NAME_MAX + 1], password[WIFI_PASSWORD_MAX + 1];
    panel_start();
    panel_backlight(160);
    keyboard_start();
    size_t length = ask("Network name, then Enter", name, RADIO_NAME_MAX);
    ask("Password, then Enter", password, WIFI_PASSWORD_MAX);
    show("Measuring, see the log", "", 0);

    esp_event_loop_create_default();
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_START, heard, NULL);
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_CONNECTED, heard, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, heard, NULL);
    radio_start(&(radio_config_t){.wifi = true, .clock = true, .daily = daily});
    vTaskDelay(pdMS_TO_TICKS(200));
    printf("radio: before joining %u free\n", (unsigned)heap_caps_get_free_size(CAPS));

    radio_name_t n = {(uint8_t)length, {0}};
    memcpy(n.bytes, name, length);
    memset(name, 0, sizeof name);
    int64_t t = esp_timer_get_time();
    wifi_join(&n, password);
    wifi_hold();
    int ms = until(RADIO_ONLINE, 30);
    if (ms < 0) {
        printf("radio: not joined, reason %d\n", -ms);
    } else {
        printf("radio: joined in %d ms: radio on %lld, associated %lld, address %lld\n", ms,
               (marks[0] - t) / 1000, (marks[1] - t) / 1000, (marks[2] - t) / 1000);
        printf("radio: online %u free, largest %u\n", (unsigned)heap_caps_get_free_size(CAPS),
               (unsigned)heap_caps_get_largest_free_block(CAPS));
        /* The clock is unknown after a start, so the radio sets it, then makes the daily call. */
        t = esp_timer_get_time();
        while (!wifi.synced && esp_timer_get_time() - t < 15000000) {
            vTaskDelay(pdMS_TO_TICKS(10));
            wifi_facts(&wifi);
        }
        printf("radio: clock %s %lld ms after joining\n", wifi.synced ? "set" : "NOT set",
               (esp_timer_get_time() - t) / 1000);
        vTaskDelay(pdMS_TO_TICKS(1000));
        printf("radio: the daily call %s\n", daily_called ? "came" : "did NOT come");
        fetch();
        again();
    }
    printf("radio: the radio task left %u bytes of its stack unused\n",
           (unsigned)uxTaskGetStackHighWaterMark(xTaskGetHandle("radio")));
    show("Done, see the log", "", 0);
    printf("radio: done\n");
}
