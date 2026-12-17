/* The screen, an ST7789V2.
 *
 * It runs in its own orientation, where one of its lines is one column of our picture, and it
 * refreshes them from left to right. docs/rendering.md explains why that matters. Only one task may
 * use it. */
#pragma once

#include <stddef.h>
#include <stdint.h>

enum {
    PANEL_W = 240,
    PANEL_ROWS = 136, /* Pixels in a column. The last one is outside the glass. */
    PANEL_GROUP = 16, /* The most columns that are sent at once. */
};

/* Wakes the panel up with a black picture. The backlight stays off. Takes about 150 ms. */
void panel_start(void);

/* 0 is off, 255 is full. */
void panel_backlight(uint8_t level);

/* A buffer for PANEL_GROUP columns, aligned to 16 bytes. Waits until one is free. */
uint16_t *panel_buffer(void);

/* Where the next columns go. Call it once per picture and send the first group soon after.
 *
 * Waits until the previous picture is sent and the panel has started to show it, so a loop that draws
 * and sends runs at the panel's 59.5 pictures per second. Then it waits until the refresh is out of the
 * way: at most 2 ms, and not at all nine times out of ten. */
void panel_window(int x, int columns);

/* Sends the buffer that panel_buffer returned last and comes back at once. Pixels are RGB565 in
 * native byte order, column after column. */
void panel_send(int columns);

/* Waits until everything is sent. */
void panel_wait(void);

/* The line that is being refreshed right now, counted from the start of the panel's frame. Waits until
 * everything is sent, because the panel answers on the same wire. */
int panel_line(void);

/* Reads `n` bytes that the panel answers to a command, after `skip` bits without meaning. */
void panel_read(uint8_t command, int skip, uint8_t *out, size_t n);
