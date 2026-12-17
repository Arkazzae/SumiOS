/* Keys, by what they mean. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* 32 to 126 are the characters themselves, with Shift and Caps applied. */
enum {
    OS_KEY_BACKSPACE = 8,
    OS_KEY_TAB = 9,
    OS_KEY_ENTER = 13,
    OS_KEY_ESC = 27,
    OS_KEY_DELETE = 127,
    OS_KEY_UP = 256,
    OS_KEY_DOWN,
    OS_KEY_LEFT,
    OS_KEY_RIGHT,
};

enum { OS_SHIFT = 1, OS_CTRL = 2, OS_ALT = 4, OS_OPT = 8, OS_FN = 16 };

typedef enum { OS_PRESS, OS_REPEAT, OS_RELEASE } os_key_kind_t;

typedef struct {
    uint16_t code;
    uint8_t held;       /* OS_SHIFT and the others that are down as well. */
    os_key_kind_t kind; /* A key that stays down repeats after 350 ms, then every 90 ms. */
} os_key_t;

/* The arrows share their keys with ; , . and /. Normally these keys are arrows. While somebody
 * types text they are characters, and arrows together with Fn. The key in the top left corner is
 * Esc in both cases, and ` together with Fn. Off when an app opens. */
void os_typing(bool on);
