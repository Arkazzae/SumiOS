/* The system screens on the device: the frame loop with the keyboard, G0, the battery and the
 * stored settings around the shell. */
#pragma once

#include "shell/shell.h"

/* Shows the boot screen, starts everything the screens need and runs them on core 1. Returns at
 * once. `config` has to stay valid. */
void screen_start(const shell_config_t *config);

/* Takes a key as if it had been typed. For tests that drive the device over USB. */
void screen_key(os_key_t key);

/* How long the screen was dark in all, up to `now`, as awake_dark_us. Only for the screen task. */
int64_t screen_dark_us(int64_t now);

/* The apps folder on the card may have changed: it is read again once no app is open and the store
 * is idle. */
void screen_card(void);

/* The flash of the app with the id `id` is about to be erased or written over: home stops reading
 * its pictures. Returns once the screen task has let go of them. */
void screen_forget(const char id[16]);
