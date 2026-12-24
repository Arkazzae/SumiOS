/* The static data of the closed libraries, apart from ours. */
#pragma once

/* Writes them as the linker made them. A driver that was cut off has left them
 * anywhere, and between two drivers the memory may have been somebody else's.
 * On CPU1 before anything else, or on CPU0 with CPU1 in its reset. The layout
 * has to name them, see alone.ld. */
void vd_load(void);
