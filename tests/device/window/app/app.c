/* The test app. VARIANT 'A' or 'B' picks its name, its table and the code of identity(). */
#include <string.h>

#include "app.h"
#include "work.h"

#if VARIANT == 'A'
#define NAME  APP_NAME_A
#define TABLE APP_TABLE_A
#define IDENTITY(x) app_identity_a(x)
#else
#define NAME  APP_NAME_B
#define TABLE APP_TABLE_B
#define IDENTITY(x) app_identity_b(x)
#endif

int32_t app_main(const struct sys *sys, enum app_task task, struct app_io *io);

extern char __text_end[], __data_start[], __data_size[], __bss_size[], __data_off[];
extern char __image_size[];

__attribute__((section(".app_header"), used)) const struct app_header app_header = {
    .magic = APP_MAGIC,
    .abi = APP_ABI,
    .base = APP_CODE,
    .size = (uint32_t)__image_size,
    .text_end = (uint32_t)__text_end,
    .data_load = (uint32_t)__data_off,
    .data = (uint32_t)__data_start,
    .data_size = (uint32_t)__data_size,
    .bss_size = (uint32_t)__bss_size,
    .entry = (uint32_t)app_main,
};

static const char name[] = NAME;
static const uint8_t table[16] = TABLE;

static uint32_t global = APP_GLOBAL;
static uint8_t scratch[1024];
static volatile uint32_t spins;

static inline uint32_t ccount(void)
{
    uint32_t c;
    __asm__ volatile("rsr.ccount %0" : "=a"(c));
    return c;
}

static __attribute__((noinline)) uint32_t identity(uint32_t x)
{
    return IDENTITY(x);
}

static __attribute__((noinline)) uint32_t triple(uint32_t x)
{
    return x * 3;
}

static uint32_t (*const steps[2])(uint32_t) = {identity, triple};

static void check(const struct sys *sys, struct app_io *io)
{
    io->name = name;
    uint32_t len = 0, sum = 0;
    while (name[len])
        sum += (uint8_t)name[len++];
    io->name_len = len;
    io->name_sum = sum;

    sum = 0;
    for (uint32_t i = 0; i < io->n; i++)
        sum += table[i & 15] * (i + 1);
    io->table_sum = sum;
    io->pointer = steps[io->pick & 1](9);

    io->global_before = global;
    global++;
    io->global_after = global;

    uint32_t dirty = 0;
    for (uint32_t i = 0; i < sizeof(scratch); i++)
        dirty += scratch[i] != 0;
    io->bss_dirty = dirty;

    memcpy(scratch, name, len);
    sum = 0;
    for (uint32_t i = 0; i < len; i++)
        sum += scratch[i];
    io->copy_sum = sum;
    for (uint32_t i = 0; i < sizeof(scratch); i++)
        scratch[i] = (uint8_t)i;
    sum = 0;
    for (uint32_t i = 0; i < sizeof(scratch); i++)
        sum += scratch[i];
    io->bss_sum = sum;

    io->quotient = io->num / io->den;
    io->remainder = io->num % io->den;
    io->twice = sys->twice(21);
    io->back = sys->call_back(identity, 5);
    sys->say("app: %s, global %u, quotient %u\n", name, (unsigned)global,
             (unsigned)io->quotient);
}

static void pause(struct app_io *io)
{
    uint32_t start = ccount(), last = start, gap = 0, loops = 0, sum = 0;
    while (last - start < io->span) {
        uint32_t now = ccount();
        if (now - last > gap)
            gap = now - last;
        last = now;
        sum += table[now & 15];
        loops++;
    }
    io->gap = gap;
    io->loops = loops;
    io->value = sum;
}

static __attribute__((noinline)) uint32_t fault(const struct app_io *io)
{
    return *(volatile uint32_t *)io->n;
}

static __attribute__((noinline)) uint32_t deep(const struct app_io *io)
{
    return fault(io) + 1;
}

int32_t app_main(const struct sys *sys, enum app_task task, struct app_io *io)
{
    if (sys->abi != APP_ABI)
        return -1;
    switch (task) {
    case APP_CHECK:
        check(sys, io);
        return 0;
    case APP_TIME: {
        uint32_t start = ccount();
        io->value = work(io->dst, io->src, io->n);
        io->cycles = ccount() - start;
        return 0;
    }
    case APP_PAUSE:
        pause(io);
        return 0;
    case APP_HELLO:
        io->name = name;
        io->identity = identity(7);
        return 0;
    case APP_SPIN:
        io->alive = &spins;
        sys->say("app: spinning\n");
        for (;;)
            spins++;
    case APP_CRASH:
        sys->say("app: reading address %u\n", (unsigned)io->n);
        return (int32_t)deep(io);
    }
    return -2;
}
