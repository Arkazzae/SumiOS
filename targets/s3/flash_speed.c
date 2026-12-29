/* The flash behind the caches at 80 MHz. Facts, sources and the reasons for
 * this order are in flash_speed.md.
 *
 * Only SPI0 changes, the controller of the caches. SPI1, which the ROM's read,
 * write and erase go through, stays as the ROM left it, so flash.c needs to
 * know nothing of this. The ROM has a call for the mode. It must not be used:
 * it also writes the chip's status register. Nothing here ever does.
 *
 * s3_flash_speed_switch() runs with both caches off, so it must run from RAM.
 * But it runs once in a start, and resident code is short of room. So it is
 * linked in flash as one piece with all that it calls (boot/mapped.ld), and
 * copied to the stack for the call. The piece names no address in flash and
 * goes nowhere but to itself and the ROM, by distance or by constants that
 * move with it; ramcheck.py holds the product to that. All else it needs is
 * worked out before and handed over. */
#include "flash_speed.h"
#include <stdbool.h>
#include <string.h>

#if defined(S3_MAPPED) || defined(S3_SPEED_MODEL)

#ifndef S3_FLASH_SPEED
#define S3_FLASH_SPEED 2 /* S3_FLASH_QIO_80 */
#endif

extern uint32_t disable_i(void), disable_d(void);
extern void enable_i(uint32_t autoload), enable_d(uint32_t autoload);
/* Sends one command by SPI1, reads one byte and puts SPI1 back. */
extern void rom_flash_status(uint32_t *status, uint8_t command);

#ifndef S3_SPEED_MODEL
static inline uint32_t rd(uint32_t address)
{
    return *(volatile uint32_t *)(uintptr_t)address;
}

static inline void wr(uint32_t address, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = value;
}

static inline uint32_t fetch(const uint32_t *at)
{
    return *(const volatile uint32_t *)at;
}

static inline uint32_t count(void)
{
    uint32_t now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(now) :: "memory");
    return now;
}

static inline void barrier(void)
{
    __asm__ volatile ("memw; isync" ::: "memory");
}

/* The image as the data bus sees it: code first, then constants (boot/mapped.ld). */
extern const uint32_t mapped_start[], mapped_end[];

/* The piece that is copied, with its constants in front (boot/mapped.ld). */
extern const uint32_t flash_moved[], flash_moved_end[], flash_moved_data[];
#define MOVED __attribute__((section(".text.flash_moved")))
enum {
    MOVED_WORDS = 160,          /* boot/mapped.ld holds the piece to it */
    RAM_BOTH = 0x3FC88000u,     /* RAM on the data and on the instruction bus */
    RAM_BOTH_END = 0x3FCF0000u,
    TO_CODE = 0x6F0000u,        /* from the one address to the other */
};
#endif

/* [external: ESP-IDF v6.1.1, soc/spi_mem_reg.h, io_mux_reg.h, gpio_sig_map.h] */
enum {
    CTRL = 0x60003008u,
    MODES = 1u << 24 | 1u << 23 | 1u << 20 | 1u << 14 | 1u << 13,
    QIO = 1u << 24 | 1u << 13,
    DIO = 1u << 23 | 1u << 13,
    /* The controller drives the clocks after the address, all lines high. The
     * chip takes them for its mode byte: 1,1 in bits 5:4, so each read stays
     * one of its own and none is continued after a reset. */
    DRIVEN = 1u << 21 | 1u << 19 | 1u << 18 | 1u << 3,
    CLOCK = 0x60003014u,
    BY_2 = 1u << 16 | 1u,
    USER1 = 0x6000301Cu,
    DUMMY = 63u,                /* less one */
    USER2 = 0x60003020u,
    COMMAND = 0xffffu,
    FSM = 0x60003054u,
    CORE_CLOCK = 0x600030ECu,   /* 0: 80 MHz of the PLL */
    PAD_HD = 0x60009070u,       /* GPIO27, then WP, CS, CLK, Q and D */
    PAD_CS = 0x60009078u,
    PADS = 6,
    DRIVE = 3u << 10,
    DRIVE_1 = 1u << 10,         /* what the reference has for four lines */
    INPUT = 1u << 9,
    FUNCTION = 7u << 12,
    HD_IN = 0x6000415Cu,        /* the inputs, past the GPIO matrix or through it */
    WP_IN = 0x60004160u,
    BY_MATRIX = 1u << 7,
    FUSE_TYPE = 0x6000703Cu,
    EIGHT_LINES = 1u << 9,
    FUSE_PADS = 0x60007048u,    /* 31:16, then 19:0 of the next word */
    ROM_CHIP = 0x3FCEFFE4u,     /* where the ROM keeps what it knows of the chip */
    ROM_DATA = 0x3FCE0000u,
    ROM_DATA_END = 0x3FCF0000u,
    READ_STATUS_2 = 0x35,
    QUAD_ON = 1u << 1,
    IDLE_TRIES = 100000,
};

#define UNDIVIDED (1u << 31) /* of CLOCK: more than an int holds */

enum { WORDS = 8, LINES = 40, ROUNDS = 128, CHANGES = 12 };

typedef struct {
    uint32_t at, old, new;
} change_t;

typedef struct {
    const uint32_t *line[LINES];
    uint32_t was[LINES][WORDS];
    change_t change[CHANGES];
    unsigned lines, changes;
    uint32_t least;             /* the cycles a round takes at the very least */
    uint32_t slow, last;        /* the cycles of a round as found, and of the last one */
    uint32_t status;
    unsigned why;
} trial_t;

/* A line is 32 bytes. With four data lines one nibble goes over them a clock,
 * with two a pair of bits, the high one first. */
static const uint8_t __attribute__((aligned(4))) pattern[][32] = {
    /* All lines change together at each clock, for four lines and for two. */
    {0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0x0f, 0x0f, 0x0f, 0x0f, 0x0f, 0x0f, 0x0f, 0x0f,
     0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33},
    /* Any two change against each other. */
    {0x5a, 0x5a, 0x5a, 0x5a, 0xa5, 0xa5, 0xa5, 0xa5, 0x3c, 0x3c, 0x3c, 0x3c, 0xc3, 0xc3, 0xc3, 0xc3,
     0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99},
    /* One line changes and the others hold, each in turn and both ways. */
    {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0xfe, 0xfd, 0xfb, 0xf7, 0xef, 0xdf, 0xbf, 0x7f,
     0x08, 0x04, 0x02, 0x01, 0x80, 0x40, 0x20, 0x10, 0xf7, 0xfb, 0xfd, 0xfe, 0x7f, 0xbf, 0xdf, 0xef},
    /* One clock's change after a long rest. */
    {0x00, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00, 0xf0, 0xff, 0xff, 0xff, 0xf0, 0xff, 0xff, 0xff, 0x0f,
     0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x08, 0xff, 0xff, 0xff, 0xfe, 0xff, 0xff, 0xff, 0xf7},
};

/* From here to s3_flash_speed_switch: moved to RAM, with the caches off. */

static MOVED bool idle(void)
{
    for (unsigned i = 0; i < IDLE_TRIES; ++i)
        if (!(rd(FSM) & 7))
            return true;
    return false;
}

/* All lines once from the chip: switching the cache off empties it. The first
 * round keeps what it reads, the others compare with that. */
static MOVED __attribute__((noinline)) bool s3_flash_speed_round(trial_t *t, bool first)
{
    enable_d(0);
    barrier();
    uint32_t wrong = 0, from = count();
    for (unsigned i = 0; i < t->lines; ++i)
        for (unsigned j = 0; j < WORDS; ++j) {
            uint32_t word = fetch(t->line[i] + j);
            if (first)
                t->was[i][j] = word;
            wrong |= word ^ t->was[i][j];
        }
    t->last = count() - from;
    disable_d();
    return !wrong;
}

static MOVED bool put(const trial_t *t)
{
    bool held = idle();
    for (unsigned i = 0; held && i < t->changes; ++i) {
        wr(t->change[i].at, t->change[i].new);
        held = rd(t->change[i].at) == t->change[i].new;
    }
    return held;
}

/* The clock went up last and comes down first. */
static MOVED void take_back(const trial_t *t)
{
    idle();
    for (unsigned i = t->changes; i--;)
        wr(t->change[i].at, t->change[i].old);
}

static MOVED unsigned trial(trial_t *t)
{
    s3_flash_speed_round(t, true);
    bool good = s3_flash_speed_round(t, false);
    t->slow = t->last;
    if (!good)
        return S3_SPEED_UNSURE;
    if (!t->changes)
        return S3_SPEED_KEPT;
    unsigned why = put(t) ? S3_SPEED_KEPT : S3_SPEED_HELD;
    for (unsigned i = 0; why == S3_SPEED_KEPT && i < ROUNDS; ++i)
        why = !s3_flash_speed_round(t, false) ? S3_SPEED_DIFFERS : t->last < t->least ? S3_SPEED_NOT_READ : why;
    if (why != S3_SPEED_KEPT)
        take_back(t);
    return why;
}

/* Without lines only the chip's status is read. Else no code comes from flash
 * until the last line, so nothing wrong can be left in the instruction cache,
 * and each round leaves the data cache empty. */
static MOVED __attribute__((noinline)) void s3_flash_speed_switch(trial_t *t)
{
    uint32_t i = disable_i(), d = disable_d();
    if (t->lines)
        t->why = trial(t);
    else
        rom_flash_status(&t->status, READ_STATUS_2);
    enable_i(i);
    enable_d(d);
    barrier();
}

/* From here on in flash. */

/* The switch at its place in RAM. False if the copy does not hold. */
static bool switch_moved(trial_t *t);

#ifndef S3_SPEED_MODEL
static __attribute__((noinline)) bool switch_moved(trial_t *t)
{
    uint32_t room[MOVED_WORDS] __attribute__((aligned(16)));
    uintptr_t at = (uintptr_t)room;
    unsigned bytes = (unsigned)((uintptr_t)flash_moved_end - (uintptr_t)flash_moved);
    if (at < RAM_BOTH || at + sizeof room > RAM_BOTH_END || bytes > sizeof room)
        return false;
    /* Use the data mapping for both calls. A byte load from the instruction
     * mapping (notably in memcmp) raises LoadStoreError on the S3. */
    memcpy(room, flash_moved_data, bytes);
    barrier();
    if (memcmp(room, flash_moved_data, bytes))
        return false;
    at += TO_CODE + (uintptr_t)s3_flash_speed_switch - (uintptr_t)flash_moved;
    ((void (*)(trial_t *))at)(t);
    return true;
}
#endif

/* The pattern, then lines whose offsets have one bit set, or all bits below
 * one: each address line is seen at both levels, alone and with the rest. */
static void choose(trial_t *t, const uint32_t *image, unsigned bytes)
{
    unsigned n = 0;
    for (unsigned i = 0; i < sizeof pattern / sizeof pattern[0]; ++i)
        t->line[n++] = (const uint32_t *)(const void *)pattern[i];
    t->line[n++] = image;
    for (unsigned far = 32; far + 32 <= bytes && n + 2 < LINES; far *= 2) {
        t->line[n++] = image + far / 4;
        if (far >= 128)
            t->line[n++] = image + (far - 32) / 4;
    }
    t->line[n++] = image + (bytes / 32 - 1) * WORDS;
    t->lines = n;
}

/* Makers that have the switch for four lines in bit 1 of status register 2 and
 * EBh with six clocks. [external: ESP-IDF v6.1.1, flash_qio_mode.c] */
static bool known(uint32_t id)
{
    unsigned maker = id >> 16 & 255, type = id >> 8 & 255;
    return maker == 0xC8 || maker == 0xEF || maker == 0x68 || maker == 0xCD || (maker == 0x20 && type == 0x40);
}

static void change(trial_t *t, uint32_t at, uint32_t clear, uint32_t set)
{
    change_t *c = &t->change[t->changes++];
    c->at = at;
    c->old = rd(at);
    c->new = (c->old & ~clear) | set;
}

static void plan(trial_t *t, unsigned setting)
{
    t->changes = 0;
    if (setting == S3_FLASH_AS_FOUND)
        return;
    bool quad = setting == S3_FLASH_QIO_80;
    if (quad) {
        change(t, HD_IN, BY_MATRIX, 0);
        change(t, WP_IN, BY_MATRIX, 0);
        change(t, CTRL, MODES, QIO);
        change(t, USER1, DUMMY, 5);
        change(t, USER2, COMMAND, 0xEB);
    }
    for (uint32_t pad = quad ? PAD_HD : PAD_CS; pad < PAD_HD + 4 * PADS; pad += 4)
        change(t, pad, DRIVE | (pad < PAD_CS ? FUNCTION : 0), DRIVE_1 | (pad < PAD_CS ? INPUT : 0));
    change(t, CLOCK, ~0u, UNDIVIDED);
}

static bool is_back(const trial_t *t)
{
    for (unsigned i = 0; i < t->changes; ++i)
        if (rd(t->change[i].at) != t->change[i].old)
            return false;
    return true;
}

static unsigned found(unsigned mhz)
{
    if (mhz < 80 || rd(CORE_CLOCK) & 3)
        return S3_SPEED_CLOCK;
    if (rd(FUSE_TYPE) & EIGHT_LINES || rd(FUSE_PADS) >> 16 || rd(FUSE_PADS + 4) & 0xfffff)
        return S3_SPEED_PADS;
    if ((rd(CTRL) & (MODES | DRIVEN)) != (DIO | DRIVEN) || rd(CLOCK) != BY_2 ||
        (rd(USER1) & DUMMY) != 3 || (rd(USER2) & COMMAND) != 0xBB)
        return S3_SPEED_FOUND;
    return S3_SPEED_KEPT;
}

void s3_flash_speed_start(s3_flash_speed_t *s, unsigned mhz)
{
    uint32_t from = count();
    s->wanted = S3_FLASH_SPEED;
    s->setting = S3_FLASH_AS_FOUND;
    s->why = (uint8_t)found(mhz);
    if (s->why != S3_SPEED_KEPT)
        return;
    uint32_t chip = rd(ROM_CHIP);
    s->id = chip >= ROM_DATA && chip < ROM_DATA_END && !(chip & 3) ? rd(chip) : 0;
    trial_t t;
    t.lines = 0;
    if (!switch_moved(&t)) {
        s->why = S3_SPEED_NOT_MOVED;
        return;
    }
    s->status = (uint8_t)t.status;
    unsigned setting = s->wanted;
    /* All ones is a chip that did not answer. */
    if (setting == S3_FLASH_QIO_80 && (!known(s->id) || !(s->status & QUAD_ON) || s->status == 0xff))
        setting = S3_FLASH_DIO_80;
    choose(&t, mapped_start, (unsigned)((uintptr_t)mapped_end - (uintptr_t)mapped_start));
    /* 32 bytes over four lines take 64 clocks of 80 MHz, without the address. */
    t.least = t.lines * mhz * 64 / 80;
    for (;;) {
        plan(&t, setting);
        if (!switch_moved(&t)) {
            s->why = S3_SPEED_NOT_MOVED;
            return;
        }
        s->why = (uint8_t)t.why;
        if (t.why == S3_SPEED_KEPT)
            s->setting = (uint8_t)setting;
        if (t.why == S3_SPEED_KEPT || t.why == S3_SPEED_UNSURE || setting != S3_FLASH_QIO_80)
            break;
        /* Two lines may still do, from the registers as they were found. */
        s->quad = (uint8_t)t.why;
        if (!is_back(&t)) {
            s->why = S3_SPEED_HELD;
            break;
        }
        setting = S3_FLASH_DIO_80;
    }
    s->slow = t.slow / t.lines;
    s->fast = t.last / t.lines;
    s->cycles = count() - from;
}

void s3_flash_speed_report(const s3_flash_speed_t *s, uint32_t mode[3], uint32_t chip[3])
{
    mode[0] = (uint32_t)s->wanted << 24 | (uint32_t)s->status << 16 |
              (uint32_t)s->quad << 12 | (uint32_t)s->why << 8 | s->setting;
    mode[1] = rd(CTRL);
    mode[2] = rd(CLOCK);
    chip[0] = s->id;
    chip[1] = s->slow << 16 | (s->fast & 0xffff);
    chip[2] = s->cycles;
}

#endif
