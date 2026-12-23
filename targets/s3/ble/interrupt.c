/* See interrupt.h. */
#include "interrupt.h"
#include "ram_plan.h"

enum {
    SOURCE = 8,      /* the Bluetooth LE core, ../radio/notes/ble.md */
    NOWHERE = 6,     /* a line that is an internal timer: what the manual calls disabled */
    SLACK = 16,
};
#define ROUTE (*(volatile uint32_t *)(0x600C2000u + 4 * SOURCE))

_Static_assert(offsetof(s3_ble_kept_t, stack) == 80, "idle.S");
#define kept ((s3_ble_kept_t *)ram_ble)

void s3_ble_interrupt(void);
void s3_ble_interrupt(void)
{
    kept->handler(kept->context);
}

uint32_t s3_ble_hold(void)
{
    uint32_t ps;
    __asm__ volatile ("rsil %0, 5" : "=a"(ps) :: "memory");
    return ps;
}

void s3_ble_release(uint32_t held)
{
    __asm__ volatile ("wsr.ps %0; rsync" :: "a"(held) : "memory");
}

static void line(uint32_t on)
{
    uint32_t enabled;
    __asm__ volatile ("rsr.intenable %0" : "=a"(enabled));
    enabled = (enabled & ~(1u << S3_BLE_LINE)) | on << S3_BLE_LINE;
    __asm__ volatile ("wsr.intenable %0; rsync" :: "a"(enabled) : "memory");
}

void s3_ble_attach(void *stack, size_t size, void (*handler)(void *context), void *context)
{
    uint32_t level;
    s3_ble_detach();
    /* The word below the top's 16 bytes leads the window handlers on. */
    uintptr_t top = ((uintptr_t)stack + size - 2 * SLACK) & ~(uintptr_t)15;
    *(uint32_t *)(top - 12) = (uint32_t)(top + SLACK);
    kept->stack = (uint32_t)top;
    kept->handler = handler;
    kept->context = context;
    ROUTE = S3_BLE_LINE;
    line(1);
    __asm__ volatile ("rsil %0, 2" : "=a"(level) :: "memory");
}

void s3_ble_detach(void)
{
    s3_ble_hold();
    line(0);
    ROUTE = NOWHERE;
}
