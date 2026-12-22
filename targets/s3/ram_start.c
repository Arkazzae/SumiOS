/* The system's first work, from start.S: the cache sizes that leave it the
 * new RAM ranges, then zeroes in the planned buffers (ram_start.h). All of it
 * runs from internal RAM and reads no constant from flash, as the caches are
 * off in the middle of it. The build checks that on the linked image
 * (ramcheck.py). Then the code of SRAM0, which the smaller instruction cache
 * leaves free, is copied there. Until that is done everything here runs from
 * the window, which the build checks too.
 *
 * The loader is not asked to do this: its bytes stay, and an update brings
 * the sizes along with the system that needs them. */
#include "ram_start.h"
#include "crash.h"
#include "guard.h"
#include "update/ota.h"
#include <string.h>

#ifdef __XTENSA__
#include "boot/uart.h"
#define REG(a) (*(volatile uint32_t *)(a))
#define BARRIER() __asm__ volatile ("memw; isync" ::: "memory")
#endif

extern uint32_t disable_i(void), disable_d(void);
extern void enable_d(uint32_t autoload);
extern void config_i(uint32_t size, uint8_t ways, uint8_t line);
extern void config_d(uint32_t size, uint8_t ways, uint8_t line);

enum { CACHE_STOP = 2, SRAM0_STOP = 3 }; /* After runtime.c's 0 and 1, see s3_fault_stop. */

/* This runs before s3_guard_boot, so the run in RTC memory is still the one
 * before, or rubbish after power-up. The record must not name its app, build
 * or uptime, only this image. s3_crash_boot, which would begin the run, lies
 * in flash. Not inlined, so that resident.list can name it. */
static __attribute__((noinline, noreturn)) void start_failed(const char *line, unsigned why)
{
    emit(line);
    /* The restart resets the UART with whatever it still holds. */
    for (unsigned tries = 100000; (REG(0x6000001c) >> 16 & 1023) && --tries;) {}
    s3_run_t *run = &S3_KEPT->run;
    memset(run, 0, sizeof *run);
    run->build = OTA_RUNNING->resident.digest[0];
    memcpy(run->version, OTA_RUNNING->version, sizeof run->version - 1);
    s3_fault_stop(why);
}

/* Two instructions a word, where start.S needs three. */
static void clear(uint32_t *at, uint32_t words)
{
#ifdef __XTENSA__
    __asm__ volatile ("loopnez %1, 1f\n\t"
                      "s32i.n %2, %0, 0\n\t"
                      "addi.n %0, %0, 4\n"
                      "1:" : "+a"(at) : "a"(words), "a"(0) : "memory");
#else
    while (words--)
        *at++ = 0;
#endif
}

void s3_ram_start(void)
{
    /* Nothing else can touch a cache here: _start masked every interrupt, no
     * DMA has been started since the reset and the second core stays held. */
    disable_i();
    disable_d();
    config_i(0x4000, 8, 32); /* Also enables the instruction cache. */
    config_d(0x8000, 8, 32);
    enable_d(0);
    BARRIER();
    /* Enabled, and not in the larger size. Before this nothing of the new
     * ranges may be touched: a larger cache would own part of them. */
    if ((REG(0x600c4000) & 5) != 1 || (REG(0x600c4060) & 5) != 1) {
        static char line[] = "!cache-mode\n"; /* In .data, not in flash. */
        start_failed(line, CACHE_STOP);
    }
    for (const s3_ram_buffer_t *b = s3_ram_buffers; b->bytes; ++b)
        clear((uint32_t *)b->at, b->bytes / 4);
}

/* SRAM0 has the instruction bus only: it takes and gives whole words. So no
 * memcpy, which the volatile accesses keep the compiler from calling. */
#ifndef SRAM0_PUT
#define SRAM0_PUT(to, word) (*(volatile uint32_t *)(to) = (word))
#define SRAM0_GET(from) (*(volatile uint32_t *)(from))
#endif

/* Each word is read back: code that did not hold must not run. */
static inline __attribute__((always_inline)) void sram0_copy(uint32_t *to, const uint32_t *from,
                                                             uint32_t words)
{
    for (uint32_t i = 0; i < words; ++i) {
        uint32_t word = from[i];
        SRAM0_PUT(to + i, word);
        if (SRAM0_GET(to + i) != word) {
            static char line[] = "!sram0\n";
            start_failed(line, SRAM0_STOP);
        }
    }
}

#ifdef __XTENSA__
void s3_sram0_load(void)
{
    /* boot/sram0.ld. The source is in the mapped payload: the caches are on. */
    extern const uint32_t sram0_source[];
    extern uint32_t sram0_start[], sram0_end[];
    sram0_copy(sram0_start, sram0_source, ((uintptr_t)sram0_end - (uintptr_t)sram0_start) / 4);
    BARRIER();
}
#endif
