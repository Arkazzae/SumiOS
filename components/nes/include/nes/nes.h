/* An NTSC console. The caller owns the console and the iNES or NES 2.0 image.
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
typedef enum { NES_OK, NES_BAD_FILE, NES_UNSUPPORTED, NES_NO_PAGE } nes_result_t;
enum { NES_PAGE = 8192, NES_PATTERN = 1024, NES_SLOTS = 12 };
/* Byte offsets start after the header and trainer. Slots 0..3 request
 * NES_PAGE bytes of program, 4..11 request NES_PATTERN bytes of graphics.
 * Keep the page alive until this slot is remapped. Return NULL on failure. */
typedef const uint8_t *(*nes_page_t)(void *user, unsigned slot, unsigned offset);
typedef void (*nes_scanline_t)(void *user, int y, const uint8_t *colours);

typedef struct {
    uint8_t reg[4], length, phase, envelope, divider, sweep;
    bool reload, restart;
    uint16_t period;
    int timer;
} nes_channel_t;

typedef struct {
    /* CPU and controller port. idle is the length of the loop in which the
     * program waits for an interrupt, or 0. */
    uint8_t a, x, y, sp, flags, buttons, shift, idle;
    uint16_t pc;
    bool strobe, nmi, jam;
    int dot;
    uint32_t cycles;
    /* Four 8 KiB CPU windows and eight 1 KiB pattern windows. */
    const uint8_t *program, *prg[4], *chr[8];
    uint8_t ram[2048];
    nes_page_t page;
    void *user;
    uint8_t sram[NES_SRAM], chr_ram[8192];
    uint8_t mapper, mirror, serial, control, chr0, chr1, bank;
    unsigned programs, pages; /* 16 KiB PRG and 4 KiB CHR ROM counts */
    bool battery, protect, read_only, page_error;
    struct {
        uint8_t reg[8], select, latch, count;
        bool enabled, pending;
    } mmc3;
    /* PPU. A line with margins for fine scrolling. */
    uint8_t names[4096], palette[32], sprites[256];
    _Alignas(4) uint8_t line[NES_WIDTH + 8];
    /* One bit a dot: background that is not transparent, dots a sprite has.
     * covered has one bit a line that a sprite of the marked height touches. */
    uint8_t solid[NES_WIDTH / 8 + 2], taken[NES_WIDTH / 8 + 2], marked;
    uint32_t covered[8];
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

/* As above with only the header and optional trainer in memory. size is
 * the complete file length. A later read failure sets page_error. */
nes_result_t nes_init_paged(nes_t *n, const uint8_t *header, size_t size, nes_page_t page,
                            void *user);

/* One frame. The line callback, if given, receives NES_WIDTH indices 0..63.
 * Without it the picture is not made, everything the game sees stays the same.
 * The optional mono buffer holds NES_FRAME_SAMPLES. Returns samples elapsed.
 * On a CPU stop instruction, jam is set and the function returns zero. */
size_t nes_frame(nes_t *n, uint8_t buttons, nes_scanline_t line, void *user, int16_t *pcm);
