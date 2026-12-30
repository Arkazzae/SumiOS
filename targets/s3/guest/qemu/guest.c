/* A guest for the emulator: it says what it finds at its first instruction,
 * and restarts itself until SumiOS takes the turn back. */
#include "../../boot/uart.h"
#include <stdbool.h>
#include <stdint.h>

#define REG(a) (*(volatile uint32_t *)(a))
#define KEPT (*(volatile uint32_t *)0x50000300) /* In no segment. */

__attribute__((section(".flash.rodata"))) const uint32_t constants[16] = {0x12345678, [15] = 0x9abcdef0};
static volatile uint32_t data[2] = {0x55aa1234, 0x0badcafe};
__attribute__((section(".rtc.data"))) volatile uint32_t rtc = 0x600d600d;
static uint32_t page[8];
extern int rom_read(uint32_t, uint32_t *, int32_t);

__attribute__((section(".flash.text"), noinline)) uint32_t from_flash(uint32_t a)
{
    __asm__ volatile ("");
    return a * 3 + 1;
}

static void hex(uint32_t v)
{
    static char t[10];
    for (unsigned i = 0; i < 8; ++i)
        t[i] = (char)((v >> (28 - 4 * i) & 15) + ((v >> (28 - 4 * i) & 15) > 9 ? 'a' - 10 : '0'));
    t[8] = ' ';
    emit(t);
}

static void check(bool ok, const char *what, uint32_t value)
{
    if (ok)
        return;
    emit("!guest ");
    hex(value);
    emit(what);
}

void guest(uint32_t sp)
{
    uint32_t cause = REG(0x60008038) & 63, ps, enabled, window;
    __asm__ volatile ("rsr.ps %0; rsr.intenable %1; rsr.windowstart %2" : "=a"(ps), "=a"(enabled), "=a"(window));
    check(sp > 0x3fce9710 && sp <= 0x3fceb710, "stack\n", sp);
    check(!(ps & 15) && (ps >> 18 & 1), "ps\n", ps);
    check(!enabled, "intenable\n", enabled);
    check(data[0] == 0x55aa1234 && data[1] == 0x0badcafe, "data\n", data[0]);
    check(rtc == 0x600d600d, "rtc\n", rtc);
    check(constants[0] == 0x12345678 && constants[15] == 0x9abcdef0, "constants\n", constants[0]);
    check(from_flash(5) == 16, "code in flash\n", from_flash(5));
    /* Both buses open. The emulator keeps these bits and the caches' own
     * enable bits as one, so the reads from flash above speak for the latter. */
    check(!(REG(0x600c4004) & 3), "data cache\n", REG(0x600c4004));
    check(!(REG(0x600c4064) & 3), "code cache\n", REG(0x600c4064));
    /* The pages of its own, and the image's first one at the end. */
    for (unsigned i = 0; i < 512; ++i) {
        uint32_t e = REG(0x600c5000 + 4 * i);
        uint32_t want = i == 0 ? 0x2d : i == 1 || i == 511 ? 0x2c : 0x4000;
        if (e != want) {
            check(false, "page\n", i << 16 | e);
            break;
        }
    }
    check(!(REG(0x6001f048) >> 31), "watchdog of timer 0\n", REG(0x6001f048));
    check(!(REG(0x60020048) >> 31), "watchdog of timer 1\n", REG(0x60020048));
    check(!(REG(0x60008098) >> 31), "watchdog of the RTC\n", REG(0x60008098));
    check(!(REG(0x600c0000) & 2) || (REG(0x600c0000) & 1), "second core\n", REG(0x600c0000));
    check(!rom_read(0x8000, page, 32) && page[0] == 0x000050aa && page[1] == 0x2c0000, "table\n", page[1]);
    uint32_t n = KEPT >> 8 == 0x6b6570 ? (KEPT & 255) + 1 : 1;
    KEPT = 0x6b657000 | n;
    rtc = 0; /* Loaded again by the next start. */
    static char line[] = "@guest 0 cause 00\n";
    line[7] = (char)('0' + n);
    line[15] = (char)('0' + cause / 10);
    line[16] = (char)('0' + cause % 10);
    emit(line);
    for (unsigned tries = 100000; (REG(0x6000001c) >> 16 & 1023) && --tries;) {}
    /* As esp_restart does: the CPU alone. */
    REG(0x60008000) |= 1u << 5;
    for (;;) {}
}
