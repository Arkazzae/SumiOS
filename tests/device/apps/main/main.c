/* SumiOS with a few test apps, driven over USB by run.py. It installs the packages it was built
 * with, starts the screens and then takes one command per line:
 *   p <code> <held>   presses and releases a key
 *   heap              free heap and the largest block
 *   hog / unhog       takes most of the largest block, and gives it back
 *   cycles            1000 calls of gfx_grey from the system, and what the app Moving measured
 *   card              a call of the system from a task of its own, after apps have closed
 *   app               whether an app is open, without the log */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board/audio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gfx/color.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sumios/files.h"
#include "system/apps.h"
#include "system/screen.h"
#include "system/slots.h"

extern const uint8_t bundle[] asm("_binary_bundle_bin_start");

/* The bundle is a size of 4 bytes before each package, padded to 4, and a size of 0 at the end. */
static void install(void)
{
    for (const uint8_t *p = bundle;;) {
        uint32_t size;
        memcpy(&size, p, 4);
        if (!size)
            break;
        const char *why = "";
        int i = apps_install(p + 4, size, &why);
        printf("install %s: %s\n", ((const os_package_t *)(p + 4))->id, i >= 0 ? "ok" : why);
        p += 4 + ((size + 3) & ~3u);
    }
}

static void app(int i, const char *language, shell_app_t *out)
{
    const os_package_t *p = catalog_app(apps_catalog(), i);
    out->name = catalog_name(p, language);
    out->english = p->name;
    out->icon = p->icon ? (const uint8_t *)p + p->icon : NULL;
    out->group = os_package_group(p) == OS_GROUP_GAMES ? SHELL_GAMES : 0;
    out->id = p->id;
}

static void start(void)
{
    /* Past the first start, or the keys would go to its screens. */
    nvs_handle_t store;
    if (nvs_flash_init_partition("settings") == ESP_OK &&
        nvs_open_from_partition("settings", "system", NVS_READWRITE, &store) == ESP_OK) {
        nvs_set_u8(store, "done", 1);
        nvs_commit(store);
        nvs_close(store);
    }
    static shell_config_t config;
    config = (shell_config_t){.app = app, .count = apps_catalog()->count, .version = "test"};
    screen_start(&config);
}

static void cycles(void)
{
    uint16_t (*volatile grey)(uint8_t) = gfx_grey;
    uint32_t sum = 0, start = esp_cpu_get_cycle_count();
    for (unsigned i = 0; i < 1000; i++)
        sum += grey((uint8_t)(i & 15));
    uint32_t system = esp_cpu_get_cycle_count() - start, app[4] = {0};
    char space[16];
    snprintf(space, sizeof space, "app-%08lx", (unsigned long)catalog_crc(0, "moving", 6));
    nvs_handle_t store;
    size_t n = sizeof app;
    if (nvs_open_from_partition("settings", space, NVS_READONLY, &store) == ESP_OK) {
        nvs_get_blob(store, "cycles", app, &n);
        nvs_close(store);
    }
    printf("cycles system %lu app %lu direct %lu (%lu), values after %lu opens %lu wrong\n",
           (unsigned long)system, (unsigned long)app[0], (unsigned long)app[1], (unsigned long)sum,
           (unsigned long)app[2], (unsigned long)app[3]);
}

/* What the update task does on the card, from a task of its own, after apps have closed. */
static void look_at_card(void *done)
{
    os_entry_t e;
    os_look("/sumios-test", &e);
    xTaskNotifyGive(done);
    vTaskDelete(NULL);
}

static void card(void)
{
    xTaskCreatePinnedToCore(look_at_card, "card", 4096, xTaskGetCurrentTaskHandle(), 3, NULL, 0);
    bool back = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(3000));
    printf("card: %s\n", back ? "the system's call came back" : "the system's call stopped");
}

static void command(char *line)
{
    static void *hog;
    static bool quiet;
    unsigned code, held;
    if (sscanf(line, "p %u %u", &code, &held) == 2) {
        /* The games and the metronome stay silent, whatever the settings say. Before the first
         * key the screens have set the stored volume, and nothing has played, so only the level
         * changes. */
        if (!quiet)
            audio_volume(0);
        quiet = true;
        screen_key((os_key_t){(uint16_t)code, (uint8_t)held, OS_PRESS});
        screen_key((os_key_t){(uint16_t)code, (uint8_t)held, OS_RELEASE});
    } else if (!strcmp(line, "heap")) {
        printf("heap %u %u\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
               heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    } else if (!strcmp(line, "hog") && !hog) {
        hog = malloc(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) - 40 * 1024);
        printf("hog %s\n", hog ? "taken" : "failed");
    } else if (!strcmp(line, "unhog")) {
        free(hog);
        hog = NULL;
        printf("hog given back\n");
    } else if (!strcmp(line, "cycles")) {
        cycles();
    } else if (!strcmp(line, "card")) {
        card();
    } else if (!strcmp(line, "app")) {
        printf("app: %s\n", xTaskGetHandle("app") ? "open" : "none");
    }
}

void app_main(void)
{
    slots_start();
    apps_start();
    install();
    start();
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 1024, .rx_buffer_size = 256};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    usb_serial_jtag_vfs_use_driver();
    printf("apps-test: ready\n");
    char line[64];
    size_t n = 0;
    for (;;) {
        char c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1)
            continue;
        if (c != '\n' && c != '\r') {
            if (n < sizeof line - 1)
                line[n++] = c;
            continue;
        }
        line[n] = 0;
        n = 0;
        command(line);
    }
}
