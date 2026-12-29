#pragma once
#include "choose.h"
#include "../desktop.h"

/* After the shell has started and before its first picture. Shows the window
 * when there is something to choose, and otherwise neither draws nor waits
 * nor asks for a key. A key pressed before the desktop is there never reaches
 * it. Never START_WINDOW. It comes before the PIN: whoever chooses has to type
 * that first (s3_home_choose). */
s3_next_t s3_start_screen(desktop_t *d);

#ifndef __XTENSA__
uint32_t s3_start_cycles(void); /* The host test's clock. */
#endif
