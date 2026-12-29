#pragma once
#include "snes/snes.h"
#include "sumios.h"

#define SNES_BUILTIN "Sky Post"
enum { LCD_W = 180, LCD_H = 135, LCD_X = 30 };
/* A frame that needs more than 96 KB from the card stops the game. */
enum { CACHE_SLOTS = 255, NO_SLOT = 255, OWN_SLOTS = 4, HEADS = 128, MOST_USES = 15,
       MAX_MISSES = 96 * 1024 / SNES_PAGE };
typedef struct {
    snes_t snes;
    os_file_t *rom;
    char save[OS_PATH_MAX + 1];
    unsigned offset, slots, used, hand, misses;
    uint16_t bank[CACHE_SLOTS];
    uint8_t uses[CACHE_SLOTS], next[CACHE_SLOTS], head[HEADS];
    uint8_t *cache;
    /* The first pages live outside the block. The cartridge header
     * determines how much of the block we can use for further ones. */
    _Alignas(4) uint8_t own[OWN_SLOTS][SNES_PAGE];
    gfx_surface_t *surface;
    uint32_t previous[LCD_W];
    unsigned next_y, row;
} machine_t;

const char *snes_open(machine_t *m, const char *name);
void snes_close(machine_t *m);
bool snes_save(machine_t *m);
const char *snes_play(machine_t *m, gfx_surface_t *screen, uint16_t buttons);
