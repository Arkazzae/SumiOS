/* What Wi-Fi and Bluetooth cost. Prints memory and times, never a name or an address. */
#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"

enum { ROUNDS = 5 };

static esp_netif_t *station;
static volatile bool advertising;

static int kb(size_t bytes)
{
    return (int)(bytes / 1024);
}

static void memory(const char *when, int64_t since)
{
    printf("radio: %-28s %4d KB free, largest %4d KB, %4lld ms\n", when,
           kb(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
           kb(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
           (esp_timer_get_time() - since) / 1000);
}

static void wifi_on(void)
{
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    station = esp_netif_create_default_wifi_sta();
    ESP_ERROR_CHECK(esp_wifi_init(&config));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
}

static void wifi_off(void)
{
    ESP_ERROR_CHECK(esp_wifi_stop());
    ESP_ERROR_CHECK(esp_wifi_deinit());
    esp_netif_destroy_default_wifi(station);
}

/* How many networks there are, and how many say which country they are in. */
static void scan(void)
{
    static wifi_ap_record_t found[32];
    uint16_t count = 32;
    int countries = 0, locked = 0;
    ESP_ERROR_CHECK(esp_wifi_scan_start(NULL, true));
    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_records(&count, found));
    for (int i = 0; i < count; i++) {
        countries += found[i].country.cc[0] >= 'A' && found[i].country.cc[0] <= 'Z';
        locked += found[i].authmode != WIFI_AUTH_OPEN;
    }
    printf("radio: %d networks, %d with a password, %d with a country\n", count, locked, countries);
    memset(found, 0, sizeof found);
}

static int no_events(struct ble_gap_event *event, void *arg)
{
    return 0;
}

static void ready(void)
{
    uint8_t own;
    struct ble_hs_adv_fields fields = {.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP};
    struct ble_gap_adv_params how = {.conn_mode = BLE_GAP_CONN_MODE_UND,
                                     .disc_mode = BLE_GAP_DISC_MODE_GEN};
    ESP_ERROR_CHECK(ble_hs_id_infer_auto(0, &own));
    ESP_ERROR_CHECK(ble_gap_adv_set_fields(&fields));
    ESP_ERROR_CHECK(ble_gap_adv_start(own, NULL, BLE_HS_FOREVER, &how, no_events, NULL));
    advertising = true;
}

static void host(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void bluetooth_on(void)
{
    advertising = false;
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = ready;
    ble_svc_gap_init();
    nimble_port_freertos_init(host);
    while (!advertising)
        vTaskDelay(1);
}

static void bluetooth_off(void)
{
    ESP_ERROR_CHECK(nimble_port_stop());
    ESP_ERROR_CHECK(nimble_port_deinit());
}

void app_main(void)
{
    /* The drivers log the address of the device at the normal level. */
    esp_log_level_set("*", ESP_LOG_WARN);
    memory("start", esp_timer_get_time());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    memory("network stack", esp_timer_get_time());

    for (int i = 0; i < ROUNDS; i++) {
        int64_t t = esp_timer_get_time();
        wifi_on();
        memory("Wi-Fi on", t);
        if (!i) {
            t = esp_timer_get_time();
            scan();
            memory("after a scan", t);
        }
        t = esp_timer_get_time();
        wifi_off();
        memory("Wi-Fi off", t);
    }
    for (int i = 0; i < ROUNDS; i++) {
        int64_t t = esp_timer_get_time();
        bluetooth_on();
        memory("Bluetooth on", t);
        t = esp_timer_get_time();
        bluetooth_off();
        memory("Bluetooth off", t);
    }
    int64_t t = esp_timer_get_time();
    wifi_on();
    bluetooth_on();
    memory("both on", t);
    bluetooth_off();
    wifi_off();
    memory("both off", t);
    printf("radio: least free at any time %d KB\n",
           kb(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
    printf("radio: done\n");
}
