/* What a test app and the system agree on. Both windows are part of this agreement: an app is
 * linked for them and is never moved. */
#pragma once

#include <stdint.h>

#define APP_MAGIC 0x70704143u /* "CApp" */
#define APP_ABI   1u

/* Code and constants: one 64 KB flash page, mapped for instructions at APP_CODE. Constants are
 * read through the data view of the same page, APP_ALIAS bytes lower. */
#define APP_CODE   0x43000000u
#define APP_ALIAS  0x06000000u
#define APP_CONST  (APP_CODE - APP_ALIAS)
#define APP_WINDOW 0x10000u

/* .data and .bss: the top 16 KB of the main DRAM block, below the area the ROM keeps for itself
 * until start-up ends (0x3FCE9710, esp32s3 soc.h SOC_ROM_STACK_START - SOC_ROM_STACK_SIZE). */
#define APP_RAM      0x3FCE5000u
#define APP_RAM_SIZE 0x4000u

struct app_header {
    uint32_t magic;
    uint32_t abi;
    uint32_t base;      /* address the app was linked for, APP_CODE */
    uint32_t size;      /* bytes of the image in flash, header included */
    uint32_t text_end;  /* end of code, instruction view */
    uint32_t data_load; /* offset of the starting values of .data in the image */
    uint32_t data;      /* address of .data, .bss follows it */
    uint32_t data_size;
    uint32_t bss_size;
    uint32_t entry;
    uint32_t crc; /* CRC-32 of the image with this field read as zero */
};

/* The system's side. Every call marks the app as being inside the system. */
struct sys {
    uint32_t abi;
    void (*say)(const char *format, ...);
    uint32_t (*twice)(uint32_t x);
    uint32_t (*call_back)(uint32_t (*f)(uint32_t), uint32_t x);
};

enum app_task {
    APP_CHECK, /* the language features, filling in struct app_io */
    APP_TIME,  /* times one run of work() */
    APP_PAUSE, /* spins for `span` cycles and keeps the longest gap it saw */
    APP_HELLO, /* returns its name and identity(7), quickly */
    APP_SPIN,  /* never returns */
    APP_CRASH, /* reads address 0 three calls deep */
};

struct app_io {
    /* in */
    uint64_t num, den;
    uint32_t pick, span;
    uint16_t *dst;
    const uint8_t *src;
    uint32_t n;
    /* out */
    const char *name;
    uint32_t name_len, name_sum, copy_sum;
    uint32_t table_sum, pointer;
    uint32_t global_before, global_after;
    uint32_t bss_dirty, bss_sum;
    uint64_t quotient, remainder;
    uint32_t twice, back, identity;
    uint32_t cycles, value, gap, loops;
    volatile uint32_t *alive;
};

typedef int32_t app_entry(const struct sys *sys, enum app_task task, struct app_io *io);

/* What each build must answer. identity() differs in code, NAME and TABLE in constants. */
#define APP_NAME_A  "first build, from page one"
#define APP_NAME_B  "second build, which replaced it"
#define APP_TABLE_A {3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 8, 9, 7, 9, 3}
#define APP_TABLE_B {2, 7, 1, 8, 2, 8, 1, 8, 2, 8, 4, 5, 9, 0, 4, 5}
#define APP_GLOBAL  1234u

static inline uint32_t app_identity_a(uint32_t x)
{
    return x * 3 + 1;
}

static inline uint32_t app_identity_b(uint32_t x)
{
    return (x << 4) ^ 0x5Au;
}
