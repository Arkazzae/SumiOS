/* G0, the button on the side. */
#pragma once

#include <stdbool.h>

/* Call after keyboard_start. A press or a release wakes keyboard_next. */
void button_start(void);

bool button_down(void);
