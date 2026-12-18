/* The start of SumiOS, timed from the reset to its first picture. run.py reads the "info" lines.
 *
 * main/main.c runs as it is. The linker hands its steps to the wrappers below, which note the time
 * of the RTC timer. That timer goes on through a restart, so the time noted just before esp_restart
 * is the zero of the next start. Each start ends when its first picture is on the wire, before the
 * screens read or write anything of their own, and restarts at once. After ROUNDS starts the last
 * one prints the times and waits.
 *
 * The start has nothing to write to flash: the slot is started as kept, and the settings are never
 * reached. The list of apps would write only to take away the older of two copies of one app, which
 * the system in slot A has done at its own start. The linker sends every write and erase of a
 * partition to the wrappers at the end, which refuse it and fail the test.
 *
 * Built with PAD_KB, the image holds that many KB more of constants that nothing reads. */
#include <inttypes.h>
#include <stdio.h>

#include "board/panel.h"
#include "esp_attr.h"
#include "esp_log_timestamp.h"
#include "esp_partition.h"
#include "esp_private/startup_internal.h"
#include "esp_rtc_time.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "system/screen.h"

#ifndef PAD_KB
#define PAD_KB 0
#endif

enum { ROUNDS = 5, MAGIC = 0x53544152 };

/* The steps, in the order they happen. The first is the app's own first code after the bootloader,
 * once it has set the clocks. */
enum { ENTRY, MAIN, SLOTS, APPS, SCREEN, PANEL, AWAKE, PICTURE, SENT, POINTS };

static const char *const names[POINTS] = {
    "app entry",        "app_main",          "slots_start done",
    "apps_start done",  "screen_start done", "panel_start called",
    "panel_start done", "picture handed",    "picture sent",
};

/* Kept through a restart. */
static RTC_NOINIT_ATTR struct {
    uint32_t magic, rounds;
    uint64_t zero; /* esp_rtc_get_time_us just before the restart, 0 for none. */
    uint32_t us[ROUNDS][POINTS];
    int64_t rtc_us, timer_us; /* From app_main to the picture by both clocks, all rounds. */
    uint32_t log_ms;          /* What the log's time stamp said at app_main, all rounds. */
} record;

#if PAD_KB
static const uint8_t pad[PAD_KB * 1024] = {1};
#endif

static uint32_t now[POINTS];
static int64_t timer_main;
static uint32_t log_main;
static int left = -1; /* Columns of the first picture still to hand over, -1 before it starts. */

void __real_app_main(void);
void __real_slots_start(void);
void __real_apps_start(void);
void __real_screen_start(const shell_config_t *config);
void __real_panel_start(void);
void __real_panel_window(int x, int columns);
void __real_panel_send(int columns);

static void note(int point)
{
    now[point] = (uint32_t)(esp_rtc_get_time_us() - record.zero);
}

static void restart(void)
{
    record.zero = esp_rtc_get_time_us();
    esp_restart();
}

/* Tenths of a millisecond. */
static void print_ms(const char *before, uint32_t us)
{
    printf("%s%" PRIu32 ".%" PRIu32, before, us / 1000, us / 100 % 10);
}

static void report(void)
{
    for (int r = 0; r < ROUNDS; r++) {
        printf("info start round %d: ms", r + 1);
        for (int p = 0; p < POINTS; p++)
            print_ms(" ", record.us[r][p]);
        printf("\n");
    }
    for (int p = 0; p < POINTS; p++) {
        uint32_t sum = 0, low = UINT32_MAX, high = 0;
        for (int r = 0; r < ROUNDS; r++) {
            uint32_t t = record.us[r][p];
            sum += t;
            low = t < low ? t : low;
            high = t > high ? t : high;
        }
        printf("info start %s:", names[p]);
        print_ms(" mean ", sum / ROUNDS);
        print_ms(" ms, from ", low);
        print_ms(" to ", high);
        printf("\n");
    }
    int64_t ppm = (record.rtc_us - record.timer_us) * 1000000 / record.timer_us;
    printf("info start clock: from app_main to the picture the RTC timer counted %" PRId64
           " us, the system timer %" PRId64 " us, %+" PRId64 " ppm\n",
           record.rtc_us, record.timer_us, ppm);
    /* The log counts the CPU's cycles since its reset, scaled once when the app raised the clock.
     */
    printf("info start log time: %" PRIu32 " ms at app_main by the log's own clock\n",
           record.log_ms / ROUNDS);
#if PAD_KB
    printf("info start padding: %d KB at %p\n", PAD_KB, (const void *)pad);
#else
    printf("info start padding: none\n");
#endif
    printf("start: done, %d rounds\n", ROUNDS);
}

/* The first picture is on the wire: keep this start and begin the next, or report. */
static void finish(void)
{
    for (int p = 0; p < POINTS; p++)
        record.us[record.rounds][p] = now[p];
    record.rtc_us += now[SENT] - now[MAIN];
    record.timer_us += esp_timer_get_time() - timer_main;
    record.log_ms += log_main;
    if (++record.rounds < ROUNDS)
        restart();
    report();
    for (;;)
        vTaskDelay(portMAX_DELAY);
}

void __wrap_app_main(void)
{
    timer_main = esp_timer_get_time();
    log_main = esp_log_timestamp();
    /* Timed only after a restart of ours. The first start after writing comes from the USB port,
     * so does one that run.py may cause in between: both begin again. */
    if (esp_reset_reason() != ESP_RST_SW || record.magic != MAGIC || !record.zero ||
        record.rounds >= ROUNDS) {
        record.magic = MAGIC;
        record.rounds = 0;
        record.rtc_us = record.timer_us = 0;
        record.log_ms = 0;
        restart();
    }
    note(MAIN);
    now[ENTRY] = (uint32_t)(g_startup_time - record.zero);
    __real_app_main();
}

void __wrap_slots_start(void)
{
    __real_slots_start();
    note(SLOTS);
}

void __wrap_apps_start(void)
{
    __real_apps_start();
    note(APPS);
}

void __wrap_screen_start(const shell_config_t *config)
{
    __real_screen_start(config);
    note(SCREEN);
}

void __wrap_panel_start(void)
{
    note(PANEL);
    __real_panel_start();
    note(AWAKE);
}

void __wrap_panel_window(int x, int columns)
{
    if (left < 0)
        left = columns;
    __real_panel_window(x, columns);
}

void __wrap_panel_send(int columns)
{
    __real_panel_send(columns);
    if (left > 0 && (left -= columns) <= 0) {
        note(PICTURE);
        panel_wait();
        note(SENT);
        finish();
    }
}

static esp_err_t refuse(const esp_partition_t *partition, const char *what, size_t at, size_t size)
{
    printf("FAIL start: it tried to %s %u bytes at 0x%x of `%s`, refused\n", what, (unsigned)size,
           (unsigned)at, partition->label);
    return ESP_ERR_NOT_ALLOWED;
}

esp_err_t __wrap_esp_partition_write(const esp_partition_t *partition, size_t at, const void *from,
                                     size_t size)
{
    return refuse(partition, "write", at, size);
}

esp_err_t __wrap_esp_partition_write_raw(const esp_partition_t *partition, size_t at,
                                         const void *from, size_t size)
{
    return refuse(partition, "write", at, size);
}

esp_err_t __wrap_esp_partition_erase_range(const esp_partition_t *partition, size_t at, size_t size)
{
    return refuse(partition, "erase", at, size);
}
