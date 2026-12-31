#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Single caller. Call s3_panel_light after the first complete frame.
 * Success means SPI2 completed the writes. Use the reads to check the panel. */
bool s3_panel_init(void);
bool s3_panel_resume(void); /* take over a lit panel from the loader, once */
void s3_panel_light(uint8_t level);
bool s3_panel_draw(const uint16_t *pixels); /* 240 x 135, row-major native RGB565 */
bool s3_panel_rows(unsigned y, unsigned rows, const uint16_t *pixels); /* full-width, row order */
uint32_t s3_panel_probe(void);              /* 24-bit RDDID, zero for stuck SDA */
uint8_t s3_panel_madctl(void);             /* expect 0x6c */
/* Optional diagnostic. Three raw bytes following the RAMRD dummy byte. */
bool s3_panel_read(unsigned x, unsigned y, uint32_t *raw);

/* The pieces display.c builds on. The caller drives CS for commands. */
void s3_panel_bus(void); /* reset SPI2 and set it up as s3_panel_init does */
bool s3_panel_command(uint8_t code, const uint8_t *args, unsigned count);
uint32_t s3_panel_register(uint8_t code, unsigned clocks); /* bit-banged, deselects */
/* After RAMWR: an even number of pixels through the FIFO, 64 bytes at a time.
 * False and deselected if a burst does not end. */
bool s3_panel_pixels(const uint16_t *pixels, unsigned count);
