#pragma once
#include "gba/gba.h"
#include "sumios.h"

#define GBA_BUILTIN "Sun Run"
enum { LCD_W = 202, LCD_X = 19 };
typedef struct {
    gba_t *gba;
    uint32_t frames;
    os_file_t *rom, *scratch;
    char save[OS_PATH_MAX + 1];
    uint32_t size, searched, id;
    gba_chip_t chip;
    bool found, ready, scaling;
    gfx_surface_t *surface;
    uint32_t previous[LCD_W], colours[1024];
    uint16_t source[240];
    uint8_t index[LCD_W], weight[LCD_W];
    unsigned next_y, row;
    gba_rows_t rows;
} machine_t;

/* Open the game, then call gba_load until it is ready or returns an error. */
const char *gba_open(machine_t *m, const char *name);
const char *gba_load(machine_t *m);
void gba_close(machine_t *m);
bool gba_save(machine_t *m);
const char *gba_play(machine_t *m, gfx_surface_t *screen, uint16_t buttons);
