/* Runs the device's own update code over the files of a release:
 *
 *     check_release [--from VERSION] [--now SECONDS] FILE.s3u [s3-CHANNEL.json]
 *     check_release [--from VERSION] [--now SECONDS] s3-CHANNEL.json
 *
 * The file goes the way of the card: read and approved, written into the
 * free slot of an empty flash (update/ota.c), then started by the loader
 * (boot/loader/slots.c). With a list, svc/system_update.c looks at the
 * channel and installs what it names, with FILE.s3u for the network. The
 * signature of a list lies next to it, with .sig after its name. A list
 * alone is only looked at. --from is the version that runs before the
 * update. Without --now the clock of this computer says whether a list has
 * expired. Nothing here writes a file or opens a device. */
#if defined SUMIOS_TEST_KEY && !defined CHECK_RELEASE_TEST
#error "The release checker only accepts the device's public release keys"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "app_store.h"
#include "board/keyboard.h"
#include "boot/loader/slots.h"
#include "fiber.h"
#include "freertos/task.h"
#include "net.h"
#include "release_apps.h" /* the place of the apps partition, as the loader pins it */
#include "radio/radio.h"
#include "svc.h"
#include "system/settings.h"
#include "system_update.h"
#include "update/update.h"

enum { FLASH = 8 << 20, FILE_MAX = OTA_PAGE + OTA_LIMIT };

typedef struct {
    const char *path;
    uint8_t *bytes;
    size_t size;
} input_t;

static input_t image, list, signature;
static uint8_t flash[FLASH];
/* The loader moves the data segment up to 64 KiB below its staging area. */
static uint32_t ram[(SEGMENT_LIMIT + IMAGE_LIMIT) / 4], code[SEGMENT_LIMIT / 4];
static uint32_t *const data = ram + SEGMENT_LIMIT / 4;
static ota_running_t running = {.state = OTA_FACTORY, .slot = OTA_A, .version = "0.0.0-alpha.0"};
static int64_t now;

static int refused(const char *path, const char *why)
{
    fprintf(stderr, "%s: refused, %s\n", path, why);
    return EXIT_FAILURE;
}

/* One byte more than the device takes, so that it refuses a longer file itself. */
static bool load(input_t *in, const char *path, size_t limit)
{
    FILE *f = fopen(path, "rb");
    *in = (input_t){path, malloc(limit + 1), 0};
    if (!f || !in->bytes)
        return false;
    in->size = fread(in->bytes, 1, limit + 1, f);
    bool ok = !ferror(f);
    return !fclose(f) && ok;
}

static const char *base(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

/* ---- Flash ------------------------------------------------------------- */

static bool flash_read(uint32_t at, void *out, unsigned n)
{
    if (at > FLASH || n > FLASH - at)
        return false;
    memcpy(out, flash + at, n);
    return true;
}

static bool flash_program(uint32_t at, const void *bytes, unsigned n)
{
    if (at > FLASH || n > FLASH - at || at % OTA_PAGE + n > OTA_PAGE)
        return false;
    for (unsigned i = 0; i < n; ++i)
        flash[at + i] &= ((const uint8_t *)bytes)[i];
    return true;
}

static bool flash_erase(uint32_t at)
{
    if (at % OTA_SECTOR || at >= FLASH)
        return false;
    memset(flash + at, 0xff, OTA_SECTOR);
    return true;
}

static const ota_io_t io = {flash_read, flash_program, flash_erase};

static int rom_read(uint32_t at, uint32_t *out, int32_t n)
{
    return n < 0 || !flash_read(at, out, (unsigned)n);
}

static const uint8_t *map(uint32_t at, uint32_t n)
{
    return at <= FLASH && n <= FLASH - at ? flash + at : NULL;
}

/* ---- What svc/system_update.c asks of the board ------------------------ */

void keyboard_wake(void)
{
}

void wifi_hold(void)
{
}

void wifi_release(void)
{
}

void vTaskDelay(TickType_t ticks)
{
    (void)ticks;
}

void vTaskDelete(TaskHandle_t task)
{
    (void)task;
}

bool svc_store_busy(void)
{
    return false;
}

/* The release checker runs the updater alone, without the boot menu or the card formatter. */
bool s3_home_storage_busy(void)
{
    return false;
}

bool svc_net_online(void)
{
    return true;
}

bool svc_net_clock_set(void)
{
    return true;
}

int64_t svc_utc(void)
{
    return now;
}

s3_fiber_t *s3_fiber_self(void)
{
    return NULL;
}

const settings_t *settings_current(void)
{
    static const settings_t settings = {.wifi = true};
    return &settings;
}

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack, void *arg,
                                   UBaseType_t priority, TaskHandle_t *handle, BaseType_t core)
{
    (void)name, (void)stack, (void)priority, (void)handle, (void)core;
    fn(arg);
    return pdPASS;
}

/* The three files stand for what the network would give. */
download_result_t download(const char *url, uint32_t limit, uint32_t seconds, download_piece_t *piece,
                           void *context)
{
    (void)seconds;
    const char *name = base(url);
    size_t n = strlen(base(list.path));
    const input_t *in = NULL;
    if (!strncmp(name, base(list.path), n) && !strncmp(url, SVC_UPDATE_CHANNELS, sizeof SVC_UPDATE_CHANNELS - 1))
        in = !name[n] ? &list : !strcmp(name + n, ".sig") ? &signature : NULL;
    else if (image.path && !strcmp(name, base(image.path)))
        in = &image;
    if (!in)
        return DOWNLOAD_NOT_FOUND;
    if (in->size > limit)
        return DOWNLOAD_TOO_LARGE;
    for (size_t at = 0; at < in->size; at += 512)
        if (!piece(context, in->bytes + at, in->size - at < 512 ? in->size - at : 512))
            return DOWNLOAD_FAILED;
    return DOWNLOAD_DONE;
}

static int percent(void)
{
    return 100;
}

/* ---- The checks -------------------------------------------------------- */

static bool pass(const ota_io_t *to, const ota_header_t *approved, ota_header_t *header)
{
    ota_stream_t s;
    ota_begin(&s, &running, to, approved);
    for (size_t at = 0; at < image.size; at += 512)
        if (!ota_feed(&s, image.bytes + at, image.size - at < 512 ? image.size - at : 512))
            return false;
    *header = s.header;
    return ota_finish(&s);
}

/* The loader takes the slot that was just written, and its image. */
static bool starts(void)
{
    static const s3_trial_t none;
    ota_running_t next = running;
    const ota_header_t *h = (const ota_header_t *)(const void *)image.bytes;
    return s3_load_slot(&next, &io, rom_read, map, data, code, &none, 0) && next.slot == OTA_B &&
           next.state == OTA_TRIAL && !memcmp(next.version, h->version, sizeof next.version);
}

static int card(void)
{
    ota_header_t header, again;
    memset(flash, 0xff, sizeof flash);
    if (!pass(NULL, NULL, &header))
        return refused(image.path, "the system does not offer it from the card");
    if (!pass(&io, &header, &again))
        return refused(image.path, "it cannot be written into the free slot");
    if (!starts())
        return refused(image.path, "the loader does not start it");
    printf("%s: %s, checked, written and started from the free slot\n", image.path, header.version);
    return EXIT_SUCCESS;
}

static int channel(void)
{
    const svc_update_board_t board = {.io = &io, .running = &running, .built = 1, .battery = percent};
    link_update_t facts = {0};
    memset(flash, 0xff, sizeof flash);
    svc_update_bind(&board);
    if (!strcmp(base(list.path), "s3-test.json"))
        svc_update_test_versions(true);
    else if (!strcmp(base(list.path), "s3-stable.json"))
        svc_update_test_versions(false);
    else
        return refused(list.path, "no device reads a list of this name");
    if (!svc_update_look() || !svc_update_facts(&facts) || facts.state != LINK_UPDATE_FOUND) {
        fprintf(stderr, "%s: refused, the system finds no update (state %d, reason %d)\n", list.path,
                facts.state, facts.why);
        return EXIT_FAILURE;
    }
    if (!image.path) {
        printf("%s: offers %s\n", list.path, facts.version);
        return EXIT_SUCCESS;
    }
    if (!svc_update_install() || !svc_update_facts(&facts) || facts.state != LINK_UPDATE_RESTARTING) {
        fprintf(stderr, "%s: refused, the system does not install what it names (state %d, reason %d)\n",
                list.path, facts.state, facts.why);
        return EXIT_FAILURE;
    }
    if (!starts())
        return refused(list.path, "the loader does not start what it names");
    printf("%s: offers %s, installed and started from the free slot\n", list.path, facts.version);
    return EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
    int at = 1;
    now = time(NULL);
    memcpy(running.apps, release_apps, sizeof running.apps);
    for (; at + 1 < argc && !strncmp(argv[at], "--", 2); at += 2) {
        if (!strcmp(argv[at], "--now"))
            now = strtoll(argv[at + 1], NULL, 10);
        else if (!strcmp(argv[at], "--from") && strlen(argv[at + 1]) < sizeof running.version)
            memcpy(memset(running.version, 0, sizeof running.version), argv[at + 1], strlen(argv[at + 1]));
        else
            break;
    }
    int files = argc - at;
    size_t length = files == 1 ? strlen(argv[at]) : 0;
    bool only_list = length > 5 && !strcmp(argv[at] + length - 5, ".json");
    if (files < 1 || files > 2 || !strncmp(argv[at], "--", 2)) {
        fprintf(stderr, "Usage: check_release [--from VERSION] [--now SECONDS] FILE.s3u [LIST.json]\n");
        return EXIT_FAILURE;
    }
    if (!only_list && !load(&image, argv[at], FILE_MAX))
        return refused(argv[at], "it cannot be read");
    if (only_list || files == 2) {
        const char *path = argv[argc - 1];
        char sig[4096];
        int n = snprintf(sig, sizeof sig, "%s.sig", path);
        if (n < 0 || (size_t)n >= sizeof sig || !load(&list, path, UPDATE_TEXT_MAX) ||
            !load(&signature, sig, UPDATE_SIGNATURE))
            return refused(path, "it or its signature cannot be read");
    }
    if (image.path && card())
        return EXIT_FAILURE;
    return list.path ? channel() : EXIT_SUCCESS;
}
