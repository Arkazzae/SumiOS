/* Keys, by what they mean. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Any other code is a character in Unicode, with Shift and Caps applied. Alt and a letter give one
 * with an accent: Alt and a are ą. */
enum {
    OS_KEY_BACKSPACE = 8,
    OS_KEY_TAB = 9,
    OS_KEY_ENTER = 13,
    OS_KEY_ESC = 27,
    OS_KEY_DELETE = 127,
    OS_KEY_UP = 0xF700,
    OS_KEY_DOWN,
    OS_KEY_LEFT,
    OS_KEY_RIGHT,
};

/* OS_CYRILLIC is no key: the character is from the Cyrillic layout, and in the Latin one its key
 * has another. */
enum { OS_SHIFT = 1, OS_CTRL = 2, OS_ALT = 4, OS_OPT = 8, OS_FN = 16, OS_CYRILLIC = 32 };

typedef enum { OS_PRESS, OS_REPEAT, OS_RELEASE } os_key_kind_t;

typedef struct {
    uint16_t code;
    uint8_t held;       /* OS_SHIFT and the others. */
    os_key_kind_t kind; /* A key that stays down repeats after 350 ms, then every 90 ms. */
} os_key_t;

/* The character as UTF-8, for text fields. Returns its length, 0 if the key is not for typing. */
static inline size_t os_key_text(const os_key_t *key, char out[3])
{
    unsigned c = key->code;
    if (key->kind == OS_RELEASE || c < 32 || c == OS_KEY_DELETE || c >= OS_KEY_UP ||
        key->held & (OS_CTRL | OS_OPT) || (key->held & OS_ALT && c < 128))
        return 0;
    if (c < 0x80) {
        out[0] = (char)c;
        return 1;
    }
    size_t n = 0;
    if (c < 0x800) {
        out[n++] = (char)(0xC0 | c >> 6);
    } else {
        out[n++] = (char)(0xE0 | c >> 12);
        out[n++] = (char)(0x80 | (c >> 6 & 63));
    }
    out[n++] = (char)(0x80 | (c & 63));
    return n;
}

/* The arrows share their keys with ; , . and /. Normally these keys are arrows. While somebody
 * types text they are characters, and arrows together with Fn. The key in the top left corner is
 * Esc in both cases, and ` together with Fn. Off when an app opens. */
void os_typing(bool on);
