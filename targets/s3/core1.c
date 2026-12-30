/* The registers that hold CPU1 and let it go. core1.h */
#include "core1.h"

#ifndef CORE1_REG /* a test has its own */
#define CORE1_REG(address) (*(volatile uint32_t *)(uintptr_t)(address))
#define CORE1_BARRIER() __asm__ volatile ("memw" ::: "memory")
#endif

#define CONTROL CORE1_REG(0x600c0000) /* SYSTEM_CORE_1_CONTROL_0 */
#define ADDRESS CORE1_REG(0x600c0004) /* SYSTEM_CORE_1_CONTROL_1, read by its ROM */
enum { STALL = 1, CLOCK = 2, RESET = 4 };

static uint8_t user;
uint8_t s3_core1_pictures;

void s3_core1_stop(unsigned who)
{
    if (who != S3_CORE1_ANY && user != S3_CORE1_ANY && user != who)
        return;
    CONTROL = RESET | CLOCK;
    CONTROL = RESET;
    ADDRESS = 0;
    user = S3_CORE1_ANY;
}

bool s3_core1_free(void)
{
    return user == S3_CORE1_ANY;
}

bool s3_core1_start(unsigned who, void (*entry)(void))
{
    if (user != S3_CORE1_ANY && user != who)
        return false;
    user = (uint8_t)who;
    /* A stall that software asked for outlasts a reset. */
    CORE1_REG(0x60008000) &= ~3u;
    CORE1_REG(0x600080bc) &= ~(0x3fu << 20);
    ADDRESS = (uint32_t)(uintptr_t)entry;
    CORE1_BARRIER();
    CONTROL = RESET | CLOCK;
    CONTROL = CLOCK;
    return true;
}
