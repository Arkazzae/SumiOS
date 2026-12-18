/* SumiOS with its apps folder at /sumios-test/apps on the card, driven over USB by run.py. It
 * starts the screens and then takes one command per line:
 *   p <code> <held>     presses and releases a key
 *   put <name> <size>   writes the `size` bytes after the line to the folder, as file `name`.
 *                       After each 2 KB it says "got" and the next 2 KB may come.
 *   remove <name>       removes a file of the folder
 *   hide / show         renames the folder away and back, as if the card had gone
 *   refresh             the screens read the folder again
 *   list                the apps in flash and the page each starts at
 *   leave               removes /sumios-test and all in it
 * Nothing outside /sumios-test is read or written on the card, so no name of the owner's files
 * reaches the log. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sumios/files.h"
#include "board/audio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "system/apps.h"
#include "system/screen.h"
#include "system/slots.h"

#define TEST   "/sumios-test"
#define FOLDER TEST "/apps"
#define AWAY   TEST "/away"

enum { PACE = 2048 };

static bool put(const char *name, size_t size)
{
    static uint8_t piece[PACE];
    char path[sizeof FOLDER + OS_NAME_MAX + 1];
    snprintf(path, sizeof path, "%s/%s", FOLDER, name);
    os_make_folder(TEST);
    os_make_folder(FOLDER);
    os_file_t *f = os_open(path, OS_WRITE);
    /* The bytes come anyway. */
    bool ok = f;
    for (size_t done = 0; done < size;) {
        size_t want = size - done < PACE ? size - done : PACE;
        int n = usb_serial_jtag_read_bytes(piece, want, pdMS_TO_TICKS(2000));
        if (n <= 0)
            return false;
        ok = ok && os_write(f, piece, (size_t)n);
        done += (size_t)n;
        if (done % PACE == 0 || done == size)
            printf("got %u\n", (unsigned)done);
    }
    return f && os_close(f) && ok;
}

static bool remove_file(const char *folder, const char *name)
{
    char path[sizeof FOLDER + OS_NAME_MAX + 1];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    return os_remove(path);
}

/* Empties a folder of the test, which holds files only. */
static bool empty(const char *folder)
{
    os_entry_t e;
    for (;;) {
        os_folder_t *f = os_folder_open(folder);
        if (!f)
            return os_error() == OS_NOT_FOUND;
        bool more = os_folder_next(f, &e);
        os_folder_close(f);
        if (!more)
            return os_remove(folder);
        if (e.folder || !remove_file(folder, e.name))
            return false;
    }
}

static void list(void)
{
    const catalog_t *c = apps_catalog();
    for (int i = 0; i < c->count; i++) {
        const os_package_t *p = catalog_app(c, i);
        printf("flash %s %s %u\n", p->id, p->version, (unsigned)c->first[i]);
    }
    printf("list: %d apps\n", c->count);
}

static void command(char *line)
{
    static bool quiet;
    char name[48];
    unsigned code, held, size;
    if (sscanf(line, "p %u %u", &code, &held) == 2) {
        /* Silent, whatever the settings say. Before the first key the screens have set the
         * stored volume, and nothing has played, so only the level changes. */
        if (!quiet)
            audio_volume(0);
        quiet = true;
        screen_key((os_key_t){(uint16_t)code, (uint8_t)held, OS_PRESS});
        screen_key((os_key_t){(uint16_t)code, (uint8_t)held, OS_RELEASE});
    } else if (sscanf(line, "put %47s %u", name, &size) == 2) {
        printf("put: %s\n", put(name, size) ? "ok" : "failed");
    } else if (sscanf(line, "remove %47s", name) == 1) {
        printf("remove: %s\n", remove_file(FOLDER, name) ? "ok" : "failed");
    } else if (!strcmp(line, "hide")) {
        printf("hide: %s\n", os_rename(FOLDER, AWAY) ? "ok" : "failed");
    } else if (!strcmp(line, "show")) {
        printf("show: %s\n", os_rename(AWAY, FOLDER) ? "ok" : "failed");
    } else if (!strcmp(line, "refresh")) {
        screen_card();
    } else if (!strcmp(line, "list")) {
        list();
    } else if (!strcmp(line, "leave")) {
        bool ok = empty(FOLDER) && empty(AWAY) && (os_remove(TEST) || os_error() == OS_NOT_FOUND);
        printf("leave: %s\n", ok ? "ok" : "failed");
    }
}

void app_main(void)
{
    slots_start();
    apps_folder(FOLDER);
    apps_start();
    /* Past the first start, or the keys would go to its screens. run.py writes the settings back
     * at the end. */
    nvs_handle_t store;
    if (nvs_flash_init_partition("settings") == ESP_OK &&
        nvs_open_from_partition("settings", "system", NVS_READWRITE, &store) == ESP_OK) {
        nvs_set_u8(store, "done", 1);
        nvs_commit(store);
        nvs_close(store);
    }
    static shell_config_t config;
    config = (shell_config_t){.version = "test"};
    screen_start(&config);
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 1024, .rx_buffer_size = 4096};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    usb_serial_jtag_vfs_use_driver();
    printf("library-test: ready\n");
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
