#pragma once
#include "gfx/types.h"

enum { HOME, COUNTDOWN, STOPWATCH, QR, SYSTEM, NOTES };
typedef struct {
    unsigned view, selection, elapsed;
    bool running, keyboard, panel;
} desktop_t;

extern uint16_t pixels[GFX_W * GFX_H];
enum { GO_HOME = 512 };
bool dispatch(desktop_t *d, int key);
void render(const desktop_t *d, int offset);
bool exercise(desktop_t *d, unsigned step);
enum { FRAME_COUNT = 12 };
