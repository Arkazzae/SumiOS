#pragma once
#include <stdint.h>
#ifdef S3_BLE
#include "../ble/interrupt.h" /* It runs from flash. */
#endif
#include "../vendor/on.h"
#if S3_VENDOR_ON
#include "../vendor/across.h" /* So does CPU1. */
#endif

/* Shared instruction and data aliases. This routine, its literals, the
 * stack and the interrupt vectors must remain internal to the chip. */
static __attribute__((noinline, unused)) void map_flash_pages(unsigned page, unsigned address,
                                                                unsigned count)
{
    extern uint32_t disable_i(void), disable_d(void);
    extern void enable_i(uint32_t autoload), enable_d(uint32_t autoload);
    volatile uint32_t *mmu = (volatile uint32_t *)0x600c5000;
#ifdef S3_BLE
    uint32_t held = s3_ble_hold();
#endif
#if S3_VENDOR_ON
    vx_hold();
#endif
    disable_i();
    disable_d();
    for (unsigned i = 0; i < count; ++i)
        mmu[page + i] = address / 65536 + i;
    *(volatile uint32_t *)0x600c4004 &= ~1u;
    *(volatile uint32_t *)0x600c4064 &= ~1u;
    enable_i(0);
    enable_d(0);
    __asm__ volatile ("memw; isync" ::: "memory");
#if S3_VENDOR_ON
    vx_release();
#endif
#ifdef S3_BLE
    s3_ble_release(held);
#endif
}

/* The app window: `count` pages from `address`, then entries up to `window`
 * marked invalid (bit 14 of an S3 MMU entry), so that nothing stays mapped
 * from a longer app before. A count of zero unmaps the whole window. The
 * loader never calls it and so keeps the same bytes. */
static __attribute__((noinline, unused)) void map_app_window(unsigned page, unsigned address,
                                                               unsigned count, unsigned window)
{
    extern uint32_t disable_i(void), disable_d(void);
    extern void enable_i(uint32_t autoload), enable_d(uint32_t autoload);
    volatile uint32_t *mmu = (volatile uint32_t *)0x600c5000;
#ifdef S3_BLE
    uint32_t held = s3_ble_hold();
#endif
#if S3_VENDOR_ON
    vx_hold();
#endif
    disable_i();
    disable_d();
    for (unsigned i = 0; i < window; ++i)
        mmu[page + i] = i < count ? address / 65536 + i : 1u << 14;
    *(volatile uint32_t *)0x600c4004 &= ~1u;
    *(volatile uint32_t *)0x600c4064 &= ~1u;
    enable_i(0);
    enable_d(0);
    __asm__ volatile ("memw; isync" ::: "memory");
#if S3_VENDOR_ON
    vx_release();
#endif
#ifdef S3_BLE
    s3_ble_release(held);
#endif
}
