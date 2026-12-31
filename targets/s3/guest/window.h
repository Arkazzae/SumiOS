#pragma once
#include "choose.h"
#include "../desktop.h"

/* After the shell has started and before its first picture. A key pressed
 * before the desktop is there never reaches it. Never START_WINDOW. It
 * resumes the loader's result, or offers the shortcut once on older boards.
 * s3_home_route waits for the PIN before opening a page. */
s3_next_t s3_start_screen(desktop_t *d);

#ifndef __XTENSA__
uint32_t s3_start_cycles(void); /* The host test's clock. */
#endif
