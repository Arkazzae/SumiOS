#pragma once

#include "system/keymap.h"

enum {
    S3_KEY_BACKSPACE = OS_KEY_BACKSPACE,
    S3_KEY_TAB = OS_KEY_TAB,
    S3_KEY_ENTER = OS_KEY_ENTER,
    S3_KEY_ESC = OS_KEY_ESC,
    S3_KEY_LEFT = OS_KEY_LEFT,
    S3_KEY_RIGHT = OS_KEY_RIGHT,
    S3_KEY_UP = OS_KEY_UP,
    S3_KEY_DOWN = OS_KEY_DOWN,
};

/* True after the TCA8418 matrix and configuration registers read back correctly. */
bool s3_keys_init(void);

/* Esc or Enter still held at setup, or zero. */
uint16_t s3_keys_boot(void);

/* Consume one FIFO event, or issue one due repeat when the FIFO is empty. */
bool s3_key_event(keymap_t *map, int64_t now, os_key_t *out);

/* The FIFO holds more, and the last read of it worked. A repeat does not count. */
bool s3_keys_waiting(void);
enum { S3_KEYS_MOST = 10 }; /* The depth of the FIFO. */

/* Raw level, true while G0 is held. Available even if keyboard setup failed. */
bool s3_button(void);

/* A lost FIFO transaction cancels a pending boot choice. */
bool s3_keys_lost(void);
