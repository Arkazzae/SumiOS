#pragma once

#include <stdbool.h>

enum {
    S3_KEY_BACKSPACE = 8,
    S3_KEY_TAB = 9,
    S3_KEY_ENTER = 13,
    S3_KEY_ESC = 27,
    S3_KEY_LEFT = 256,
    S3_KEY_RIGHT,
    S3_KEY_UP,
    S3_KEY_DOWN,
};

/* True after the TCA8418 matrix and configuration registers read back correctly. */
bool s3_keys_init(void);

/* Poll one FIFO entry. Returns a launcher key press, or zero on silence, release or bus error. */
int s3_key(void);

/* In text mode, the arrows type punctuation unless Fn is held. */
int s3_key_typing(bool typing);

/* Raw level, true while G0 is held. Available even if keyboard setup failed. */
bool s3_button(void);
