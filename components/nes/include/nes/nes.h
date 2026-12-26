/* An NTSC console. The caller owns the console and the uncompressed iNES file.
 * Keep both in place until the last frame. No boot image or allocation. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    NES_WIDTH = 256, NES_HEIGHT = 240, NES_SRAM = 8192,
    NES_RATE = 11025, NES_FRAME_SAMPLES = 184,
    NES_A = 1, NES_B = 2, NES_SELECT = 4, NES_START = 8,
    NES_UP = 16, NES_DOWN = 32, NES_LEFT = 64, NES_RIGHT = 128
};
typedef enum { NES_OK, NES_BAD_FILE, NES_UNSUPPORTED } nes_result_t;
typedef void (*nes_scanline_t)(void *user, int y, const uint8_t *colours);

typedef struct {
    uint8_t reg[4], length, phase, envelope, divider, sweep;
    bool reload, restart;
    uint16_t period;
    int timer;
} nes_channel_t;

typedef struct {
    /* CPU and controller port. */
    uint8_t ram[2048], a, x, y, sp, flags, buttons, shift;
    uint16_t pc;
    bool strobe, nmi, jam;
    int dot;
    uint32_t cycles;
    /* Cartridge. PRG in 16 KiB units and CHR in 4 KiB units. */
    const uint8_t *program, *patterns, *prg[2], *chr[2];
    uint8_t sram[NES_SRAM], chr_ram[8192];
    uint8_t mapper, mirror, serial, control, chr0, chr1, bank;
    unsigned programs, pages;
    bool battery, protect;
    /* PPU. A line with margins for fine scrolling. */
    uint8_t names[4096], palette[32], sprites[256], line[NES_WIDTH + 8];
    uint8_t ctrl, mask, status, oam, latch, buffer, fine_x;
    uint16_t v, t;
    int hit;
    bool second, odd;
    /* APU. Two pulse channels, triangle and noise. */
    nes_channel_t channel[4];
    uint8_t enabled, sequencer, counter, linear;
    bool irq, reload_linear;
    uint16_t noise;
    unsigned elapsed, sample_clock, sample_phase;
    int dc;
} nes_t;

nes_result_t nes_init(nes_t *n, const uint8_t *image, size_t size);

/* One frame. The line callback, if given, receives NES_WIDTH indices 0..63.
 * The optional mono buffer holds NES_FRAME_SAMPLES. Returns samples elapsed.
 * On a CPU stop instruction, jam is set and the function returns zero. */
size_t nes_frame(nes_t *n, uint8_t buttons, nes_scanline_t line, void *user, int16_t *pcm);
