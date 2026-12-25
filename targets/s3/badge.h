/* A word on a small sheet at the top, over whatever the picture is. */
#pragma once

#include <stdint.h>

/* Draws the part of it that lies in a finished strip: `columns` columns from
 * `x`, both multiples of 8, as gfx_stream writes them. The picture under it
 * stays as it is in the memory of its owner. */
void s3_badge(const char *text, unsigned x, unsigned columns, uint16_t *strip);
