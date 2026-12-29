/* core1.c: the two users of CPU1 and the order of its registers. */
#include <stdint.h>
#include <string.h>
#include "test.h"

static uint32_t control = 4, address, options = 0x3 | 0x40, stall = 0x21u << 20 | 5;
static char steps[64];

/* One letter an access: C control, A address, O and S the two halves of a stall
 * that software asked for, | the barrier. */
static uint32_t *at(uint32_t a)
{
    char c = a == 0x600c0000u ? 'C' : a == 0x600c0004u ? 'A' : a == 0x60008000u ? 'O' : a == 0x600080bcu ? 'S' : '?';
    strncat(steps, (char[]){c, 0}, sizeof steps - strlen(steps) - 1);
    return c == 'C' ? &control : c == 'A' ? &address : c == 'O' ? &options : &stall;
}
#define CORE1_REG(a) (*(volatile uint32_t *)at(a))
#define CORE1_BARRIER() ((void)strcat(steps, "|"))
#include "../core1.c"

static void entry(void) {}

static void after(const char *want)
{
    CHECK(!strcmp(steps, want));
    if (strcmp(steps, want))
        printf("  %s, want %s\n", steps, want);
    steps[0] = 0;
}

int main(void)
{
    CHECK(s3_core1_start(S3_CORE1_PICTURES, entry));
    CHECK(!s3_core1_free());
    /* The address is there before the reset ends: its ROM reads it. */
    after("OSA|CC");
    CHECK_EQ(control, 2);
    CHECK_EQ(address, (uint32_t)(uintptr_t)entry);
    CHECK_EQ(options, 0x40);
    CHECK_EQ(stall, 5);
    /* The radio neither gets it nor stops it. */
    CHECK(!s3_core1_start(S3_CORE1_RADIO, entry));
    s3_core1_stop(S3_CORE1_RADIO);
    after("");
    CHECK_EQ(control, 2);
    s3_core1_stop(S3_CORE1_PICTURES);
    after("CCA");
    CHECK_EQ(control, 4);
    CHECK_EQ(address, 0);
    CHECK(s3_core1_free());
    /* And the other way round. */
    CHECK(s3_core1_start(S3_CORE1_RADIO, entry));
    CHECK(s3_core1_start(S3_CORE1_RADIO, entry));
    CHECK(!s3_core1_free());
    CHECK(!s3_core1_start(S3_CORE1_PICTURES, entry));
    CHECK_EQ(control, 2);
    /* A fault stops it for both. */
    s3_core1_stop(S3_CORE1_ANY);
    CHECK_EQ(control, 4);
    CHECK(s3_core1_start(S3_CORE1_PICTURES, entry));
    TEST_END();
}
