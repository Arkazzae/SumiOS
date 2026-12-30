/* PC Engine / TurboGrafx-16 HuCards. All mutable state belongs to the caller. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
enum {
    PCE_UP = 1,
    PCE_RIGHT = 2,
    PCE_DOWN = 4,
    PCE_LEFT = 8,
    PCE_I = 16,
    PCE_II = 32,
    PCE_SELECT = 64,
    PCE_RUN = 128
};
/* Gives an 8 KiB page, valid until eight more requests, so a cache that drops the page asked for
 * longest ago needs eight of them. With PCE_TURNED in the number the bits of every byte have to be
 * the other way round, see pce_turn(). */
enum { PCE_TURNED = 0x8000 };
typedef const uint8_t *(*pce_page_t)(void *, unsigned);
/* RGB565 scanlines. */
typedef void (*pce_line_t)(void *, unsigned, unsigned, unsigned, const uint16_t *);
typedef struct {
    uint16_t pc, src, dst, count;
    uint8_t a, x, y, s, p, mpr[8], block, speed;
    bool toggle, masked;
    /* The page the program runs from: `at` is the next instruction, and `at` - `base` is its address.
     * Instructions from `start` up to `end` have all their bytes in the page. */
    const uint8_t *at, *base, *start, *end;
    /* The last jump backwards, and what the processor held there. See around() in cpu.c. */
    const uint8_t *loop;
    unsigned loop_regs, loop_flags, loop_rest;
    int loop_left, left;
} pce_cpu_t;
typedef struct {
    uint16_t freq;
    uint8_t wave[32], index, control, pan, noise, dda;
    unsigned phase, seed;
} pce_voice_t;
typedef struct {
    pce_cpu_t cpu;
    /* The memory in each 8 KiB of the address space, less its first address. None for hardware,
     * for a cartridge page not asked for yet, and in `out` for whatever cannot be just stored. */
    const uint8_t *in[8];
    uint8_t *out[8];
    unsigned pages, dma, cycles, elapsed, samples, phase, wait;
    uint16_t address, readbuf, scroll, reg[32];
    uint8_t vce, index, status, bank, mask, io, lines, pad, pad_port, timer, reload, selected, pan;
    bool blank, sat_dma, reversed, usa, large, cart_ram, dirty, error, pal, enabled, fired,
        sat_pending, dma_pending;
    unsigned asked, stamp[8]; /* Requests for pages: how many, and the one behind each window. */
    pce_page_t page;
    void *user;
    pce_voice_t voice[6];
    uint8_t ram[8192], save[32768], map[128];
    uint16_t vram[32768], sat[256], raw[512];
    uint16_t rgb[512]; /* The first of 16 is never drawn, so all of the background's are colour 0. */
    /* The line being drawn, from dot -8 as tiles start and end outside of it. The dots of its
     * tiles that are not colour 0, behind two empty bytes, and the dots that a sprite has, from
     * dot -32. */
    _Alignas(4) uint16_t pixels[8 + 1024 + 8];
    uint8_t solid[2 + 129 + 2];
    uint32_t taken[34];
    uint32_t bands[17][2]; /* The sprites that touch each 16 lines, the first one in bit 31. */
} pce_t;
bool pce_init(pce_t *, void *user, pce_page_t, unsigned bytes, bool usa);
void pce_turn(uint8_t *page);
/* Pass room for 256 mono samples at 11025 Hz. */
void pce_frame(pce_t *, unsigned pad, pce_line_t, int16_t *pcm);
