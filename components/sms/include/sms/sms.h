/* Master System and Game Gear. The caller owns all state. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    SMS_UP = 1,
    SMS_DOWN = 2,
    SMS_LEFT = 4,
    SMS_RIGHT = 8,
    SMS_1 = 16,
    SMS_2 = 32,
    SMS_START = 64
};
/* Callbacks provide an 8 KiB page, and consume one RGB565 line at a time. Both
 * use the same host pointer. A page stays in place until seven other pages have
 * been asked for after it, so a host needs a cache of at least SMS_PAGES pages
 * that gives up the one it was asked for longest ago. */
enum { SMS_PAGES = 8 };
typedef const uint8_t *(*sms_page_t)(void *, unsigned);
typedef void (*sms_line_t)(void *, unsigned y, unsigned width, unsigned height, const uint16_t *);

typedef struct {
    /* The low byte of a pair comes first in memory: C, B, E, D, L, H, A, F.
     * After them come IX and IY. */
    uint16_t pair[6], alt[4], pc, sp;
    uint8_t i, r, im, prefix;
    bool iff, iff2, halt, delay, nmi;
} sms_cpu_t;
typedef struct {
    uint16_t period[3], timer[4], noise;
    uint8_t vol[4], output, latch, mode, stereo;
    unsigned phase, ticks, steps;
    int sum;
} sms_psg_t;
typedef struct {
    sms_cpu_t cpu;
    /* What the CPU reads in each 8 KiB of its addresses, NULL if that is not known yet. */
    const uint8_t *map[8];
    uint8_t ram[8192];
    _Alignas(4) uint8_t vram[16384];
    uint8_t save[32768];
    sms_psg_t psg;
    uint16_t palette[32], addr;
    uint8_t vr[16], code, data, latch, low, status, counter, scroll;
    uint8_t banks[3], mask, control, io, mem, pad, hcount, link[5];
    bool second, hint, irq, gg, pal, japan, codemasters, bios, dirty, error;
    unsigned cycles, line, wait, size, samples;
    /* A loop in which the program waits for an interrupt: its cycles and instructions. */
    uint8_t idle, idle_steps;
    bool polls; /* it reads the VDP status */
    /* The lines that have sprites, and how many sprites there are. */
    bool marked;
    uint8_t sprites;
    uint32_t covered[8];
    /* The pages asked for last. The one at oldest goes first. */
    const uint8_t *held[SMS_PAGES];
    uint16_t number[SMS_PAGES];
    uint8_t oldest;
    sms_page_t page;
    void *user;
} sms_t;
bool sms_init(sms_t *, void *user, sms_page_t, unsigned bytes, bool gg, bool pal);
/* Call after sms_init when the image is the console's BIOS. It sits in the BIOS slot, which bit 3
 * of port $3E switches off, and the cartridge slot stays empty. */
void sms_bios(sms_t *);
/* Audio is 11025 Hz mono. Leave at least 256 samples in pcm. */
void sms_frame(sms_t *, unsigned pad, sms_line_t, int16_t *pcm);
