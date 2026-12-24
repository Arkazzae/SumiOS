/* The way of the core's interrupt into the driver. Included by idle.S too.
 *
 * The system runs at interrupt level 5 and takes nothing but the watchdog.
 * While the radio is on, and only then, it runs at level 2 and the core's
 * source is routed to a CPU line of level 3. The handler runs from flash on a
 * stack of its own, see idle.S. Everything that switches the caches off, in
 * flash.c and boot/mapper.h, goes to level 5 around that. */
#pragma once
#define S3_BLE_LINE 23 /* a level-triggered line of level 3 */
#ifndef __ASSEMBLER__
#include <stddef.h>
#include <stdint.h>

/* The start of Bluetooth's memory, ram_ble in the RAM plan. idle.S knows it. */
typedef struct {
    uint32_t registers[20];     /* of what was interrupted */
    uint32_t stack;             /* the handler's, its top */
    void (*handler)(void *context);
    void *context;
    uint32_t unused;
} s3_ble_kept_t;

/* Let the interrupts in, from the scheduler's stack. The stack must be internal
 * RAM. handler(context) must end what raised the interrupt. */
void s3_ble_attach(void *stack, size_t size, void (*handler)(void *context), void *context);
/* And shut them out for good. */
void s3_ble_detach(void);
/* Hold the interrupt back, for code outside it. They nest. Inline, for some of
 * that code has to stay in internal RAM. */
#ifdef __XTENSA__
static inline __attribute__((always_inline)) uint32_t s3_ble_hold(void)
{
    uint32_t ps;
    __asm__ volatile ("rsil %0, 5" : "=a"(ps) :: "memory");
    return ps;
}

static inline __attribute__((always_inline)) void s3_ble_release(uint32_t held)
{
    __asm__ volatile ("wsr.ps %0; rsync" :: "a"(held) : "memory");
}
#else
uint32_t s3_ble_hold(void);
void s3_ble_release(uint32_t held);
#endif
#endif
