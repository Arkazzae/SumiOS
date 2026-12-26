/* A PICO-8 player. All state, including compiler scratch, belongs to the caller. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    P8_CART_MAX = 160 * 1024,
    P8_SIZE = 128,
    P8_RATE = 11025,
    P8_SAMPLES = 368,
    P8_SAVE = 256,
    P8_SCREEN = 0x6000,
    P8_DATA = 0x5e00,
    P8_LEFT = 1,
    P8_RIGHT = 2,
    P8_UP = 4,
    P8_DOWN = 8,
    P8_O = 16,
    P8_X = 32
};
typedef enum { P8_OK, P8_BAD_CART, P8_SYNTAX, P8_RUNTIME, P8_FULL, P8_BUDGET } p8_result_t;

typedef struct {
    int32_t n;
    uint8_t type;
} p8_value_t;

typedef struct {
    uint8_t op, extra;
    uint16_t arg;
} p8_ins_t;

typedef struct {
    p8_value_t key, value;
    uint16_t next;
} p8_cell_t;

typedef struct {
    int id, note, end, samples, length;
    uint32_t phase, step, noise;
    bool loop, music;
} p8_voice_t;

typedef struct {
    uint8_t ram[0x8000];
    p8_result_t error;
    unsigned line, fps, ticks, samples, seed;
    uint8_t buttons, pressed, held[6], pen, draw[16], display[16];
    int x0, y0, x1, y1, cam_x, cam_y, cursor_x, cursor_y, line_x, line_y;
    unsigned transparent, pattern_bits;
    bool saved, dirty, stopped, yielded;
    p8_voice_t voice[4];
    int pattern, music_left;
    int budget, pc, base, sp, depth, phase;
    unsigned count, names, strings, numbers, free_cell, next_string, next_table;
    uint16_t hooks[4];
    /* The file gives way to source and bytecode, then source gives way to the heap.
     * Their peak sizes don't add up at any point in the lifetime of a cartridge. */
    union {
        uint8_t cart[P8_CART_MAX + 1];
        struct {
            uint8_t compressed[132 * 1024], window[32768], rows[2][640];
        };
        struct {
            union {
                struct {
                    char source[65536 + 2];
                    uint16_t locals[256], slots[256];
                };
                struct {
                    p8_value_t stack[512];
                    struct {
                        uint16_t pc, base, sp;
                    } calls[48];
                    p8_cell_t cells[2750];
                    uint16_t tables[384], pending[384];
                    uint8_t marked[384], live[128];
                    char temp[128][96];
                };
            };
            p8_ins_t code[12288];
            p8_value_t globals[1024];
            uint16_t name[1024], hash[1024];
            char pool[16384];
            int32_t constants[1024];
        };
    };
} p8_t;

/* The input may be p->cart. Optional save data is installed before any code runs.
 * On success p8_frame executes one tick, including the first call of _init. */
p8_result_t p8_load(p8_t *p, const void *cart, size_t size, const uint8_t save[P8_SAVE]);
p8_result_t p8_frame(p8_t *p, uint8_t buttons, int16_t pcm[P8_SAMPLES], size_t *samples);
uint8_t p8_pixel(const p8_t *p, unsigned x, unsigned y);
extern const uint32_t p8_colours[32];
