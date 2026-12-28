/* Game Boy (DMG) and Game Boy Color (CGB), plain cartridges, MBC1, MBC2, MBC3 and MBC5.
 *
 * The caller owns all memory: the console, the ROM, the cartridge's RAM and the sound buffer. The
 * core allocates nothing, does no I/O and uses integers only. It starts in the state the boot ROM
 * leaves, so it needs no boot ROM. README.md in this component says what is modelled. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    GB_WIDTH = 160,
    GB_HEIGHT = 144,
    GB_BANK = 0x4000,       /* Bytes in a ROM bank. */
    GB_HEADER = 0x150,      /* Bytes gb_cart() needs from the start of the ROM. */
    GB_CLOCK_SAVE = 48,     /* Bytes of an MBC3's clock in a .sav file. */
    GB_FRAME_CYCLES = 17556, /* Machine cycles, 1048576 a second: 59.73 frames. */
    GB_RATE_MIN = 4000,
    GB_RATE_MAX = 96000,
};

/* Room for the sound of one gb_run_frame(). Usually it gives half of this: a frame in which the
 * game turns the screen on can last twice as long. */
#define GB_FRAME_SAMPLES(rate) ((rate) / 29 + 2)

/* Buttons, as bits. */
enum {
    GB_RIGHT = 0x01,
    GB_LEFT = 0x02,
    GB_UP = 0x04,
    GB_DOWN = 0x08,
    GB_A = 0x10,
    GB_B = 0x20,
    GB_SELECT = 0x40,
    GB_START = 0x80,
};

typedef enum {
    GB_OK,
    GB_NOT_ROM,    /* Shorter than two banks, or not whole banks. */
    GB_BAD_MAPPER, /* A memory controller this core does not have. */
    GB_COLOR_ONLY, /* A Color-only game without the additional memory in host.color. */
    GB_BAD_RAM,    /* Less cartridge RAM than the cartridge has. */
    GB_BAD_RATE,   /* Outside GB_RATE_MIN and GB_RATE_MAX. */
    GB_NO_BANK,    /* The caller could not give a ROM bank. */
} gb_error_t;

/* What the header says about a cartridge. */
typedef struct {
    uint32_t ram;  /* Bytes of RAM the caller has to give, at most 128 KiB. */
    uint8_t mbc;   /* 0 for none, 1, 2, 3 or 5. */
    bool battery;  /* The RAM and the clock are kept without power: a .sav file. */
    bool clock;    /* An MBC3 with its clock. */
    bool motor;    /* An MBC5 with a motor. It is not run, but bit 3 does not page RAM. */
    bool color;    /* Supports Game Boy Color, including dual-mode games. */
} gb_cart_t;

/* Only Color games need this space. On the original model it can hold extra ROM banks. */
typedef struct {
    uint8_t vram[0x2000];     /* Video bank 1, including the tile attributes. */
    uint8_t wram[6][0x1000];  /* Work banks 2 through 7. */
    uint8_t palette[128];     /* 32 BG and 32 OBJ colours in little-endian BGR555. */
    uint8_t infrared, scratch[4];
    bool palette_dirty;       /* The line callback can clear this after caching colours. */
} gb_color_t;

typedef struct {
    void *user;
    /* Returns the 16 KiB of ROM bank `bank`, always below the size given to gb_init(). Slot 0 is
     * 0000-3FFF and slot 1 is 4000-7FFF. The pointer has to stay good until the next call for the
     * same slot. Slot 0 moves away from bank 0 only on large MBC1 cartridges. NULL ends the
     * emulation with GB_NO_BANK; what the slot had before must stay readable until the
     * call into the core returns. */
    const uint8_t *(*bank)(void *user, int slot, uint32_t bank);
    /* One line of the picture: 160 shades from 0, the lightest, to 3. They are good during the call
     * and need not be aligned. Lines come in order, once a frame. When the game switches the screen
     * off, all 144 come at once, blank, and no more until it is on again. NULL skips the drawing,
     * not its timing. In Color mode each byte indexes color->palette in pairs, from 0 to 63.
     * A blanked display uses 64 (white). Consume the palette with the line. */
    void (*line)(void *user, int y, const uint8_t *shades);
    /* A byte the game sends out of the link port. NULL when nobody listens. */
    void (*serial)(void *user, uint8_t byte);
    /* Supply for CGB mode. If NULL a dual-mode game runs in DMG mode. */
    gb_color_t *color;
} gb_host_t;

/* All that follows is private, except `error` and `breakpoint`. */

typedef struct {
    uint16_t count;
    bool enabled;
} gb_length_t;

typedef struct {
    uint8_t reg, volume, timer;
} gb_envelope_t;

typedef struct {
    uint16_t timer, freq; /* Machine cycles to the next step. */
    bool on;
    uint8_t duty, step;
    gb_length_t length;
    gb_envelope_t envelope;
    /* The sweep, first channel only. */
    uint8_t sweep, sweep_timer;
    bool sweep_on, negated;
    uint16_t shadow;
} gb_pulse_t;

typedef struct {
    uint16_t timer, freq; /* The timer counts half machine cycles. */
    bool on, dac;
    uint8_t shift, position, sample;
    bool read_now; /* The channel read its RAM in the last cycle. */
    gb_length_t length;
} gb_wave_t;

typedef struct {
    uint32_t timer;
    uint16_t lfsr;
    bool on;
    uint8_t reg;
    gb_length_t length;
    gb_envelope_t envelope;
} gb_noise_t;

typedef struct {
    uint32_t at;            /* Emulated up to this cycle. */
    uint16_t div;           /* Divider at cycle zero, always at normal speed. */
    uint32_t left;          /* Cycles to the end of the sample being made. */
    uint32_t count;         /* Cycles in it so far. */
    uint32_t phase;         /* Of the sampling rate against the cycles. */
    uint32_t rate, whole;   /* Samples a second, whole cycles in a sample. */
    uint32_t leak;          /* Of the output capacitor in a sample, in 1/2^32. */
    int32_t sum, capacitor;
    int32_t bias;           /* Of all channels at silence. */
    uint8_t gain[4];        /* Of each channel in the mono mix. */
    gb_pulse_t pulse[2];
    gb_wave_t wave;
    gb_noise_t noise;
    bool power;
    bool step_due;          /* A write to DIV makes the sequencer step in the next cycle. */
    uint8_t step;           /* Of the frame sequencer, 0-7. */
    uint8_t regs[0x20];     /* FF10-FF2F as written. */
    uint8_t wave_ram[16];
} gb_apu_t;

typedef struct {
    uint32_t next;       /* Cycle of the next event. */
    uint32_t line_at;    /* Cycle at dot 0 of the line. */
    uint16_t hblank_dot;
    uint8_t event;
    uint8_t line;        /* LY runs ahead of it at the end of a line. */
    uint8_t lcdc, stat, scy, scx, ly, lyc, bgp, obp[2], wy, wx, dma;
    uint8_t mode, blocked, window_line;
    bool coincidence, window_hit, stat_line, blank_frame;
} gb_ppu_t;

typedef struct {
    uint32_t banks;      /* Of ROM. */
    uint32_t bank[2];    /* In the two slots. */
    uint32_t ram_size, ram_at; /* Offset of the RAM bank paged in. */
    uint32_t sub, at;    /* The clock: cycles into its second, and up to when it is emulated. */
    uint16_t rom_reg;
    uint8_t high, ram_reg, mode;
    uint8_t mbc;
    bool ram_on, clock, motor;
    bool ram_plain;      /* A000-BFFF is a whole bank of RAM now. */
    uint8_t latch, regs[5], latched[5];
} gb_mapper_t;

typedef struct gb {
    /* Half normal machine cycles (two dots) since gb_run_frame, and the next event. */
    uint32_t now, next;
    uint8_t cycle;        /* Time per CPU machine cycle, 2 normally and 1 at double speed. */
    bool prepare_speed;
    uint16_t pc, sp;
    uint8_t r[8];        /* B C D E H L F A, as opcodes number them. */
    uint8_t attention;   /* The next fetch has to look at the fields below. */
    uint8_t stop;        /* Look whether the frame is over. */
    uint8_t requested, enabled; /* IF and IE. */
    uint8_t ime, ime_next;      /* EI takes effect one instruction late. */
    bool halted, halt_bug, locked;
    bool breakpoint;     /* LD B,B has run. Test programs say with it that they are done. */
    bool frame_done;
    uint8_t error;       /* A gb_error_t. Not GB_OK when the emulation cannot go on. */

    /* The only pointers. A save state leaves them out and takes the banks from `mapper`. */
    struct {
        const uint8_t *rom[2];
        uint8_t *ram;
        uint8_t *work[2], *video; /* C000-DFFF and 8000-9FFF as seen by the CPU. */
        gb_host_t host;
        int16_t *pcm;
    } link;
    uint32_t pcm_count, pcm_room;

    uint32_t limit_next;
    uint32_t timer_next, tima_at, reload_at;
    uint16_t div;        /* The 16-bit divider at cycle 0. DIV is its top byte. */
    uint8_t tima, tma, tac;
    bool overflow;       /* TIMA has wrapped and TMA is loaded in the next cycle. */

    uint32_t serial_next;
    uint8_t sb, sc, serial_bits;

    uint8_t buttons, p1;

    uint8_t dma_page, dma_index, dma_start_page, dma_wait;
    bool dma_on;

    uint8_t vbk, svbk, opri, palette_index[2];
    uint16_t hdma_source, hdma_dest, hold, speed_wait;
    uint8_t hdma;
    bool general_dma;

    gb_ppu_t ppu;
    gb_mapper_t mapper;
    gb_apu_t apu;

    uint8_t hram[0x7f];
    uint8_t oam[0xa0];
    uint8_t wram[0x2000];
    uint8_t vram[0x2000];
} gb_t;

/* Reads the header, the first GB_HEADER bytes of a ROM of `rom_size` bytes. */
gb_error_t gb_cart(const uint8_t *header, uint32_t rom_size, gb_cart_t *cart);

/* Puts the cartridge in and switches on. Asks for banks 0 and 1. `ram` has at least the bytes that
 * gb_cart() tells, and holds the .sav file or zeros. It may be NULL when that is 0. The core keeps
 * a copy of `host`. `rate` is in samples a second. */
gb_error_t gb_init(gb_t *gb, const gb_host_t *host, uint32_t rom_size, uint8_t *ram,
                   uint32_t ram_size, uint32_t rate);

/* Runs to the end of the picture, or while the screen is off for the time of one, with these
 * buttons held. Returns the samples written to `pcm`, mono, at most `room`; see GB_FRAME_SAMPLES.
 * What has no room is lost. `pcm` may be NULL. After an error it does nothing. */
uint32_t gb_run_frame(gb_t *gb, uint8_t buttons, int16_t *pcm, uint32_t room);

/* What the CPU would read, without VRAM, OAM and registers, which give 0xff. For tests. */
uint8_t gb_peek(const gb_t *gb, uint16_t addr);

/* The clock of an MBC3, as other emulators keep it after the RAM in a .sav file: ten words of
 * registers and the UNIX time of the save. Loading also takes the older form of 44 bytes and moves
 * the clock on by the time since. It returns false if the size is wrong or there is no clock. */
void gb_clock_save(gb_t *gb, uint64_t unix_time, uint8_t out[GB_CLOCK_SAVE]);
bool gb_clock_load(gb_t *gb, const uint8_t *data, size_t size, uint64_t unix_time);

/* Moves the clock on by time the game did not run. */
void gb_clock_pass(gb_t *gb, uint32_t seconds);
