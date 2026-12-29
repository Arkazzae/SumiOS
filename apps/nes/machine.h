#pragma once

#include "nes/nes.h"
#include "sumios.h"

/* Card names always include their .nes suffix, so even Orbit Rush.nes
 * on a card is distinct from this entry when restoring the selection. */
#define NES_BUILTIN "Orbit Rush"

enum {
    IMAGE_MAX = 768 * 1024 + 16 + 512,
    CACHE_PAGES = 20, MAX_MISSES = 16,
    CACHE_SLOTS = CACHE_PAGES * (NES_PAGE / NES_PATTERN),
    LCD_W = 180, LCD_X = 30, BLOCKS = NES_WIDTH / 16
};

typedef struct {
    nes_t nes;
    uint8_t image[CACHE_PAGES * NES_PAGE + 16 + 512];
} console_t;

typedef struct {
    console_t *console;
    os_file_t *rom, *file;
    char save[OS_PATH_MAX + 1];
    const char *error;
    uint32_t size, offset;
    uint32_t age[CACHE_SLOTS], tick;
    uint16_t bank[CACHE_SLOTS];
    uint8_t slot[NES_SLOTS], pins[CACHE_SLOTS];
    unsigned misses;
    bool reading, writing, sound;
    int16_t pcm[NES_FRAME_SAMPLES];
    gfx_surface_t *surface;
    uint32_t previous[LCD_W], kept[NES_WIDTH / 4 + 1];
    uint8_t index[LCD_W], weight[LCD_W], first[BLOCKS + 1], shift;
    unsigned next_y, row;
} machine_t;

typedef enum { IO_DONE, IO_MORE, IO_FAILED } transfer_t;

const char *nes_machine_open(machine_t *m, const char *name);
void nes_machine_close(machine_t *m);
void nes_machine_sound(machine_t *m, bool on);
/* s is NULL for a frame that nobody will see. */
bool nes_machine_frame(machine_t *m, gfx_surface_t *s, uint8_t buttons);
bool nes_machine_save(machine_t *m);
transfer_t nes_machine_transfer(machine_t *m);
