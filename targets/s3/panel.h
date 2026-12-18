#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Single caller. Init leaves the backlight off until the first complete frame.
 * Success means SPI2 completed the writes. Use the reads to check the panel. */
bool s3_panel_init(void);
bool s3_panel_draw(const uint16_t *pixels); /* 240 x 135, row-major native RGB565 */
uint32_t s3_panel_probe(void);              /* 24-bit RDDID, zero for stuck SDA */
uint8_t s3_panel_madctl(void);             /* expect 0x6c */
/* Optional diagnostic. Three raw bytes following the RAMRD dummy byte. */
bool s3_panel_read(unsigned x, unsigned y, uint32_t *raw);
