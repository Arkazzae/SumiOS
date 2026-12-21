/* For the system only: sdk/exports.h does not have it, so an app that calls it is no package. */
#pragma once

#include <stdint.h>

/* The sine of an angle in 1/65536 of a turn, in 1/32768, from the table that draws arcs. */
int32_t gfx_sine(uint32_t angle);
