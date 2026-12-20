/* QEMU only. Two software resets through the real ROM and second stage.
 * The first boot confirms. The second misses its deadline. */
#include "loader/trial.h"
#include "uart.h"

#define RTC_OPTIONS (*(volatile uint32_t *)0x60008000)
#define BOOT_COUNT (*(volatile uint32_t *)0x50000040)
static volatile uint32_t scratch;

void probe(void)
{
    scratch = S3_TG0(0x48);
    if (S3_TRIAL->pending != S3_PENDING_BOOT || scratch >> 29 != 7 ||
        S3_TG0(0x4c) >> 16 != S3_WDT_DIV || S3_TG0(0x50) != S3_WDT_TICKS) {
        emit("!trial-config\n");
        return;
    }
    if (!BOOT_COUNT) {
        s3_confirm_boot();
        if (S3_TG0(0x48) >> 31 || S3_TRIAL->pending) {
            emit("!trial-confirm\n");
            return;
        }
        emit("@confirmed\n");
    } else if (BOOT_COUNT == 1) {
        /* QEMU 9.2.2 models the counter and raw interrupt. Its S3 reset
         * output does not reboot this machine. Latch a short interrupt
         * stage using the emulator's update bit and reset in software.
         * Bit 22 is reserved on silicon. Only this fixture writes it. */
        S3_TG0(0x64) = S3_WDT_KEY;
        S3_TG0(0x48) = 0;
        S3_TG0(0x50) = 200;
        S3_TG0(0x48) = (1u << 31) | (1u << 29) | (1u << 22);
        S3_TG0(0x60) = 1;
        S3_TG0(0x64) = 0;
        if (S3_TG0(0x74) & 4) {
            emit("!stale-watchdog\n");
            return;
        }
        emit("@waiting\n");
        while (!(S3_TG0(0x74) & 4)) {}
        emit("@expired\n");
    } else {
        emit("!repeated-trial\n");
        return;
    }
    ++BOOT_COUNT;
    RTC_OPTIONS |= 1u << 31;
    for (;;) {}
}
