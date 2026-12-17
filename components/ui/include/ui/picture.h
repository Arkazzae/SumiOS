/* Pictures the system draws for its own cards, each on a 96 x 96 RGB565 surface, and the small
 * picture of any card. Times are in seconds. */
#pragma once

#include "gfx/shape.h"

/* The main colour of each picture, for gfx_palette_colour. */
enum { UI_TIMER_COLOUR = 0xfc40, UI_RECORDING_COLOUR = 0xc103, UI_LIST_COLOUR = 0xfea1 };

enum { UI_LEVELS = 13 }; /* Bars of a recording. */

/* The time left on a ring. At 0 the ring is full. */
void ui_picture_timer(gfx_surface_t *s, int left, int total, bool paused);

/* The time so far over bars of the sound, 0 to 255 each, or flat bars when `levels` is NULL. */
void ui_picture_recording(gfx_surface_t *s, int seconds, const uint8_t *levels);

/* How many things are left on a list, and the word for them, such as left. */
void ui_picture_list(gfx_surface_t *s, int left, const char *caption);

enum { UI_THUMB = 34 };

/* A UI_THUMB x UI_THUMB picture from a 96 x 96 one, each pixel the average of what it covers. */
void ui_thumb(const gfx_image_t *picture, uint16_t *out);
