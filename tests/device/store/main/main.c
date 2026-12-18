/* The store's part on the device, without a network: run.py sends an index and packages over USB
 * in place of a download, in pieces of the same size, and the device reads, writes and keeps them
 * as the store does. A tone plays meanwhile into a sink that only counts, so the sound chip stays
 * off and its volume at 0. After each 2 KB it says "got" and the next 2 KB may come. One command
 * per line, the bytes after it: index <size>          reads an index of `size` bytes and lists what
 * it offers install <app> <size>  writes app <app> of the index from `size` bytes, fewer for a cut
 *   wrong                 the next install hashes one byte wrong
 *   remove <id>           takes an app away
 *   heap                  free heap and the largest block */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board/audio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "psa/crypto.h"
#include "sumios/app.h"
#include "sumios/system.h"
#include "system/apps.h"
#include "system/listing.h"
#include "system/play.h"

#define CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

enum { PIECE = 512, PACE = 2048, APPS = 8, QUEUE_MS = 59, TONE_MS = 600000 };

static link_app_t offered[APPS];
static int count;
static bool wrong;

static size_t heap(void)
{
    return heap_caps_get_free_size(CAPS);
}

/* The next piece of `size` bytes, of which `done` have come, as much of it as there is. */
static size_t receive(uint8_t *to, size_t done, size_t size)
{
    size_t want = PACE - done % PACE;
    want = want < PIECE ? want : PIECE;
    want = size - done < want ? size - done : want;
    int n = usb_serial_jtag_read_bytes(to, want, pdMS_TO_TICKS(2000));
    if (n <= 0)
        return 0;
    if ((done + n) % PACE == 0 || done + n == size)
        printf("got %u\n", (unsigned)(done + n));
    return (size_t)n;
}

static void index_command(size_t size)
{
    static listing_reader_t r;
    static uint8_t piece[PIECE];
    listing_start(&r, offered, APPS, "en", SUMIOS_API);
    bool going = true;
    for (size_t done = 0; done < size;) {
        size_t n = receive(piece, done, size);
        if (!n)
            break;
        going = going && listing_feed(&r, piece, n);
        done += n;
    }
    count = listing_end(&r);
    printf("index: %d apps\n", count);
    if (count < 0)
        count = 0;
    listing_compare(offered, count, apps_catalog(), SUMIOS_API);
    for (int i = 0; i < count; i++)
        printf("app %s %s %d %s\n", offered[i].id, offered[i].version, offered[i].state,
               offered[i].have[0] ? offered[i].have : "-");
}

static void hash(void *context, const void *bytes, size_t size)
{
    psa_hash_update(context, bytes, size);
}

/* As the store's job does it, with the time in the writing alone. */
static void install_command(int app, size_t size)
{
    static listing_install_t in;
    static psa_hash_operation_t h;
    static uint8_t piece[PIECE];
    if (app < 0 || app >= count) {
        printf("install: no app %d\n", app);
        return;
    }
    const link_app_t *a = &offered[app];
    size_t before = heap();
    uint32_t need, most;
    apps_lock();
    bool room = listing_install_start(&in, apps_writable(), a, &need, &most);
    apps_unlock();
    /* The bytes come anyway. */
    if (!room) {
        for (size_t done = 0, n; done < size && (n = receive(piece, done, size)); done += n) {
        }
        printf("install %s: no room, needs %lu pages, %lu free in a row\n", a->id,
               (unsigned long)need, (unsigned long)most);
        return;
    }
    h = psa_hash_operation_init();
    psa_hash_setup(&h, PSA_ALG_SHA_256);
    in.hash = hash;
    in.context = &h;
    os_tone(440, TONE_MS);
    play_stats_t s;
    play_stats(&s, true);
    int64_t writing = 0, start = esp_timer_get_time();
    bool ok = true;
    for (size_t done = 0; ok && done < size;) {
        size_t n = receive(piece, done, size);
        if (!n)
            break;
        if (wrong && done == 0)
            piece[n - 1] ^= 1;
        int64_t t = esp_timer_get_time();
        apps_lock();
        ok = listing_install_piece(&in, piece, n);
        apps_unlock();
        writing += esp_timer_get_time() - t;
        done += n;
    }
    wrong = false;
    uint8_t digest[32];
    size_t n;
    if (psa_hash_finish(&h, digest, sizeof digest, &n) != PSA_SUCCESS)
        memset(digest, 0, sizeof digest);
    apps_lock();
    const char *why = in.why ? in.why : listing_install_end(&in, a, digest);
    apps_unlock();
    int64_t took = esp_timer_get_time() - start;
    int kept = why ? -1 : catalog_keep(apps_writable(), in.page);
    play_stats(&s, false);
    os_tone(0, 0);
    listing_compare(offered, count, apps_catalog(), SUMIOS_API);
    uint32_t kb = (in.writer.done + 1023) / 1024;
    printf("install %s: %s, %lu bytes in %lld ms, writing %lld us per KB, late %lu, "
           "heap %u then %u, %d apps\n",
           a->id,
           why         ? why
           : kept >= 0 ? "ok"
                       : "not kept",
           (unsigned long)in.writer.done, took / 1000, kb ? writing / kb : 0, (unsigned long)s.late,
           (unsigned)before, (unsigned)heap(), apps_catalog()->count);
}

static void remove_command(const char *id)
{
    catalog_t *c = apps_writable();
    int i = catalog_find(c, id);
    if (i >= 0)
        catalog_forget(c, i);
    printf("remove %s: %s, %d apps\n", id, i >= 0 ? "ok" : "not there", c->count);
}

static void command(char *line)
{
    unsigned size, app;
    char id[17];
    if (sscanf(line, "index %u", &size) == 1)
        index_command(size);
    else if (sscanf(line, "install %u %u", &app, &size) == 2)
        install_command((int)app, size);
    else if (!strcmp(line, "wrong"))
        wrong = true;
    else if (sscanf(line, "remove %16s", id) == 1)
        remove_command(id);
    else if (!strcmp(line, "heap"))
        printf("heap %u %u\n", (unsigned)heap(), (unsigned)heap_caps_get_largest_free_block(CAPS));
}

void app_main(void)
{
    play_silent(QUEUE_MS); /* Before anything can play. */
    audio_volume(0);
    apps_start();
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 1024, .rx_buffer_size = 4096};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    usb_serial_jtag_vfs_use_driver();
    /* The first sound keeps memory for the sound task from now on. */
    os_tone(440, 50);
    vTaskDelay(pdMS_TO_TICKS(200));
    printf("store-test: ready, %d apps\n", apps_catalog()->count);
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
        if (line[0])
            command(line);
    }
}
