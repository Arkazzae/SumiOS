/* Game Boy Advance. Memory, ROM access and output belong to the caller.
 * A cartridge is never copied wholesale. No native BIOS image is needed. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    GBA_A = 1,
    GBA_B = 2,
    GBA_SELECT = 4,
    GBA_START = 8,
    GBA_RIGHT = 16,
    GBA_LEFT = 32,
    GBA_UP = 64,
    GBA_DOWN = 128,
    GBA_R = 256,
    GBA_L = 512,
    GBA_PAGE = 512, /* a sector of the card */
    GBA_MAX = 32 * 1024 * 1024,
    GBA_SAVE_MAX = 131072,
    GBA_SLOTS = 240,
    GBA_LINKS = 16,
    GBA_WORDS = 24,
    /* Pages from and to the card in one frame. Only a guard: at 1 ms a page read it is
     * 5 s, and the app may run two frames before the watchdog's 15 s are over. */
    GBA_IO_LIMIT = 5000,
    GBA_WRITABLE = (262144 + GBA_SAVE_MAX) / GBA_PAGE
};
/* What the cartridge saves in. The caller has to know it, the header does not say. */
typedef enum { GBA_SRAM, GBA_FLASH64, GBA_FLASH128, GBA_EEPROM } gba_chip_t;
typedef enum { GBA_OK, GBA_BAD, GBA_MEMORY, GBA_IO, GBA_BUSY, GBA_UNSUPPORTED } gba_result_t;
typedef bool (*gba_rom_t)(void *, unsigned offset, void *data, unsigned bytes);
/* One page of anonymous backing, allocated only on eviction of a dirty page. */
typedef bool (*gba_swap_t)(void *, unsigned offset, void *data, bool write);
/* BGR555, width 240. May be NULL on a skipped frame. */
typedef void (*gba_line_t)(void *, unsigned y, const uint16_t *pixels);
typedef struct {
    uint32_t r[16];
    /* The flags of psr are apart while instructions run, see cpu.c. */
    uint32_t neg, zero, carry, over, psr, pc;
    uint32_t pipe[2], pipe_pc;
    bool halted, waiting, data_bus;
    uint32_t spsr[6], bank[6][2], fiq[5];
} gba_cpu_t;
typedef struct {
    uint32_t src, dst;
} gba_dma_t;
/* A page of memory that was used lately: base + address is where it lies. */
typedef struct {
    uint32_t tag;
    uintptr_t base;
} gba_link_t;
/* A loop that may only be waiting, see gba_round in cpu.c: the processor at one of its
 * jumps back, and the words it has changed since then with their old values. */
typedef struct {
    uint32_t r[15], psr, pc;
    unsigned next, cycles, first, period, left, wait;
    bool watch, asleep, looks, events, again;
    uint8_t words;
    struct {
        uint32_t at, old;
    } word[GBA_WORDS];
} gba_loop_t;
/* Optional space for drawing several rows together. Each keeps its own
 * display registers and affine origins. The graphics memory is shared. */
enum { GBA_ROWS = 10 };
typedef struct {
    uint16_t io[44];
    int32_t ref[4];
} gba_view_t;
typedef struct {
    gba_view_t view[GBA_ROWS];
    gba_line_t out;
    unsigned first;
} gba_rows_t;
typedef struct gba {
    /* What every instruction needs comes first, within reach of a short load. */
    gba_cpu_t cpu;
    uint8_t wait[2][2][16];
    unsigned cycles, limit, stop, timers;
    const uint8_t *ip, *end, *code;
    const uint8_t *strange[2]; /* loops in IWRAM that mix.c did not know in this frame */
    uint32_t code_pc, code_offset;
    unsigned code_size, fetch[2], jump;
    gba_link_t link[2][GBA_LINKS];
    gba_loop_t loop;
    uint32_t single;
    uint8_t iwram[32768], vram[98304];
    uint16_t palette[512], oam[512], io[512];
    gba_dma_t dma[4];
    uint16_t reload[4];
    unsigned ticks[4], timed, line, penalty, dma_ready;
    int32_t ref[4];
    uint32_t latch;
    /* A shared pool of cartridge, external work RAM and SRAM pages. */
    uint8_t *pool;
    unsigned slots;
    uint16_t clock, stamp[GBA_SLOTS];
    uint16_t tag[GBA_SLOTS], back[GBA_WRITABLE];
    uint8_t resident[GBA_WRITABLE];
    /* Pages of the cartridge by the low bits of their number, slot + 1 or 0. */
    uint8_t chain[256], after[GBA_SLOTS];
    uint8_t kind[GBA_SLOTS];
    bool dirty;
    /* The save chip: flash commands, then the serial EEPROM. */
    uint8_t chip, command, bank, width, bits, left;
    bool identify, reading;
    unsigned block;
    uint64_t shift;
    uint32_t fill[GBA_WRITABLE];
    unsigned used, swapped, size, reads, writes;
    gba_result_t error;
    gba_rom_t rom;
    gba_swap_t swap;
    void *user;
    gba_rows_t *rows;
    unsigned queued;
    uint16_t pack_end;
    bool read_burst;
    struct gba_jit *jit;
    /* Optional presentation check at the start of visible lines, after
     * VBlank has run. False skips only the display of this frame. */
    bool (*video_ready)(void);
#ifdef GBA_IRAM
    gba_result_t (*resident_frame)(struct gba *, unsigned, gba_line_t);
#endif
    uint8_t *pack; /* Optional backing for short, compressed pages. */
} gba_t;
gba_result_t gba_init(gba_t *, size_t bytes, void *user, unsigned rom_size, gba_rom_t, gba_swap_t);
gba_result_t gba_frame(gba_t *, unsigned pad, gba_line_t);
/* After gba_init, before anything is loaded or run. */
void gba_chip(gba_t *, gba_chip_t);
unsigned gba_chip_bytes(const gba_t *);
/* Transfer one page of the save chip, with the emulator paused. */
bool gba_save_page(gba_t *, unsigned page, void *data, bool load);
