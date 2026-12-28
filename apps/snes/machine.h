#pragma once
#include "snes/snes.h"
#include "sumios.h"

#define SNES_BUILTIN "Sky Post"
enum { LCD_W = 180, LCD_X = 30, CACHE_SLOTS = 72, MAX_MISSES = 96 };
typedef struct {
    snes_t snes;
    os_file_t *rom;
    char save[OS_PATH_MAX + 1];
    unsigned offset, slots, misses, clock;
    uint16_t bank[CACHE_SLOTS];
    unsigned age[CACHE_SLOTS];
    uint8_t *cache;
    /* Two initial pages live outside the block. The cartridge header
     * determines how much of the block we can use for further pages. */
    uint8_t first[2][SNES_PAGE];
    gfx_surface_t *surface;
    uint32_t previous[LCD_W];
    uint8_t index[LCD_W], weight[LCD_W];
    unsigned next_y, row;
} machine_t;

const char *snes_open(machine_t *m, const char *name);
void snes_close(machine_t *m);
bool snes_save(machine_t *m);
const char *snes_play(machine_t *m, gfx_surface_t *screen, uint16_t buttons);
