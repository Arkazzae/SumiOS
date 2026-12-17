/* The system screens on the device: the frame loop with the keyboard, G0, the battery and the
 * stored settings around the shell. */
#pragma once

#include "shell/shell.h"

/* Shows the boot screen, starts everything the screens need and runs them on core 1. Returns at
 * once. `config` has to stay valid. */
void screen_start(const shell_config_t *config);

/* Takes a key as if it had been typed. For tests that drive the device over USB. */
void screen_key(os_key_t key);
