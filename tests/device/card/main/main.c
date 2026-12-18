/* Raw reads from the microSD card through the SDK's driver, in calls of 1 to 128 sectors. run.py
 * reads the result lines: "ok" and "FAIL" are checks, "info" are measurements.
 *
 * It writes one file of 1 MB in /sumios-test, which must not exist before or must be one an
 * earlier run left, reads the sectors under that file straight from the card, checks every word,
 * and removes the file and the folder again. No other sector of the card is read, and nothing on it
 * is named in the log. The sound chip is never switched on. */
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "board/card.h"
#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "driver/sdspi_host.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define ROOT  "/sumios-test"
#define OWNER ROOT "/owner"
#define DATA  ROOT "/raw.bin"
#define MHZ   240

enum {
    MB = 1 << 20,
    SECTOR = 512,
    SECTORS = MB / SECTOR,
    LARGEST = 128,
    BUFFER = LARGEST * SECTOR + 4, /* And one byte more for the unaligned reads. */
    REPEAT = 100,
};

static const char mark[] = "Made by the card test of SumiOS.\n";
static const int counts[] = {1, 8, 32, 128};

static int failed;
static sdmmc_card_t card;
static FATFS fs;
static FIL fil;
static uint8_t *buffer; /* BUFFER bytes, DMA-capable. */

static bool check(bool ok, const char *name, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    printf("%s %s: ", ok ? "ok  " : "FAIL", name);
    vprintf(format, args);
    printf("\n");
    va_end(args);
    failed += !ok;
    return ok;
}

static void info(const char *name, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    printf("info %s: ", name);
    vprintf(format, args);
    printf("\n");
    va_end(args);
}

static uint32_t pattern(uint32_t at)
{
    return at * 2654435761u;
}

/* Whether ROOT is a folder that an earlier run made: OWNER holds exactly `mark`. */
static bool ours(void)
{
    char text[sizeof mark];
    UINT n = 0;
    if (f_open(&fil, OWNER, FA_READ) != FR_OK)
        return false;
    f_read(&fil, text, sizeof text, &n);
    f_close(&fil);
    return n == sizeof mark - 1 && !memcmp(text, mark, n);
}

/* ROOT made or found, and DATA written with `pattern` of its offsets. */
static bool prepare(void)
{
    FILINFO about;
    UINT n;
    FRESULT r = f_stat(ROOT, &about);
    if (r == FR_OK) {
        if (!check(ours(), "card folder", "%s",
                   ours() ? ROOT " left by an earlier run, used again"
                          : ROOT " is somebody else's: nothing is done"))
            return false;
    } else if (!check(r == FR_NO_FILE && f_mkdir(ROOT) == FR_OK &&
                          f_open(&fil, OWNER, FA_CREATE_ALWAYS | FA_WRITE) == FR_OK &&
                          f_write(&fil, mark, sizeof mark - 1, &n) == FR_OK &&
                          f_close(&fil) == FR_OK,
                      "card folder", "made " ROOT)) {
        return false;
    }
    bool ok = f_open(&fil, DATA, FA_CREATE_ALWAYS | FA_WRITE) == FR_OK;
    for (uint32_t at = 0; ok && at < MB; at += LARGEST * SECTOR) {
        for (uint32_t i = 0; i < LARGEST * SECTOR; i += 4)
            *(uint32_t *)(buffer + i) = pattern(at + i);
        ok = f_write(&fil, buffer, LARGEST * SECTOR, &n) == FR_OK && n == LARGEST * SECTOR;
    }
    ok = f_close(&fil) == FR_OK && ok;
    return check(ok, "card file", "1 MB written");
}

/* The first sector of DATA, or 0 when its clusters do not follow each other. */
static LBA_t locate(void)
{
    if (f_open(&fil, DATA, FA_READ) != FR_OK)
        return 0;
    uint32_t bytes = fs.csize * SECTOR, first = 0;
    bool row = true;
    for (uint32_t k = 0; k < MB / bytes; k++) {
        /* After a seek into a cluster, FatFs holds that cluster. */
        f_lseek(&fil, k * bytes + 1);
        first = k ? first : fil.clust;
        row &= fil.clust == first + k;
    }
    f_close(&fil);
    check(row, "card clusters", "%" PRIu32 " of %u sectors each, %s", MB / bytes, fs.csize,
          row ? "one after another" : "not in a row: raw reads are left out");
    return row ? fs.database + (LBA_t)(first - 2) * fs.csize : 0;
}

/* Reads all of DATA in calls of `count` sectors into the buffer at `skew`, and checks it. */
static void raw(LBA_t first, int count, int skew, double *us_per_call)
{
    uint8_t *to = buffer + skew;
    int64_t spent = 0;
    int wrong = 0, errors = 0;
    for (int s = 0; s < SECTORS; s += count) {
        int64_t start = esp_timer_get_time();
        esp_err_t e = sdmmc_read_sectors(&card, to, first + (size_t)s, (size_t)count);
        spent += esp_timer_get_time() - start;
        errors += e != ESP_OK;
        for (int i = 0; i < count * SECTOR; i += 4) {
            uint32_t word;
            memcpy(&word, to + i, 4);
            wrong += word != pattern((uint32_t)(s * SECTOR + i));
        }
    }
    int calls = SECTORS / count;
    *us_per_call = (double)spent / calls;
    char name[48];
    snprintf(name, sizeof name, "card raw %d%s", count, skew ? " unaligned" : "");
    check(!errors && !wrong, name,
          "%7.0f us a call, %5.1f us a sector, %4" PRId64 " KB/s; %d errors, %d words wrong",
          *us_per_call, *us_per_call / count, (int64_t)MB * 1000000 / 1024 / spent, errors, wrong);
}

/* What the driver does around the wire: a status command, the check sum and the copy of a
 * sector. */
static void parts(void)
{
    int64_t start = esp_timer_get_time();
    for (int i = 0; i < REPEAT; i++)
        sdmmc_get_status(&card);
    info("card status command", "%.1f us, sent after every read",
         (double)(esp_timer_get_time() - start) / REPEAT);
    volatile uint16_t sum = 0;
    uint32_t t = esp_cpu_get_cycle_count();
    for (int i = 0; i < REPEAT; i++)
        sum += esp_rom_crc16_be(UINT16_MAX, buffer, SECTOR);
    t = esp_cpu_get_cycle_count() - t;
    info("card check sum", "%" PRIu32 " cycles, %.1f us for 512 bytes", t / REPEAT,
         (double)t / REPEAT / MHZ);
    t = esp_cpu_get_cycle_count();
    for (int i = 0; i < REPEAT; i++)
        memcpy(buffer + SECTOR, buffer, SECTOR);
    t = esp_cpu_get_cycle_count() - t;
    info("card copy", "%" PRIu32 " cycles, %.1f us for 512 bytes", t / REPEAT,
         (double)t / REPEAT / MHZ);
    int khz = 0;
    sdspi_host_get_real_freq(card.host.slot, &khz);
    info("card clock", "%d kHz: a block of 512 bytes and its check sum take %.1f us on the wire",
         khz, khz ? 514 * 8 * 1000.0 / khz : 0);
}

/* Time per call against sectors per call, by least squares. */
static void fit(const double *us)
{
    int n = sizeof counts / sizeof *counts;
    double mx = 0, my = 0, sxy = 0, sxx = 0;
    for (int i = 0; i < n; i++) {
        mx += counts[i] / (double)n;
        my += us[i] / n;
    }
    for (int i = 0; i < n; i++) {
        sxy += (counts[i] - mx) * (us[i] - my);
        sxx += (counts[i] - mx) * (counts[i] - mx);
    }
    double per_sector = sxy / sxx;
    info("card raw fit", "%.0f us a call and %.1f us a sector, %.0f KB/s at most",
         my - per_sector * mx, per_sector, SECTOR * 1000000.0 / 1024 / per_sector);
}

static void cleanup(void)
{
    f_unlink(DATA);
    f_unlink(OWNER);
    FILINFO about;
    check(f_unlink(ROOT) == FR_OK && f_stat(ROOT, &about) == FR_NO_FILE, "card cleanup",
          ROOT " is gone");
}

static void run(void *unused)
{
    buffer = heap_caps_malloc(BUFFER, MALLOC_CAP_DMA);
    if (check(buffer && card_start(&card), "card start", "a card answers")) {
        ff_diskio_register_sdmmc(0, &card);
        if (check(f_mount(&fs, "", 1) == FR_OK, "card mount", "FAT found") && prepare()) {
            LBA_t first = locate();
            if (first) {
                double us[sizeof counts / sizeof *counts], skewed;
                for (size_t i = 0; i < sizeof counts / sizeof *counts; i++)
                    raw(first, counts[i], 0, &us[i]);
                fit(us);
                raw(first, 32, 1, &skewed);
            }
            parts();
            cleanup();
        }
        f_mount(NULL, "", 0);
        ff_diskio_register(0, NULL);
        card_stop(&card);
    }
    heap_caps_free(buffer);
    printf("card: done, %d failed\n", failed);
    vTaskDelete(NULL);
}

void app_main(void)
{
    /* Like an app: in its own task on core 1. */
    xTaskCreatePinnedToCore(run, "test", 8192, NULL, 4, NULL, 1);
}
