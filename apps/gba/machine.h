#pragma once
#include "gba/gba.h"
#include "sumios.h"

#define GBA_BUILTIN "Sun Run"
enum { LCD_W = 202, LCD_X = 19 };
typedef struct {
    gba_t *gba;
    os_file_t *rom, *scratch;
    char save[OS_PATH_MAX + 1];
    gfx_surface_t *surface;
    uint32_t previous[LCD_W];
    uint8_t index[LCD_W], weight[LCD_W];
    unsigned next_y, row;
} machine_t;

const char *gba_open(machine_t *m, const char *name);
void gba_close(machine_t *m);
bool gba_save(machine_t *m);
const char *gba_play(machine_t *m, gfx_surface_t *screen, uint16_t buttons);
