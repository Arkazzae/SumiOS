/* A cartridge occupies the same block as the file list, never at the same time. */
#pragma once

#include "gb/gb.h"
#include "sumios.h"

/* Files on the card always have a .gb or .gbc suffix, even one named Flux Flip.gb. */
#define GB_BUILTIN "Flux Flip"

enum { GB_PAGES = (OS_BLOCK_MAX - sizeof(gb_t)) / GB_BANK, LCD_W = 150, LCD_X = 45 };

typedef struct {
    gb_t gb;
    /* Battery RAM, optional clock, cached ROM pages and optional Color banks. */
    uint8_t bytes[];
} console_t;

typedef struct {
    console_t *console;
    gb_cart_t cart;
    os_file_t *rom, *file;
    char save[OS_PATH_MAX + 1];
    uint32_t size, offset, length, ram_end;
    int slot[2], pages, misses;
    uint32_t bank[GB_PAGES], age[GB_PAGES], tick;
    bool writing, sound;
    int16_t pcm[GB_FRAME_SAMPLES(OS_VOICE_RATE)];
    gfx_surface_t *surface;
    union {
        struct {
            uint16_t colour[3 * 16 * 16 + 1];
            uint8_t previous[LCD_W];
        };
        struct {
            uint32_t palette[65], previous_rgb[LCD_W];
        };
    };
} machine_t;

typedef enum { IO_DONE, IO_MORE, IO_FAILED } transfer_t;

/* A message on failure. Finish reading a save with machine_transfer before playing. */
const char *machine_open(machine_t *m, const char *name, bool paired);
void machine_close(machine_t *m);
bool machine_frame(machine_t *m, gfx_surface_t *s, uint8_t buttons);
void machine_sound(machine_t *m, bool on);
bool machine_save(machine_t *m);
transfer_t machine_transfer(machine_t *m);
