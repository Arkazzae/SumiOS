/* Writes pictures of the screen. Only for tools and tests, the device never saves PNG. */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Encodes 8-bit RGB, three bytes per pixel and no padding. Returns memory to free, its length in `*size`.
 * The same pixels always give the same bytes, so two pictures can be compared as files. */
uint8_t *png_encode(const uint8_t *rgb, int w, int h, size_t *size);
