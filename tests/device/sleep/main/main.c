/* SumiOS with the screen off after 30 s and one test app, driven over USB by run.py. It logs every
 * level of the backlight and every key that reaches the app, with the time in ms, and takes one
 * command per line:
 *   k <code> <kind>   a key that is pressed (0), repeats (1) or is released (2)
 *   p <code>          a key pressed and released
 *
 * The app's package is not installed. run.py writes it to the end of the slot this test runs from,
 * and it is mapped from there, so the apps on the device stay as they are. The settings are read
 * as stored, then the screen goes off after 30 s and the first start counts as done, in memory
 * only: nothing is saved. Nothing plays a sound. */
#include <stdio.h>
#include <string.h>

#include "board/audio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_cache.h"
#include "esp_mmu_map.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "system/apps.h"
#include "system/screen.h"
#include "system/settings.h"
#include "system/slots.h"

enum {
    TAIL = CATALOG_PAGES_MAX * OS_APP_PAGE
}; /* Where the package is, from the end of the slot. */

static catalog_t catalog;
static const os_package_t *package;

const catalog_t *__wrap_apps_catalog(void);
void __wrap_apps_map(int i);
void __wrap_apps_unmap(void);
const os_package_t *__wrap_apps_mapped(void);
void __real_settings_load(settings_t *s);
void __wrap_settings_load(settings_t *s);
void __wrap_settings_save(const settings_t *s, int64_t now);
void __real_panel_backlight(uint8_t level);
void __wrap_panel_backlight(uint8_t level);
void __real_run_key(const os_key_t *key, int64_t now);
void __wrap_run_key(const os_key_t *key, int64_t now);

static long long ms(void)
{
    return esp_timer_get_time() / 1000;
}

const catalog_t *__wrap_apps_catalog(void)
{
    return &catalog;
}

/* It stays mapped from the start. */
void __wrap_apps_map(int i)
{
    (void)i;
}

void __wrap_apps_unmap(void)
{
}

const os_package_t *__wrap_apps_mapped(void)
{
    return package;
}

void __wrap_settings_load(settings_t *s)
{
    __real_settings_load(s);
    s->screen_off = 0;
    s->done = true;
    printf("brightness %u\n", s->brightness);
}

void __wrap_settings_save(const settings_t *s, int64_t now)
{
    (void)s, (void)now;
}

void __wrap_panel_backlight(uint8_t level)
{
    printf("backlight %u at %lld\n", level, ms());
    __real_panel_backlight(level);
}

void __wrap_run_key(const os_key_t *key, int64_t now)
{
    printf("app key %u %u at %lld\n", key->code, key->kind, ms());
    __real_run_key(key, now);
}

/* Maps the package at the app's window, as apps_map does from the apps partition. */
static const char *map_package(void)
{
    const esp_partition_t *slot = esp_ota_get_running_partition();
    os_package_t head;
    void *at = NULL;
    if (esp_partition_read(slot, slot->size - TAIL, &head, sizeof head) != ESP_OK ||
        head.magic != OS_PACKAGE_MAGIC || head.size < sizeof head || head.size > TAIL)
        return "none at the end of the slot";
    uint32_t size = (head.size + OS_APP_PAGE - 1) & ~(OS_APP_PAGE - 1u);
    if (esp_mmu_map_virt(OS_APP_CODE, slot->address + slot->size - TAIL, size, MMU_TARGET_FLASH0,
                         MMU_MEM_CAP_EXEC | MMU_MEM_CAP_32BIT, 0, &at) != ESP_OK ||
        at != (void *)OS_APP_CODE)
        return "not mapped";
    /* Mapping clears the cache for code only. */
    esp_cache_msync((void *)OS_APP_DATA, size,
                    ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
    const os_package_t *p = (const os_package_t *)OS_APP_DATA;
    const char *why = catalog_check(p, size, p->size);
    if (why)
        return why;
    if (strcmp(p->id, "sleepy"))
        return "not the test app";
    catalog = (catalog_t){
        .flash = (const uint8_t *)OS_APP_DATA, .pages = (uint16_t)(size / OS_APP_PAGE), .count = 1};
    package = p;
    return NULL;
}

static void app(int i, const char *language, shell_app_t *out)
{
    const os_package_t *p = catalog_app(&catalog, i);
    out->name = catalog_name(p, language);
    out->english = p->name;
    out->icon = p->icon ? (const uint8_t *)p + p->icon : NULL;
    out->id = p->id;
}

static void key(unsigned code, os_key_kind_t kind)
{
    printf("key %u %u at %lld\n", code, kind, ms());
    screen_key((os_key_t){(uint16_t)code, 0, kind});
}

static void command(const char *line)
{
    static bool quiet;
    unsigned code, kind;
    /* Nothing should sound, and nothing has played yet, so only the level changes. */
    if (!quiet)
        audio_volume(0);
    quiet = true;
    if (sscanf(line, "k %u %u", &code, &kind) == 2 && kind <= OS_RELEASE) {
        key(code, (os_key_kind_t)kind);
    } else if (sscanf(line, "p %u", &code) == 1) {
        key(code, OS_PRESS);
        key(code, OS_RELEASE);
    }
}

void app_main(void)
{
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 1024, .rx_buffer_size = 256};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    usb_serial_jtag_vfs_use_driver();
    slots_start();
    const char *why = map_package();
    if (why) {
        printf("sleep-test: package %s\n", why);
        return;
    }
    static shell_config_t config;
    config = (shell_config_t){.app = app, .count = 1, .version = "test"};
    screen_start(&config);
    printf("sleep-test: ready\n");
    char line[32];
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
