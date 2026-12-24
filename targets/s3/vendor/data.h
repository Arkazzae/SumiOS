/* The static data of the closed libraries, apart from ours. */
#pragma once

/* Writes them as the linker made them, and those that the ROM's half of the
 * Bluetooth controller has at fixed places as the chip's start leaves them. A
 * driver that was cut off has left them anywhere, and between two drivers the
 * memory may have been somebody else's. On CPU1 before anything else, or on
 * CPU0 with CPU1 in its reset. The layout has to name the libraries' part, see
 * alone.ld. */
void vd_load(void);
