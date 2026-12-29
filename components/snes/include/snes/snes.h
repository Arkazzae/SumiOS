/* SNES without external coprocessors. All memory belongs to the caller. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    SNES_WRAM = 128 * 1024,
    SNES_VRAM = 64 * 1024,
    SNES_RAM = SNES_WRAM + SNES_VRAM,
    SNES_PAGE = 256,
    SNES_MAX = 4 * 1024 * 1024,
    SNES_WIDTH = 256,
    SNES_HEIGHT = 224,
    SNES_B = 0x8000,
    SNES_Y = 0x4000,
    SNES_SELECT = 0x2000,
    SNES_START = 0x1000,
    SNES_UP = 0x800,
    SNES_DOWN = 0x400,
    SNES_LEFT = 0x200,
    SNES_RIGHT = 0x100,
    SNES_A = 0x80,
    SNES_X = 0x40,
    SNES_L = 0x20,
    SNES_R = 0x10,
};

typedef enum { SNES_OK, SNES_BAD_ROM, SNES_CHIP, SNES_NO_RAM, SNES_IO, SNES_STOP } snes_result_t;
/* The core keeps two pages, `code_page` and `data_page` of snes_t. The bytes of those two must
 * stay in place while others are asked for. Offsets exclude the copier header. */
typedef const uint8_t *(*snes_page_t)(void *user, unsigned offset);
/* The line has 256 colours with blue in bits 0..4, red in 11..15 and green in 21..26. The gaps
 * leave room to mix two of them, and the upper half on the lower one is RGB565. The callback may
 * write over the line. */
typedef void (*snes_line_t)(void *user, unsigned y, uint32_t *pixels);

typedef struct {
    uint16_t a, x, y, d, s, pc;
    uint8_t db, pb, p;
    bool emu, wait;
    uint32_t nz; /* While the CPU runs, N and Z. */
} snes_cpu_t;

/* The last jump back, to find loops that wait. */
typedef struct {
    snes_cpu_t cpu;
    const uint8_t *ip;
    unsigned cycles;
    uint32_t ax;
} snes_loop_t;

typedef struct {
    uint8_t regs[64], oam[544];
    uint32_t palette[256]; /* See the formats of a colour in ppu.c. */
    uint32_t bands[28][4]; /* The sprites on every eight lines, while `sorted`. */
    uint16_t scroll[8], matrix[8], fixed;
    uint16_t va, read_buffer, oa, ca;
    uint8_t prev, prev7, colour_low, object_low;
    uint8_t level; /* The brightness the palette is made for. */
    bool h_high, v_high, sorted;
    uint16_t latched_h, latched_v;
} snes_ppu_t;

typedef struct {
    snes_cpu_t cpu;
    snes_ppu_t ppu;
    uint8_t *ram, *vram, *sram;
    unsigned rom_size, save_size;
    bool hirom, pal, battery, dirty, fast;
    snes_page_t page;
    void *user;
    /* The windows for code and for data, by the address the CPU has for them. */
    const uint8_t *code, *data;
    unsigned code_at, code_size, code_page, data_at, data_page;
    /* Where the instructions are read. An instruction on the edge of a window is in `edge`. */
    const uint8_t *start, *stop;
    uintptr_t bias;
    uint8_t edge[4];
    unsigned until;
    snes_loop_t loop;
    bool still, beam; /* Nothing changed since the last jump back, and $4212 was read. */
    snes_result_t error;
    uint32_t waddr;
    uint16_t buttons, serial, joy, quotient, product;
    uint8_t io[16], dma[8][16], ports[4], hdma, open_bus;
    bool strobe, nmi, irq, pending;
    unsigned line, cycles;
} snes_t;

/* Give the core SNES_RAM bytes at a multiple of 4 plus space for cartridge RAM. A ROM must be
 * a multiple of 32 KiB. */
snes_result_t snes_init(snes_t *s, uint8_t *memory, size_t bytes, unsigned rom_size,
                        snes_page_t page, void *user);
snes_result_t snes_frame(snes_t *s, uint16_t buttons, snes_line_t output, void *user);
