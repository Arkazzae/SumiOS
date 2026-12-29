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
/* 8 KiB page valid until the next request. RGB565 scanlines. */
typedef const uint8_t *(*pce_page_t)(void *, unsigned);
typedef void (*pce_line_t)(void *, unsigned, unsigned, unsigned, const uint16_t *);
typedef struct {
    uint16_t pc, src, dst, count;
    uint8_t a, x, y, s, p, mpr[8], block, speed;
    bool toggle, masked;
} pce_cpu_t;
typedef struct {
    uint16_t freq;
    uint8_t wave[32], index, control, pan, noise, dda;
    unsigned phase, seed;
} pce_voice_t;
typedef struct {
    pce_cpu_t cpu;
    uint8_t ram[8192], save[32768], map[128];
    uint16_t vram[32768], sat[256], raw[512], rgb[512], reg[32], pixels[1024];
    uint16_t address, readbuf, scroll;
    uint8_t vce, index, status, bank, mask, io, lines, pad, pad_port, timer, reload;
    bool blank, sat_dma, reversed, usa, large, cart_ram, dirty, error, pal, enabled, fired,
        sat_pending, dma_pending;
    unsigned pages, dma, cycles, elapsed, samples, phase, wait, base;
    uint8_t selected, pan;
    pce_voice_t voice[6];
    const uint8_t *last;
    pce_page_t page;
    void *user;
} pce_t;
bool pce_init(pce_t *, void *user, pce_page_t, unsigned bytes, bool usa);
/* Pass room for 256 mono samples at 11025 Hz. */
void pce_frame(pce_t *, unsigned pad, pce_line_t, int16_t *pcm);
