#pragma once
#include "sumios.h"

/* The colours of a background, as the system computes them from a picture: 3 rows of 5, RGB. */
typedef struct {
    uint8_t rgb[3][5][3];
} backdrop_t;
