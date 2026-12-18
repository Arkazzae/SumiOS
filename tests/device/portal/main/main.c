/* SumiOS with the web portal built in, driven over USB by run.py. It uses the owner's device as it
 * is: the apps already installed and the settings, which hold the owner's Wi-Fi networks. So it
 * never joins a network, never makes a sound and never writes flash outside otadata; the guards
 * below make sure of it. Built against a tree without the portal (PORTAL undefined), it is the same
 * test without the portal's commands, for the figures to compare with. One command per line:
 *   p <code> <held>   presses and releases a key
 *   heap              free heap and the largest block
 *   cycles <n> <how>  turns the portal on and off n times: "wait" lets it stop by itself once it
 *                     finds Wi-Fi off, "hand" turns it off at once, as Settings does
 *   guard             what the guards held back, and what the radio knows */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "radio/radio.h"
#include "system/apps.h"
#include "system/settings.h"
#include "system/screen.h"
#include "system/slots.h"
#ifdef PORTAL
#include "portal/device.h"
#endif

/* --- Guards --- */

static atomic_int made_read_only, refused;
static const char *refused_first = "";
static bool wifi_in_settings;

/* The radios start switched off, whatever Settings says, and without reading the known networks or
 * the paired devices: with no network in RAM there is nothing to join, and the radio writes nothing
 * back. Holding Wi-Fi then fails at once with "not allowed", which is the case this test wants. */
void __real_radio_start(const radio_config_t *config);
void __wrap_radio_start(const radio_config_t *config)
{
    radio_config_t c = *config;
    wifi_in_settings = c.wifi;
    c.wifi = c.bluetooth = c.clock = c.keep = false;
    __real_radio_start(&c);
}

/* The owner's settings may be those of a first start, kept so on purpose. The test takes them as
 * past it, in RAM only: finishing the first start would store settings, and nothing here may. */
void __real_settings_load(settings_t *s);
void __wrap_settings_load(settings_t *s)
{
    __real_settings_load(s);
    s->done = true;
}

/* Nothing is kept: the partition is opened read-only as well, this only makes it certain. */
void __wrap_settings_save(const settings_t *s, int64_t now)
{
    (void)s;
    (void)now;
}

/* The screens set the stored volume at the start and whenever a setting changes. */
void __real_audio_volume(int level);
void __wrap_audio_volume(int level)
{
    (void)level;
    __real_audio_volume(0);
}

/* Apps find none of their saved values, so the Clock opens on the same screen every time, and a
 * timer the owner left running there is not brought back to ring. */
size_t __wrap_os_load(const char *name, void *data, size_t size)
{
    (void)name;
    (void)data;
    (void)size;
    return 0;
}

/* The settings partition holds the owner's settings, networks and app values. Opened for writing it
 * is opened for reading only, so every write fails before it reaches flash, and a namespace that is
 * not there is not made. */
esp_err_t __real_nvs_open_from_partition(const char *part, const char *space, nvs_open_mode_t mode,
                                         nvs_handle_t *out);
esp_err_t __wrap_nvs_open_from_partition(const char *part, const char *space, nvs_open_mode_t mode,
                                         nvs_handle_t *out)
{
    if (mode != NVS_READONLY)
        atomic_fetch_add(&made_read_only, 1);
    return __real_nvs_open_from_partition(part, space, NVS_READONLY, out);
}

esp_err_t __wrap_nvs_flash_erase_partition(const char *part)
{
    if (!atomic_fetch_add(&refused, 1))
        refused_first = part;
    return ESP_ERR_NOT_ALLOWED;
}

/* And below NVS: flash takes writes only for otadata, which says which slot starts. */
static bool refuse(const esp_partition_t *p)
{
    if (p->type == ESP_PARTITION_TYPE_DATA && p->subtype == ESP_PARTITION_SUBTYPE_DATA_OTA)
        return false;
    if (!atomic_fetch_add(&refused, 1))
        refused_first = p->label;
    return true;
}

esp_err_t __real_esp_partition_write(const esp_partition_t *p, size_t at, const void *src,
                                     size_t size);
esp_err_t __wrap_esp_partition_write(const esp_partition_t *p, size_t at, const void *src,
                                     size_t size)
{
    return refuse(p) ? ESP_ERR_NOT_ALLOWED : __real_esp_partition_write(p, at, src, size);
}

esp_err_t __real_esp_partition_write_raw(const esp_partition_t *p, size_t at, const void *src,
                                         size_t size);
esp_err_t __wrap_esp_partition_write_raw(const esp_partition_t *p, size_t at, const void *src,
                                         size_t size)
{
    return refuse(p) ? ESP_ERR_NOT_ALLOWED : __real_esp_partition_write_raw(p, at, src, size);
}

esp_err_t __real_esp_partition_erase_range(const esp_partition_t *p, size_t at, size_t size);
esp_err_t __wrap_esp_partition_erase_range(const esp_partition_t *p, size_t at, size_t size)
{
    return refuse(p) ? ESP_ERR_NOT_ALLOWED : __real_esp_partition_erase_range(p, at, size);
}

/* --- The portal on and off --- */

#ifdef PORTAL
enum { SERVER_STACK = 6144, PORTAL_STACK = 3072 }; /* As server.c and portal.c give them. */

/* Seen as the server stops: whether its task ran, and how much of each stack was never used. The
 * portal's own task has logged "stopping" by then, so its deepest call so far is counted. */
static atomic_int servers;
static atomic_uint server_unused = UINT32_MAX, portal_unused = UINT32_MAX;

static void lowest(atomic_uint *at, unsigned value)
{
    unsigned was = atomic_load(at);
    while (value < was && !atomic_compare_exchange_weak(at, &was, value)) {
    }
}

void __real_http_stop(void);
void __wrap_http_stop(void)
{
    TaskHandle_t server = xTaskGetHandle("httpd");
    if (server) {
        atomic_fetch_add(&servers, 1);
        lowest(&server_unused, (unsigned)uxTaskGetStackHighWaterMark(server));
    }
    if (!strcmp(pcTaskGetName(NULL), "portal"))
        lowest(&portal_unused, (unsigned)uxTaskGetStackHighWaterMark(NULL));
    __real_http_stop();
}

static portal_facts_t facts;

static uint8_t state(void)
{
    portal_facts(&facts);
    return facts.state;
}

/* Whether the portal's task has ended within 3 s. It deletes itself, and the idle task frees its
 * stack, so once it cannot be found by name its memory is back. */
static bool gone(void)
{
    for (int i = 0; i < 300; i++) {
        if (!xTaskGetHandle("portal"))
            return true;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return false;
}

typedef struct {
    int started, wifi_off, by_hand, ended;
    int64_t shortest, longest; /* From on to the portal's task gone, in microseconds. */
} tally_t;

static void once(bool by_hand, tally_t *t)
{
    int64_t start = esp_timer_get_time();
    portal_switch(true);
    if (state() != PORTAL_STARTING)
        return; /* No memory, or the server did not start: the counts show it. */
    t->started++;
    if (by_hand)
        portal_switch(false);
    if (!gone())
        return;
    int64_t took = esp_timer_get_time() - start;
    t->shortest = took < t->shortest ? took : t->shortest;
    t->longest = took > t->longest ? took : t->longest;
    t->ended++;
    /* The screen task hears of the change and draws; the heap is read once that is over. */
    vTaskDelay(pdMS_TO_TICKS(100));
    uint8_t s = state();
    if (by_hand) {
        t->by_hand += s == PORTAL_OFF;
    } else {
        t->wifi_off += s == PORTAL_FAILED && facts.why == PORTAL_WIFI_OFF;
        portal_switch(false); /* Settings reads the reason, and the switch is off again. */
    }
}

static void cycles(int n, bool by_hand)
{
    tally_t t = {.shortest = INT64_MAX};
    atomic_store(&servers, 0);
    size_t free0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    size_t big0 = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    size_t free1 = 0, big1 = 0;
    for (int i = 0; i < n; i++) {
        once(by_hand, &t);
        if (i == 0) {
            free1 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
            big1 = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
        }
    }
    printf("cycles %s: %d of %d started, server ran %d, stopped by itself for Wi-Fi off %d, "
           "turned off by hand %d, ended %d, on to gone %lld to %lld ms; heap before %u %u, after "
           "the first %u %u, after the last %u %u; unused stack server %u of %d, portal %u of %d\n",
           by_hand ? "hand" : "wait", t.started, n, atomic_load(&servers), t.wifi_off, t.by_hand,
           t.ended, t.ended ? t.shortest / 1000 : 0, t.ended ? t.longest / 1000 : 0,
           (unsigned)free0, (unsigned)big0, (unsigned)free1, (unsigned)big1,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
           atomic_load(&server_unused), SERVER_STACK, atomic_load(&portal_unused), PORTAL_STACK);
}
#endif

/* --- Commands --- */

static void guard(void)
{
    wifi_facts_t *w = heap_caps_calloc(1, sizeof *w, MALLOC_CAP_INTERNAL);
    if (w)
        wifi_facts(w);
    printf("guard: %d opens for writing made read-only, %d flash writes refused%s%s; Wi-Fi in "
           "settings %s, known %d, joins %d, state %d; main task unused stack %u\n",
           atomic_load(&made_read_only), atomic_load(&refused), *refused_first ? ", first " : "",
           refused_first, wifi_in_settings ? "on" : "off", w ? w->known_count : -1,
           w ? w->joins : -1, w ? w->state : -1, (unsigned)uxTaskGetStackHighWaterMark(NULL));
    heap_caps_free(w);
}

static void command(char *line)
{
    unsigned code, held;
    int n;
    char how[8];
    if (sscanf(line, "p %u %u", &code, &held) == 2) {
        screen_key((os_key_t){(uint16_t)code, (uint8_t)held, OS_PRESS});
        screen_key((os_key_t){(uint16_t)code, (uint8_t)held, OS_RELEASE});
    } else if (!strcmp(line, "heap")) {
        printf("heap %u %u\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
               heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    } else if (sscanf(line, "cycles %d %7s", &n, how) == 2) {
#ifdef PORTAL
        cycles(n, !strcmp(how, "hand"));
#else
        printf("cycles: no portal in this build\n");
#endif
    } else if (!strcmp(line, "guard")) {
        guard();
    }
}

/* --- Start --- */

static void app(int i, const char *language, shell_app_t *out)
{
    const os_package_t *p = catalog_app(apps_catalog(), i);
    out->name = catalog_name(p, language);
    out->english = p->name;
    out->icon = p->icon ? (const uint8_t *)p + p->icon : NULL;
    out->group = os_package_group(p) == OS_GROUP_GAMES ? SHELL_GAMES : 0;
    out->id = p->id;
}

/* The settings partition opens; nothing is written to it. A device in its first start is taken as
 * past it by the wrap of settings_load above. */
static bool set_up(void)
{
    return nvs_flash_init_partition("settings") == ESP_OK;
}

static bool installed(const char *id)
{
    const catalog_t *c = apps_catalog();
    for (int i = 0; i < c->count; i++)
        if (!strcmp(catalog_app(c, i)->id, id))
            return true;
    return false;
}

void app_main(void)
{
    slots_start();
    apps_start();
    bool ready = set_up();
    static shell_config_t config;
    config = (shell_config_t){
        .app = app, .count = apps_catalog()->count, .version = "test", .radios = true};
    if (ready)
        screen_start(&config);
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 1024, .rx_buffer_size = 256};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    usb_serial_jtag_vfs_use_driver();
    if (!ready) {
        printf("portal-test: not set up\n");
        for (;;)
            vTaskDelay(portMAX_DELAY);
    }
    printf("portal-test: ready, %s, clock %s\n",
#ifdef PORTAL
           "with the portal",
#else
           "without the portal",
#endif
           installed("clock") ? "installed" : "missing");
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
