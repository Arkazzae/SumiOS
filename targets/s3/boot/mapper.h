#pragma once
#include <stdint.h>

/* Shared instruction and data aliases. This routine, its literals, the
 * stack and the interrupt vectors must remain internal to the chip. */
static __attribute__((noinline)) void map_flash_pages(unsigned page, unsigned address,
                                                        unsigned count)
{
    extern uint32_t disable_i(void), disable_d(void);
    extern void enable_i(uint32_t autoload), enable_d(uint32_t autoload);
    volatile uint32_t *mmu = (volatile uint32_t *)0x600c5000;
    disable_i();
    disable_d();
    for (unsigned i = 0; i < count; ++i)
        mmu[page + i] = address / 65536 + i;
    *(volatile uint32_t *)0x600c4004 &= ~1u;
    *(volatile uint32_t *)0x600c4064 &= ~1u;
    enable_i(0);
    enable_d(0);
    __asm__ volatile ("memw; isync" ::: "memory");
}
