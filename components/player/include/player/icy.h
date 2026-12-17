/* Names of songs out of the sound: a server asked with "Icy-MetaData: 1" puts a block of text
 * after every `icy-metaint` bytes of sound, one byte of length in 16s and then text such as
 * StreamTitle='Artist - Title';StreamUrl='';. The text is from strangers: any bytes, any length,
 * quotes inside, cut short. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cardos/play.h"

enum { PLAYER_RAW_MAX = 255 }; /* Bytes of a title that are looked at. */

typedef struct {
    char says[OS_SAYS_MAX + 1]; /* The last title, "" for none. */
    bool fresh;                 /* `says` changed. The caller clears it. */

    /* The rest is private. */
    bool block, taking;
    uint8_t match; /* Bytes of "StreamTitle='" found so far. */
    uint16_t meta; /* Bytes of the block still to come. */
    uint16_t raw_length;
    uint32_t every, left; /* Bytes of sound between two blocks, and until the next. */
    char raw[PLAYER_RAW_MAX];
} player_icy_t;

/* `every` is icy-metaint, 0 when the stream has no names. */
void player_icy_start(player_icy_t *s, uint32_t every);

/* Takes the blocks of text out of `size` bytes of the body, in place, and returns how many bytes
 * of sound are left at the front. */
size_t player_icy_strip(player_icy_t *s, uint8_t *data, size_t size);
