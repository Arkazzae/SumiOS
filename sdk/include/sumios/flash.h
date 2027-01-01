/* Data in flash, for what an app only reads and what is too large for its memory. A piece of some
 * hundred KB goes into pages of the flash where no app is, and is read there through an ordinary
 * pointer.
 *
 * The pieces are there until close() has returned. The table that os_become opens next has none. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

enum { OS_FLASH_STEP = 4096 };

/* How many bytes are free for all the pieces that are still to come, 0 when flash is full of apps.
 * `longest` gets the most that one piece can have, and can be NULL. Only the calls below change it. */
size_t os_flash_room(size_t *longest);

/* Begins a piece of `size` bytes, and gives up one that is not finished. False when it does not fit. */
bool os_flash_start(size_t size);

/* Adds the next OS_FLASH_STEP bytes of the piece, and in the last call what is left. Returns where
 * the piece begins, in every call the same address, a multiple of OS_FLASH_STEP. What has been added
 * can be read there at once, and after the last byte 16 zeros follow. Takes about 30 ms, and much
 * less when flash has these bytes there from the last time.
 *
 * NULL when they could not be written, and the piece is gone. */
const void *os_flash_add(const void *data, size_t size);
