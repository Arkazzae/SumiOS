#pragma once

#include "board/keyboard.h"

/* Turns an event of the TCA8418 into a key. False for codes that no key of this board can send. The
 * chip counts 7 rows of 8, which are wired to our 4 rows of 14 in pairs of columns. */
static inline bool key_decode(uint8_t code, key_event_t *event)
{
    unsigned n = (code & 127u) - 1, row = n / 10, column = n % 10;
    if (n >= 70 || column > 7)
        return false;
    event->key = (uint8_t)(column % 4 * 14 + row * 2 + column / 4);
    event->down = code >> 7;
    return true;
}
