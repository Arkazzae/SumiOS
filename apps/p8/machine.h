#pragma once
#include "p8/p8.h"
#include "sumios.h"

#define P8_BUILTIN "Glow Tide"
enum { LCD_X = 56, LCD_Y = 3 };
typedef struct {
    p8_t *p;
    os_file_t *rom;
    uint32_t size, offset;
    char save[OS_PATH_MAX + 1], why[96];
    const char *error;
    bool sound;
    uint16_t colours[32];
    int16_t pcm[P8_SAMPLES];
} machine_t;

bool p8_open(machine_t *m, const char *name);
void p8_close(machine_t *m);
bool p8_read(machine_t *m);
bool p8_save(machine_t *m);
void p8_sound(machine_t *m, bool on);
bool p8_tick(machine_t *m, uint8_t buttons);
void p8_present(machine_t *m, gfx_surface_t *s);
