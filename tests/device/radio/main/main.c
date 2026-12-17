/* What Wi-Fi and Bluetooth cost, through components/radio. Prints memory, times and counts, never a
 * name or an address. Joins no network. Built without the radios (BARE), it prints only what the
 * start leaves free, to compare. */
#include <stdio.h>
#include <stdlib.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#ifndef BARE
#include "radio/radio.h"
#endif

#define CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

enum { ROUNDS = 50, APP = 65280 + 12 * 1024 + 2 * 1024 };

static void memory(const char *when)
{
    printf("radio: %-30s %7u free, largest %7u\n", when, (unsigned)heap_caps_get_free_size(CAPS),
           (unsigned)heap_caps_get_largest_free_block(CAPS));
}

#ifndef BARE
static wifi_facts_t wifi;
static bt_facts_t bt;

/* Waits until a radio reaches `state`, and returns the milliseconds it took, -1 after 5 s. */
static int wifi_until(int state)
{
    int64_t start = esp_timer_get_time();
    while (esp_timer_get_time() - start < 5000000) {
        wifi_facts(&wifi);
        if (wifi.state == state)
            return (int)((esp_timer_get_time() - start) / 1000);
        vTaskDelay(1);
    }
    return -1;
}

static int bt_until(int state)
{
    int64_t start = esp_timer_get_time();
    while (esp_timer_get_time() - start < 5000000) {
        bt_facts(&bt);
        if (bt.state == state)
            return (int)((esp_timer_get_time() - start) / 1000);
        vTaskDelay(1);
    }
    return -1;
}

/* Wi-Fi comes on for a search and goes off with the switch, which does not wait the 30 s. */
static bool wifi_cycle(void)
{
    wifi_search();
    vTaskDelay(pdMS_TO_TICKS(20));
    bool on = wifi_until(RADIO_SEARCHING) >= 0;
    wifi_allow(false);
    bool off = wifi_until(RADIO_OFF) >= 0;
    wifi_allow(true);
    return on && off;
}

static bool bt_cycle(void)
{
    bt_hold();
    bool on = bt_until(RADIO_SEARCHING) >= 0;
    bt_release();
    return on && bt_until(RADIO_OFF) >= 0;
}

static void search(void)
{
    wifi_search();
    int ms = wifi_until(RADIO_SEARCHING);
    int done = ms < 0 ? -1 : wifi_until(RADIO_OFF) + ms;
    int locked = 0;
    for (int i = 0; i < wifi.found_count; i++)
        locked += wifi.found[i].locked;
    printf("radio: search took %d ms: %d networks, %d with a password, country %s\n", done,
           wifi.found_count, locked, wifi.country[0] ? "agreed" : "not agreed");
    /* Off now, not 30 s later. */
    wifi_allow(false);
    wifi_until(RADIO_OFF);
    wifi_allow(true);
}

/* The first round may keep something for good. The others must give back all they take. */
static void cycles(const char *what, bool (*cycle)(void))
{
    size_t free = heap_caps_get_free_size(CAPS), largest = heap_caps_get_largest_free_block(CAPS);
    int failed = !cycle();
    vTaskDelay(pdMS_TO_TICKS(100));
    printf("radio: %s kept %ld bytes after the first time\n", what,
           (long)free - (long)heap_caps_get_free_size(CAPS));
    free = heap_caps_get_free_size(CAPS);
    largest = heap_caps_get_largest_free_block(CAPS);
    int64_t t = esp_timer_get_time();
    for (int i = 0; i < ROUNDS; i++)
        failed += !cycle();
    printf("radio: %s on and off %d times in %lld ms, %d failed\n", what, ROUNDS,
           (esp_timer_get_time() - t) / 1000, failed);
    vTaskDelay(pdMS_TO_TICKS(100));
    long lost = (long)free - (long)heap_caps_get_free_size(CAPS);
    long smaller = (long)largest - (long)heap_caps_get_largest_free_block(CAPS);
    printf("radio: %s lost %ld bytes, largest block %ld smaller%s\n", what, lost, smaller,
           lost || smaller ? " FAIL" : "");
}

static volatile unsigned nvs_unused;

/* Writes records the size of the known networks and of the bonds, as the radio task does, in a
 * namespace of its own that it removes again. */
static void nvs_task(void *arg)
{
    static uint8_t record[1024];
    nvs_handle_t h;
    nvs_flash_init_partition("settings");
    if (nvs_open_from_partition("settings", "radio-test", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "known", record, 834);
        nvs_set_blob(h, "bonds", record, sizeof record);
        nvs_commit(h);
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
    nvs_unused = uxTaskGetStackHighWaterMark(NULL);
    vTaskDelete(NULL);
}

static void nvs_stack(void)
{
    enum { SIZE = 8192 };
    xTaskCreatePinnedToCore(nvs_task, "nvs", SIZE, NULL, 4, NULL, 0);
    while (!nvs_unused)
        vTaskDelay(1);
    printf("radio: writing both records takes %u bytes of stack from a fresh task\n",
           SIZE - nvs_unused);
}

/* Leaves less than a radio needs, then asks for both. */
static void short_of_memory(void)
{
    void *taken[64];
    int n = 0;
    while (n < 64 && heap_caps_get_free_size(CAPS) > 40 * 1024)
        taken[n++] = heap_caps_malloc(8 * 1024, CAPS);
    memory("with memory taken");
    wifi_search();
    bt_hold();
    int w = wifi_until(RADIO_FAILED), b = bt_until(RADIO_FAILED);
    printf("radio: short of memory: Wi-Fi %s, Bluetooth %s\n",
           w >= 0 && wifi.reason == RADIO_NO_MEMORY ? "refused" : "FAIL",
           b >= 0 && bt.reason == RADIO_NO_MEMORY ? "refused" : "FAIL");
    bt_release();
    while (n)
        heap_caps_free(taken[--n]);
}
#endif

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(500));
    memory("start");
#ifndef BARE
    radio_start(&(radio_config_t){.wifi = true, .bluetooth = true, .clock = true});
    vTaskDelay(pdMS_TO_TICKS(100));
    memory("radios linked, off");
    void *app = heap_caps_malloc(APP, CAPS);
    printf("radio: an app's memory %s\n", app ? "taken" : "FAIL: does not fit");
    memory("with an app open");

    search();
    memory("after a search");
    cycles("Wi-Fi", wifi_cycle);
    cycles("Bluetooth", bt_cycle);

    wifi_search();
    bt_hold();
    wifi_until(RADIO_SEARCHING);
    bt_until(RADIO_SEARCHING);
    memory("both on");
    bt_release();
    wifi_allow(false);
    wifi_until(RADIO_OFF);
    bt_until(RADIO_OFF);
    vTaskDelay(pdMS_TO_TICKS(100));
    memory("both off");
    wifi_allow(true);

    heap_caps_free(app);
    short_of_memory();
    vTaskDelay(pdMS_TO_TICKS(100));
    memory("at the end");
    printf("radio: least free at any time %u\n", (unsigned)heap_caps_get_minimum_free_size(CAPS));
    printf("radio: the radio task left %u bytes of its stack unused\n",
           (unsigned)uxTaskGetStackHighWaterMark(xTaskGetHandle("radio")));
    nvs_stack();
#endif
    printf("radio: done\n");
}
