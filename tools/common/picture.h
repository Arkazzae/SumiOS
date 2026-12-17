/* Compares what was drawn with an approved picture. For tests. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* True when the file at `path` is a PNG of exactly these pixels, RGB565 row by row. If it is
 * missing or different, the new picture goes to build/pictures with the same path, to look at and
 * copy over the approved one when the change is intended. */
bool picture_same(const char *path, const uint16_t *pixels, int w, int h);
