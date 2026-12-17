/* Runs a test app straight from the `apps` partition: maps its page into the code window, copies
 * its .data, clears its .bss and calls it in a task on core 1. run.py reads the result lines.
 *
 * Every check prints one line that starts with "ok" or "FAIL". A crash restarts the device; the
 * stage it happened in is kept in RTC memory, reported from the crash record at the next start,
 * and the run goes on with the next stage. The last stage crashes on purpose. */
#include <inttypes.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_core_dump.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_mmu_map.h"
#include "esp_partition.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "heap_memory_layout.h"
#include "sdkconfig.h"
#include "spi_flash_mmap.h"
#include "system/slots.h"

#include "app.h"
#include "work.h"

/* The globals window is never part of the heap. */
SOC_RESERVE_MEMORY_REGION(APP_RAM, APP_RAM + APP_RAM_SIZE, app_globals);

extern const uint8_t app_a_start[] asm("_binary_app_A_bin_start");
extern const uint8_t app_a_end[] asm("_binary_app_A_bin_end");
extern const uint8_t app_b_start[] asm("_binary_app_B_bin_start");
extern const uint8_t app_b_end[] asm("_binary_app_B_bin_end");
extern int _heap_start;

/* Pages of `apps`: the two builds, two that are erased and written while an app runs, and the
 * last sector, where run.py leaves a new token for every run. */
enum { PAGE_A = 0, PAGE_B = 1, PAGE_SCRATCH = 3 };
#define SECTOR    0x1000u
#define BLOCK     8192u /* stack of the app task, allocated when it opens */
#define MHZ       240u
#define CRC_FIELD offsetof(struct app_header, crc)

struct image {
    const uint8_t *data;
    uint32_t size;
};

struct job {
    int32_t (*run)(struct job *job);
    enum app_task task;
    struct app_io io;
    int32_t result;
    uint32_t cold, warm;
};

struct state {
    uint32_t token, stage, failed, check;
};

static RTC_NOINIT_ATTR struct state state;

static const esp_partition_t *apps;
static struct app_header head;
static StaticTask_t tcb;
static StaticSemaphore_t done_buffer;
static SemaphoreHandle_t done;
static TaskHandle_t task;
static uint8_t *block;
static volatile uint32_t inside, beats;
static uint8_t pixels_in[1024];
static uint16_t pixels_out[1024];

static void save(void)
{
    state.check = state.token ^ state.stage * 0x9E3779B9u ^ state.failed ^ 0x57A7E5u;
}

static bool saved(void)
{
    return state.check == (state.token ^ state.stage * 0x9E3779B9u ^ state.failed ^ 0x57A7E5u);
}

static void result(bool ok, const char *name, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    printf("%s %s: ", ok ? "ok  " : "FAIL", name);
    vprintf(format, args);
    printf("\n");
    va_end(args);
    if (!ok) {
        state.failed++;
        save();
    }
}

static struct image image(int variant)
{
    if (variant == 'A')
        return (struct image){app_a_start, app_a_end - app_a_start};
    return (struct image){app_b_start, app_b_end - app_b_start};
}

static uint32_t crc32(uint32_t crc, const uint8_t *p, uint32_t n)
{
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = crc >> 1 ^ (0xEDB88320u & -(crc & 1));
    }
    return crc;
}

/* The system side of the table. Each call marks the app as inside the system. */
static void sys_say(const char *format, ...)
{
    inside++;
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    inside--;
}

static uint32_t sys_twice(uint32_t x)
{
    inside++;
    uint32_t y = x * 2;
    inside--;
    return y;
}

static uint32_t sys_call_back(uint32_t (*f)(uint32_t), uint32_t x)
{
    uint32_t at = (uint32_t)f;
    if (at < APP_CODE + sizeof(head) || at >= head.text_end)
        return 0;
    return f(x);
}

static const struct sys sys = {APP_ABI, sys_say, sys_twice, sys_call_back};

static bool install(uint32_t page, struct image app)
{
    uint8_t chunk[256];
    uint32_t at = page * APP_WINDOW;
    for (uint32_t i = 0; i < app.size; i += sizeof(chunk)) {
        uint32_t n = app.size - i < sizeof(chunk) ? app.size - i : sizeof(chunk);
        if (esp_partition_read(apps, at + i, chunk, n) != ESP_OK || memcmp(chunk, app.data + i, n))
            return esp_partition_erase_range(apps, at, APP_WINDOW) == ESP_OK &&
                   esp_partition_write(apps, at, app.data, app.size) == ESP_OK;
    }
    return true;
}

/* Reads the header from flash, before anything is mapped, and checks it against both windows. */
static const char *check_header(uint32_t page)
{
    if (esp_partition_read(apps, page * APP_WINDOW, &head, sizeof(head)) != ESP_OK)
        return "cannot read";
    const struct app_header *h = &head;
    if (h->magic != APP_MAGIC)
        return "not an app";
    if (h->abi != APP_ABI)
        return "other interface version";
    if (h->base != APP_CODE)
        return "linked for another address";
    if (h->size < sizeof(*h) || h->size > APP_WINDOW)
        return "size";
    if (h->text_end <= APP_CODE + sizeof(*h) || h->text_end > APP_CODE + h->size)
        return "code size";
    if (h->entry < APP_CODE + sizeof(*h) || h->entry >= h->text_end)
        return "entry point outside the code";
    if (h->data_load < h->text_end - APP_CODE || h->data_load + h->data_size != h->size)
        return "starting values of .data";
    if (h->data != APP_RAM || h->data_size + h->bss_size > APP_RAM_SIZE)
        return "globals outside the RAM window";
    return NULL;
}

static bool map(uint32_t page)
{
    void *at = NULL;
    uint32_t flash = apps->address + page * APP_WINDOW;
    esp_err_t err = esp_mmu_map_virt(APP_CODE, flash, APP_WINDOW, MMU_TARGET_FLASH0,
                                     MMU_MEM_CAP_EXEC | MMU_MEM_CAP_32BIT, 0, &at);
    if (err != ESP_OK || at != (void *)APP_CODE) {
        result(false, "map", "page %" PRIu32 " gave %s at %p", page, esp_err_to_name(err), at);
        if (err == ESP_OK)
            esp_mmu_unmap(at);
        return false;
    }
    return true;
}

/* Mapping invalidates only the instruction view, so the data view may still hold the previous
 * app's bytes. */
static void forget_constants(void)
{
    esp_cache_msync((void *)APP_CONST, APP_WINDOW,
                    ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
}

static const char *verify(void)
{
    const uint8_t *p = (const uint8_t *)APP_CONST;
    if (memcmp(p, &head, CRC_FIELD))
        return "header in the data view differs from flash";
    static const uint8_t zero[4];
    uint32_t crc = crc32(~0u, p, CRC_FIELD);
    crc = crc32(crc, zero, 4);
    crc = ~crc32(crc, p + CRC_FIELD + 4, head.size - CRC_FIELD - 4);
    if (crc != head.crc)
        return "CRC";
    return NULL;
}

static void load_globals(void)
{
    memcpy((void *)APP_RAM, (const void *)(APP_CONST + head.data_load), head.data_size);
    memset((void *)(APP_RAM + head.data_size), 0, APP_RAM_SIZE - head.data_size);
}

static bool open_app(uint32_t page)
{
    const char *why = check_header(page);
    if (why) {
        result(false, "header", "page %" PRIu32 ": %s", page, why);
        return false;
    }
    if (!map(page))
        return false;
    forget_constants();
    why = verify();
    if (why) {
        result(false, "header", "page %" PRIu32 " after mapping: %s", page, why);
        esp_mmu_unmap((void *)APP_CODE);
        return false;
    }
    load_globals();
    return true;
}

static void close_app(void)
{
    esp_mmu_unmap((void *)APP_CODE);
}

static int32_t run_app(struct job *job)
{
    app_entry *entry = (app_entry *)head.entry;
    return entry(&sys, job->task, &job->io);
}

static void runner(void *arg)
{
    struct job *job = arg;
    job->result = job->run(job);
    xSemaphoreGive(done);
    vTaskSuspend(NULL);
}

/* The task runs at a higher priority than the system's own tasks on core 1, as an app would. */
static bool start(struct job *job)
{
    block = heap_caps_malloc(BLOCK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!block)
        return false;
    xSemaphoreTake(done, 0);
    inside = 0;
    task = xTaskCreateStaticPinnedToCore(runner, "app", BLOCK, job, 5, (StackType_t *)block, &tcb,
                                         1);
    return task != NULL;
}

static bool finish(uint32_t ms)
{
    return xSemaphoreTake(done, pdMS_TO_TICKS(ms)) == pdTRUE;
}

static bool off_core(void)
{
    for (int i = 0; i < 1000; i++) {
        if (xTaskGetCurrentTaskHandleForCore(1) != task)
            return true;
        esp_rom_delay_us(10);
    }
    return false;
}

/* Takes the task down, but only while it is outside the system: then it holds nothing the system
 * needs. If it cannot be, the window must not be unmapped under it, so the device restarts. */
static void stop(void)
{
    if (!task)
        return;
    for (int tries = 0;; tries++) {
        vTaskSuspend(task);
        if (!off_core()) {
            printf("the app still runs after being suspended\n");
            abort();
        }
        if (!inside)
            break;
        if (tries == 100) {
            printf("the app stays inside the system\n");
            abort();
        }
        vTaskResume(task);
        vTaskDelay(1);
    }
    vTaskDelete(task);
    task = NULL;
    heap_caps_free(block);
    block = NULL;
}

static bool run(struct job *job, uint32_t ms)
{
    if (!start(job))
        return false;
    bool ok = finish(ms);
    stop();
    return ok;
}

static bool hello(uint32_t page, int variant)
{
    struct job job = {.run = run_app, .task = APP_HELLO};
    if (!open_app(page))
        return false;
    bool ok = run(&job, 200);
    close_app();
    const char *name = variant == 'A' ? APP_NAME_A : APP_NAME_B;
    uint32_t want = variant == 'A' ? app_identity_a(7) : app_identity_b(7);
    return ok && job.result == 0 && job.io.identity == want && !strcmp(job.io.name, name);
}

static void stage_pages(void)
{
    uint32_t pages = spi_flash_mmap_get_free_pages(SPI_FLASH_MMAP_INST);
    size_t largest = 0;
    esp_mmu_map_get_max_consecutive_free_block_size(MMU_MEM_CAP_EXEC | MMU_MEM_CAP_32BIT,
                                                    MMU_TARGET_FLASH0, &largest);
    result(pages > 0 && largest >= APP_WINDOW, "pages",
           "%" PRIu32 " free instruction pages, largest free block %u KB", pages, largest / 1024);

    uint32_t end = (uint32_t)&_heap_start;
    result(end <= APP_RAM, "window",
           "system globals end at %08" PRIx32 ", app globals %08x..%08x, memory protection %s",
           end, APP_RAM, APP_RAM + APP_RAM_SIZE,
#if CONFIG_ESP_SYSTEM_MEMPROT
           "on"
#else
           "off"
#endif
    );
}

static void check_app(struct job *job)
{
    *job = (struct job){.run = run_app,
                        .task = APP_CHECK,
                        .io = {.num = 0x0123456789ABCDEFull, .den = 1000003, .n = 40}};
    job->result = -100;
    run(job, 1000);
}

static void stage_check(void)
{
    if (!open_app(PAGE_A))
        return;
    result(true, "header", "magic, addresses, sizes and CRC; code %" PRIu32 " bytes, image %" PRIu32
           ", .data %" PRIu32 ", .bss %" PRIu32, head.text_end - APP_CODE, head.size,
           head.data_size, head.bss_size);
    struct job first, again = {0};
    check_app(&first);
    close_app();
    bool reopened = open_app(PAGE_A);
    if (reopened) {
        check_app(&again);
        close_app();
    }
    const struct app_io *io = &first.io;
    if (first.result) {
        result(false, "check", "the app returned %" PRId32, first.result);
        return;
    }

    const char name[] = APP_NAME_A;
    uint32_t sum = 0;
    for (uint32_t i = 0; name[i]; i++)
        sum += (uint8_t)name[i];
    uint32_t at = (uint32_t)io->name;
    result(io->name_len == strlen(name) && io->name_sum == sum && at >= APP_CONST &&
               at < APP_CONST + head.size,
           "strings",
           "length %" PRIu32 ", byte sum %" PRIu32 " (want %u, %" PRIu32 ") at %08" PRIx32,
           io->name_len, io->name_sum, strlen(name), sum, at);

    static const uint8_t table[16] = APP_TABLE_A;
    sum = 0;
    for (uint32_t i = 0; i < 40; i++)
        sum += table[i & 15] * (i + 1);
    result(io->table_sum == sum, "table", "bytes read %" PRIu32 " (want %" PRIu32 ")",
           io->table_sum, sum);
    result(io->pointer == app_identity_a(9), "pointer",
           "call through a pointer in the constants gave %" PRIu32 " (want %" PRIu32 ")",
           io->pointer, app_identity_a(9));
    result(io->global_before == APP_GLOBAL && io->global_after == APP_GLOBAL + 1 && reopened &&
               again.io.global_before == APP_GLOBAL,
           "global", "%" PRIu32 " then %" PRIu32 ", after reopening %" PRIu32 " (want %u)",
           io->global_before, io->global_after, again.io.global_before, APP_GLOBAL);
    result(io->bss_dirty == 0 && io->bss_sum == 4 * 255 * 128 && again.io.bss_dirty == 0, "bss",
           "%" PRIu32 " non-zero bytes at start, %" PRIu32 " after reopening, sum %" PRIu32,
           io->bss_dirty, again.io.bss_dirty, io->bss_sum);
    uint64_t q = io->num / io->den, r = io->num % io->den;
    result(io->quotient == q && io->remainder == r, "division",
           "%" PRIu64 " / %" PRIu64 " = %" PRIu64 " rest %" PRIu64, io->num, io->den,
           io->quotient, io->remainder);
    result(io->copy_sum == io->name_sum, "memcpy", "copied bytes sum to %" PRIu32,
           io->copy_sum);
    result(io->twice == 42 && io->back == app_identity_a(5), "calls",
           "app to system %" PRIu32 " (want 42), system to app %" PRIu32 " (want %" PRIu32 ")",
           io->twice, io->back, app_identity_a(5));
}

static void forget(uint32_t at, uint32_t size, int type)
{
    uint32_t start = at & ~63u, end = (at + size + 63) & ~63u;
    esp_cache_msync((void *)start, end - start, ESP_CACHE_MSYNC_FLAG_DIR_M2C | type);
}

static int32_t time_app(struct job *job)
{
    app_entry *entry = (app_entry *)head.entry;
    job->cold = job->warm = UINT32_MAX;
    for (int i = 0; i < 8; i++) {
        forget(APP_CODE, APP_WINDOW, ESP_CACHE_MSYNC_FLAG_TYPE_INST);
        forget(APP_CONST, APP_WINDOW, ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
        entry(&sys, APP_TIME, &job->io);
        job->cold = job->io.cycles < job->cold ? job->io.cycles : job->cold;
        entry(&sys, APP_TIME, &job->io);
        job->warm = job->io.cycles < job->warm ? job->io.cycles : job->warm;
    }
    return 0;
}

static int32_t time_system(struct job *job)
{
    struct app_io *io = &job->io;
    job->cold = job->warm = UINT32_MAX;
    for (int i = 0; i < 8; i++) {
        forget((uint32_t)work, 128, ESP_CACHE_MSYNC_FLAG_TYPE_INST);
        forget((uint32_t)work_grey, sizeof(work_grey), ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
        for (int warm = 0; warm < 2; warm++) {
            uint32_t start = esp_cpu_get_cycle_count();
            io->value = work(io->dst, io->src, io->n);
            uint32_t cycles = esp_cpu_get_cycle_count() - start;
            uint32_t *best = warm ? &job->warm : &job->cold;
            *best = cycles < *best ? cycles : *best;
        }
    }
    return 0;
}

static void stage_time(void)
{
    for (uint32_t i = 0; i < sizeof(pixels_in); i++)
        pixels_in[i] = (uint8_t)(i * 97 + 13);
    struct app_io io = {.dst = pixels_out, .src = pixels_in, .n = sizeof(pixels_in)};
    struct job in_system = {.run = time_system, .io = io};
    struct job in_app = {.run = time_app, .io = io};
    bool ok = run(&in_system, 1000);
    if (open_app(PAGE_A)) {
        ok = run(&in_app, 1000) && ok;
        close_app();
    } else {
        ok = false;
    }
    ok = ok && in_app.io.value == in_system.io.value;
    uint32_t sw = in_system.warm, sc = in_system.cold, aw = in_app.warm, ac = in_app.cold;
    result(ok && aw * 10 <= sw * 11 && ac * 2 <= sc * 3, "time",
           "1024 pixels, cycles warm %" PRIu32 " in the app, %" PRIu32
           " in the system; cold %" PRIu32 ", %" PRIu32 "; checksums %" PRIu32 ", %" PRIu32,
           aw, sw, ac, sc, in_app.io.value, in_system.io.value);
}

static uint32_t elapsed_ms(int64_t since)
{
    return (uint32_t)((esp_timer_get_time() - since) / 1000);
}

static void stage_flash(void)
{
    struct job idle = {.run = run_app, .task = APP_PAUSE, .io = {.span = MHZ * 500000}};
    struct job busy = {.run = run_app, .task = APP_PAUSE, .io = {.span = MHZ * 3000000}};
    if (!open_app(PAGE_A))
        return;
    bool ok = run(&idle, 2000);

    static uint8_t pattern[SECTOR], back[SECTOR];
    for (uint32_t i = 0; i < SECTOR; i++)
        pattern[i] = (uint8_t)(i * 7 + 3);
    uint32_t page = PAGE_SCRATCH * APP_WINDOW, other = (PAGE_SCRATCH + 1) * APP_WINDOW;
    uint32_t ms[5];
    esp_err_t err = ESP_OK;

    ok = start(&busy) && ok;
    vTaskDelay(pdMS_TO_TICKS(50));
    int64_t began = esp_timer_get_time(), t = began;
    err |= esp_partition_erase_range(apps, page, APP_WINDOW);
    ms[0] = elapsed_ms(t), t = esp_timer_get_time();
    err |= esp_partition_write(apps, page, pattern, SECTOR);
    ms[1] = elapsed_ms(t), t = esp_timer_get_time();
    err |= esp_partition_erase_range(apps, other, SECTOR);
    ms[2] = elapsed_ms(t), t = esp_timer_get_time();
    err |= esp_partition_write(apps, other, pattern, SECTOR);
    ms[3] = elapsed_ms(t);
    ms[4] = elapsed_ms(began);
    ok = finish(6000) && ok;
    stop();
    close_app();

    bool same = true;
    for (uint32_t at = page; at <= other; at += other - page) {
        err |= esp_partition_read(apps, at, back, SECTOR);
        same = same && !memcmp(back, pattern, SECTOR);
    }
    bool answers = hello(PAGE_A, 'A');
    result(ok && err == ESP_OK && same && answers && busy.io.loops > 0, "flash",
           "longest pause %" PRIu32 " us while erasing and writing, %" PRIu32 " us without; "
           "erase 64 KB %" PRIu32 " ms, write 4 KB %" PRIu32 " ms, erase 4 KB %" PRIu32
           " ms, write 4 KB %" PRIu32 " ms, all within %" PRIu32 " of 3000 ms; %" PRIu32
           " loops; written data %s; app %s afterwards",
           busy.io.gap / MHZ, idle.io.gap / MHZ, ms[0], ms[1], ms[2], ms[3], ms[4], busy.io.loops,
           same ? "reads back" : "differs", answers ? "answers" : "does not answer");
}

static uint32_t differing(const uint8_t *view, struct image app)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < app.size; i++)
        n += view[i] != app.data[i];
    return n;
}

static void stage_replace(void)
{
    struct image a = image('A'), b = image('B');
    bool before = hello(PAGE_A, 'A');
    /* Read the whole first build through the data view, so its lines are in the cache. */
    if (!open_app(PAGE_A))
        return;
    uint32_t warm = differing((const uint8_t *)APP_CONST, a);
    close_app();

    bool written = install(PAGE_A, b);
    uint32_t stale = 0, fresh = UINT32_MAX;
    if (written && map(PAGE_A)) {
        stale = differing((const uint8_t *)APP_CONST, b);
        forget_constants();
        fresh = differing((const uint8_t *)APP_CONST, b);
        close_app();
    }
    printf("info replace: before invalidating the data view %" PRIu32 " of %" PRIu32
           " bytes still showed the old build\n",
           stale, b.size);
    bool after = hello(PAGE_A, 'B');
    bool restored = install(PAGE_A, a) && hello(PAGE_A, 'A');
    result(before && warm == 0 && written && fresh == 0 && after && restored, "replace",
           "old build answered %s; rewritten page reads %" PRIu32 " wrong bytes after "
           "invalidating (%" PRIu32 " before); new code and constants %s; old build back %s",
           before ? "yes" : "no", fresh, stale, after ? "yes" : "no", restored ? "yes" : "no");
}

static const char *stop_cycle(void)
{
    static struct job spin;
    spin = (struct job){.run = run_app, .task = APP_SPIN};
    if (!open_app(PAGE_A))
        return "the stuck app did not open";
    if (!start(&spin)) {
        close_app();
        return "the stuck app did not start";
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    volatile uint32_t *alive = spin.io.alive;
    if ((uint32_t)alive < APP_RAM || (uint32_t)alive >= APP_RAM + APP_RAM_SIZE) {
        stop();
        close_app();
        return "no counter in the RAM window";
    }
    uint32_t a = *alive;
    vTaskDelay(pdMS_TO_TICKS(5));
    bool spinning = *alive != a;
    stop();
    a = *alive;
    vTaskDelay(pdMS_TO_TICKS(5));
    bool stopped = *alive == a;
    close_app();
    if (!spinning)
        return "the app did not spin";
    if (!stopped)
        return "the app went on after it was stopped";
    if (!hello(PAGE_B, 'B'))
        return "the next app did not answer";
    return NULL;
}

static void stage_stop(void)
{
    const char *why = stop_cycle();
    vTaskDelay(pdMS_TO_TICKS(10));
    size_t free_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    size_t largest_before = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    uint32_t beats_before = beats, done_cycles = 0;
    int64_t began = esp_timer_get_time();
    for (; !why && done_cycles < 50; done_cycles++)
        why = stop_cycle();
    uint32_t ms = elapsed_ms(began), heartbeat = beats - beats_before;
    vTaskDelay(pdMS_TO_TICKS(10));
    size_t free_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    size_t largest_after = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    result(!why && free_after == free_before && heartbeat * 2 >= ms, "stop",
           "%" PRIu32 " of 50 stuck apps stopped and the next one opened in %" PRIu32
           " ms%s%s; free heap %u then %u, largest block %u then %u; system task ran %" PRIu32
           " times",
           done_cycles, ms, why ? ", then: " : "", why ? why : "", free_before, free_after,
           largest_before, largest_after, heartbeat);
}

static void stage_crash(void)
{
    static struct job crash;
    crash = (struct job){.run = run_app, .task = APP_CRASH, .io = {.n = 0}};
    if (!open_app(PAGE_A))
        return;
    printf("crashing on purpose, the next start reports it\n");
    run(&crash, 2000);
    close_app();
    result(false, "crash", "the app returned %" PRId32 " instead of crashing", crash.result);
}

static void (*const stages[])(void) = {stage_pages,   stage_check, stage_time, stage_flash,
                                       stage_replace, stage_stop,  stage_crash};
static const char *const names[] = {"pages", "check", "time", "flash", "replace", "stop", "crash"};
enum { CRASH = 6, DONE = 7 };

static bool report_crash(const char *name, bool expected)
{
    esp_core_dump_summary_t *s = calloc(1, sizeof(*s));
    if (!s || esp_core_dump_get_summary(s) != ESP_OK) {
        printf("FAIL %s: crashed, but the crash record cannot be read\n", name);
        free(s);
        return false;
    }
    bool in_app = s->exc_pc >= APP_CODE && s->exc_pc < APP_CODE + APP_WINDOW;
    bool ok = expected && in_app && s->ex_info.exc_vaddr == 0;
    printf("%s %s: %scrash in task %s, pc %08" PRIx32 ", cause %" PRIu32 ", address %08" PRIx32
           ", backtrace",
           ok ? "ok  " : "FAIL", name, expected ? "" : "unexpected ", s->exc_task, s->exc_pc,
           s->ex_info.exc_cause, s->ex_info.exc_vaddr);
    for (uint32_t i = 0; i < s->exc_bt_info.depth && i < 16; i++)
        printf(" %08" PRIx32, s->exc_bt_info.bt[i]);
    printf("%s\n", s->exc_bt_info.corrupted ? " (corrupted)" : "");
    free(s);
    return ok;
}

static void heartbeat(void *unused)
{
    for (;;) {
        beats++;
        vTaskDelay(1);
    }
}

void app_main(void)
{
    slots_start();
    done = xSemaphoreCreateBinaryStatic(&done_buffer);
    apps = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "apps");
    uint32_t token = 0;
    if (!apps || esp_partition_read(apps, apps->size - SECTOR, &token, 4) != ESP_OK) {
        printf("FAIL setup: no apps partition\nwindow: done, 1 failed\n");
        return;
    }
    if (!saved() || state.token != token || state.stage > DONE) {
        state = (struct state){.token = token};
        save();
    }
    xTaskCreatePinnedToCore(heartbeat, "beat", 2048, NULL, 2, NULL, 0);
    if (!install(PAGE_A, image('A')) || !install(PAGE_B, image('B'))) {
        printf("FAIL setup: cannot write the apps to flash\nwindow: done, 1 failed\n");
        return;
    }

    bool crashed = esp_core_dump_image_check() == ESP_OK;
    if (state.stage == CRASH && crashed) {
        state.stage = DONE;
        save();
    } else if (crashed && state.stage < DONE) {
        report_crash(names[state.stage], false);
        state.failed++;
        state.stage++;
        save();
        esp_core_dump_image_erase();
    } else if (state.stage > 0 && state.stage < DONE) {
        /* Repeating the stage could repeat whatever restarted the device. */
        result(false, names[state.stage], "the device restarted during this stage, reason %d",
               esp_reset_reason());
        state.stage++;
        save();
    }

    for (; state.stage < DONE; state.stage++) {
        save();
        printf("stage %s\n", names[state.stage]);
        stages[state.stage]();
    }
    save();
    uint32_t failed = state.failed;
    if (crashed) {
        failed += !report_crash("crash", true);
    } else {
        printf("FAIL crash: no crash record in flash\n");
        failed++;
    }
    printf("window: done, %" PRIu32 " failed\n", failed);
}
