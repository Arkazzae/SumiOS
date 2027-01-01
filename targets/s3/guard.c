/* The hang guard on the board. Its first stage is an interrupt on the
 * CPU's NMI, which PS.INTLEVEL does not hold back. Whether INTENABLE does
 * is not verified on the chip, so its bit is set too: idle.S keeps it but
 * for the 4 ms it may wait. The handler there notes the address and
 * restarts. If the CPU cannot even do that, the
 * second stage resets the digital core half a second later and the next
 * start knows the cause, the app and the uptime from RTC memory.
 *
 * The loader's marks stay as they are. By now the start is confirmed and
 * the pending flag cleared, so it picks this system again, until it has
 * counted three stops in a row (boot/loader/trial.h). */
#include "guard.h"
#include "g0.h"
#include "core1.h"
#include "boot/loader/trial.h"
#include "card/sd.h"

#ifdef __XTENSA__
#include "clock.h"
#include "update/ota.h"
#if S3_WIFI_TX
#include "radio/silence.h"
#endif
#include "vendor/on.h"
#if S3_VENDOR_ON
#include "vendor/port_s3.h"
#endif
#if S3_BLE_TX
#include "ble/silence.h"
#endif

#define REG(a) (*(volatile uint32_t *)(a))
#define RTC_OPTIONS REG(0x60008000)
#define RESET_CAUSE (REG(0x60008038) & 63)
#define TG0_WDT_ROUTE REG(0x600c20d0) /* Interrupt matrix, CPU 0. */
enum { NMI = 14, WDT_INT = 1 << 2, INTERRUPT = 1, RESET_CORE = 3 };
/* DBREAKC for stores into a block of 64 bytes: bit 31 is the stores, and a
 * mask of 0 in bits 5:0 leaves the six low bits of the address out of the
 * comparison (ESP-IDF v6.1.1, components/xtensa/include/xtensa/corebits.h:127
 * and :131, the mask in components/xtensa/include/xt_utils.h:167). */
#define DBREAKC_STORE_64 0x80000000u

extern const char idle_vectors[];

static inline uint32_t s3_guard_cycles(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

static inline uint32_t s3_guard_per_ms(void)
{
    return s3_ticks_us * 1000u;
}

static inline __attribute__((always_inline)) void s3_guard_unwatch(void)
{
    __asm__ volatile ("wsr.dbreakc0 %0; isync" :: "a"(0) : "memory");
}

/* A store into the guard raises the debug exception before it happens. The
 * chip takes it only below interrupt level 6 (XCHAL_DEBUGLEVEL, ESP-IDF
 * v6.1.1, components/xtensa/esp32s3/include/xtensa/config/core-isa.h:415).
 * The system runs at PS.INTLEVEL 5 from start.S on. s3_idle_until waits at 2
 * and comes back to 5, and the window handlers are at 3, so the watch holds
 * everywhere but in the fault handler, which runs at 7. */
void s3_guard_watch(void)
{
    extern uint32_t stack_guard[];
    __asm__ volatile ("wsr.dbreaka0 %0; wsr.dbreakc0 %1; isync"
                      :: "a"(stack_guard), "a"(DBREAKC_STORE_64) : "memory");
}

unsigned s3_stack_used(void)
{
    extern uint32_t stack_guard[], stack_top[];
    return s3_stack_depth(stack_guard + 16, stack_top);
}

void s3_guard_boot(void)
{
    /* A watch left from before would stop the fill of the guard. */
    s3_guard_unwatch();
    s3_crash_boot(RESET_CAUSE, OTA_RUNNING->resident.digest[0], OTA_RUNNING->version);
    __asm__ volatile ("wsr.vecbase %0; rsync" :: "a"(idle_vectors) : "memory");
}

void s3_guard_start(void)
{
    /* The timer counts the APB clock: 40 MHz from the crystal, 80 MHz
     * from the PLL, divided down to 1 or 2 ticks a millisecond. */
    uint32_t ticks = s3_ticks_us == 40 ? 1 : 2;
    TG0_WDT_ROUTE = NMI;
    S3_TG0(0x64) = S3_WDT_KEY;
    S3_TG0(0x48) = 0;
    S3_TG0(0x4c) = (uint32_t)S3_WDT_DIV << 16;
    S3_TG0(0x50) = S3_GUARD_LIMIT * ticks;
    S3_TG0(0x54) = S3_GUARD_GRACE * ticks;
    S3_TG0(0x7c) = WDT_INT;
    S3_TG0(0x70) |= WDT_INT;
    S3_TG0(0x48) = (1u << 31) | ((uint32_t)INTERRUPT << 29) | (RESET_CORE << 27) | (7u << 15) | (7u << 18);
    S3_TG0(0x60) = 1;
    S3_TG0(0x64) = 0;
    uint32_t enabled;
    __asm__ volatile ("rsr.intenable %0" : "=a"(enabled));
    enabled |= 1u << NMI;
    __asm__ volatile ("wsr.intenable %0; rsync" :: "a"(enabled));
    s3_guard_passed(&S3_KEPT->run, s3_guard_cycles(), S3_KEPT->run.ms);
    S3_KEPT->run.guarded = true;
}

/* The whole digital core, as from a watchdog. RTC memory stays. */
__attribute__((noreturn)) static void reset_core(void)
{
    /* Not for the loader or the next image to meet, whose guard may lie
     * elsewhere. */
    s3_guard_unwatch();
    RTC_OPTIONS |= 1u << 31;
    for (;;) {}
}

/* First of all, whatever comes next. */
static inline __attribute__((always_inline)) void off_the_air(void)
{
    s3_core1_stop(S3_CORE1_ANY); /* It may be sending a picture (send.c). */
#if S3_WIFI_TX
    s3_wifi_silence(S3_SYSCON);
#endif
#if S3_VENDOR_ON
    /* With CPU1 in reset: its driver would take the modem out of its own again. */
    vp_stop();
    REG(0x60026018) |= 0x2a1f; /* SYSCON_WIFI_RST_EN, as in vendor/across.c */
#endif
#if S3_BLE_TX
    s3_ble_silence(S3_SYSCON);
#endif
}

void s3_restart(void)
{
    off_the_air();
    *S3_STOPS = s3_stops_word(S3_WANTED);
    reset_core();
}

/* From idle.S on a fresh stack, with everything masked. Never returns. */
__attribute__((noreturn)) void s3_fault(unsigned kind, uint32_t pc, uint32_t caller, uint32_t cause,
                                        uint32_t address);
void s3_fault(unsigned kind, uint32_t pc, uint32_t caller, uint32_t cause, uint32_t address)
{
    off_the_air();
    s3_fault_record(s3_fault_kind(kind, cause), pc, caller, cause, address);
    reset_core();
}

void s3_fault_stop(unsigned why)
{
    s3_fault(S3_CRASH_STOP, 0, 0, why, 0);
}
#endif

bool s3_guard_on(void)
{
    return S3_KEPT->run.guarded;
}

void s3_guard_pass(uint32_t now)
{
    s3_guard_passed(&S3_KEPT->run, s3_guard_cycles(), now);
    if (!s3_guard_on())
        return;
    s3_watchdog_progress();
    if (now >= S3_STOPS_AGE)
        *S3_STOPS = s3_stops_word(0);
}

void s3_guard_working(void)
{
    if (s3_guard_on() && s3_guard_earned(&S3_KEPT->run, s3_guard_cycles(), s3_guard_per_ms()))
        s3_watchdog_progress();
}

/* Every sector of the card (card/blocks.h), linked with --wrap. Counting
 * the free clusters of a large card alone reads for over a minute. */
bool __real_blocks_read(uint32_t lba, uint8_t bytes[SD_BYTES]);
bool __wrap_blocks_read(uint32_t lba, uint8_t bytes[SD_BYTES]);
bool __wrap_blocks_read(uint32_t lba, uint8_t bytes[SD_BYTES])
{
    s3_guard_working();
    bool resume = s3_g0_leave();
    bool ok = __real_blocks_read(lba, bytes);
    if (resume)
        s3_g0_enter();
    return ok;
}

bool __real_blocks_write(uint32_t lba, const uint8_t bytes[SD_BYTES]);
bool __wrap_blocks_write(uint32_t lba, const uint8_t bytes[SD_BYTES]);
bool __wrap_blocks_write(uint32_t lba, const uint8_t bytes[SD_BYTES])
{
    s3_guard_working();
    bool resume = s3_g0_leave();
    bool ok = __real_blocks_write(lba, bytes);
    if (resume)
        s3_g0_enter();
    return ok;
}

bool __real_blocks_write_run(uint32_t lba, const uint8_t *bytes, unsigned count);
bool __wrap_blocks_write_run(uint32_t lba, const uint8_t *bytes, unsigned count);
bool __wrap_blocks_write_run(uint32_t lba, const uint8_t *bytes, unsigned count)
{
    s3_guard_working();
    bool resume = s3_g0_leave();
    bool ok = __real_blocks_write_run(lba, bytes, count);
    if (resume)
        s3_g0_enter();
    return ok;
}
