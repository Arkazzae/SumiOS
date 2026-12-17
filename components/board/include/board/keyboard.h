/* The keyboard, 4 rows of 14 keys read by a TCA8418. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Keys are numbered by where they are: row * 14 + column, from the top left. What is printed on them
 * is not the driver's business. */
enum { KEY_COUNT = 56 };

typedef struct {
    uint8_t key;
    bool down;
} key_event_t;

void keyboard_start(void);

/* Waits up to `ms` for the next event. The chip keeps the last ten, so nothing is lost while the
 * caller is busy for a moment. Only one task may call it. */
bool keyboard_next(key_event_t *event, int ms);

/* Makes keyboard_next return false at once, so its caller can look at something else, such as G0.
 * Safe in an interrupt. */
void keyboard_wake(void);
