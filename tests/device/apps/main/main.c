/* CardOS with a few test apps, driven over USB by run.py. It installs the packages it was built
 * with, starts the screens and then takes one command per line:
 *   p <code> <held>   presses and releases a key
 *   heap              free heap and the largest block
 *   hog / unhog       takes most of the largest block, and gives it back
 *   cycles            1000 calls of gfx_grey from the system, and what the app Moving measured */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "gfx/assets.h"
#include "gfx/color.h"
#include "nvs.h"
#include "system/apps.h"
#include "system/screen.h"
#include "system/slots.h"

extern const uint8_t bundle[] asm("_binary_bundle_bin_start");

static ui_app_t list[CATALOG_APPS_MAX + 1];
static gfx_icon_t icons[CATALOG_APPS_MAX];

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

static void start(void)
{
    static shell_config_t config;
    const catalog_t *c = apps_catalog();
    for (int i = 0; i < c->count; i++) {
        const os_package_t *p = catalog_app(c, i);
        icons[i].data = (const uint8_t *)p + p->icon;
        list[i] = (ui_app_t){p->name, p->icon ? &icons[i] : NULL};
    }
    list[c->count] = (ui_app_t){"Settings", &gfx_icon_settings};
    config = (shell_config_t){
        .apps = list, .count = c->count + 1, .settings = c->count, .version = "test"};
    screen_start(&config);
}

static void cycles(void)
{
    uint16_t (*volatile grey)(uint8_t) = gfx_grey;
    uint32_t sum = 0, start = esp_cpu_get_cycle_count();
    for (unsigned i = 0; i < 1000; i++)
        sum += grey((uint8_t)(i & 15));
    uint32_t system = esp_cpu_get_cycle_count() - start, app[2] = {0};
    char space[16];
    snprintf(space, sizeof space, "app-%08lx", (unsigned long)catalog_crc(0, "moving", 6));
    nvs_handle_t store;
    size_t n = sizeof app;
    if (nvs_open_from_partition("settings", space, NVS_READONLY, &store) == ESP_OK) {
        nvs_get_blob(store, "cycles", app, &n);
        nvs_close(store);
    }
    printf("cycles system %lu app %lu direct %lu (%lu)\n", (unsigned long)system,
           (unsigned long)app[0], (unsigned long)app[1], (unsigned long)sum);
}

static void command(char *line)
{
    static void *hog;
    unsigned code, held;
    if (sscanf(line, "p %u %u", &code, &held) == 2) {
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
