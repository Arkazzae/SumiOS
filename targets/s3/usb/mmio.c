#include "otg.h"
#include "../clock.h"

uint32_t otg_read(uint32_t address)
{
    return *(volatile uint32_t *)(uintptr_t)address;
}

void otg_write(uint32_t address, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = value;
}

/* The factory MAC in eFuse block 1, 48 bits (TRM ch. 5). Only read. */
uint64_t otg_chip(void)
{
    return otg_read(0x60007044) | (uint64_t)(otg_read(0x60007048) & 0xffff) << 32;
}

static inline unsigned count(void)
{
    unsigned c;
    __asm__ volatile ("rsr.ccount %0" : "=a"(c) :: "memory");
    return c;
}

void otg_delay(unsigned us)
{
    unsigned start = count();
    while (count() - start < us * s3_ticks_us) {}
}
