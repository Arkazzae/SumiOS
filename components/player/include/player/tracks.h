/* The list an app hands over, kept by the system: the texts copied, the pictures where they are. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sumios/play.h"

typedef struct {
    os_track_t list[OS_TRACKS_MAX]; /* Pointing into `text`, and at the app's pictures. */
    uint8_t count;
    uint32_t live; /* Bit i: track i is a stream, not a file. */
    char text[OS_TRACKS_TEXT];
} player_tracks_t;

/* False, leaving `t` as it was, when the list breaks a limit of play.h or a source is neither
 * http://, https:// nor a path. */
bool player_tracks_copy(player_tracks_t *t, const os_track_t *tracks, int count);

/* Draws a picture into RGB565 pixels, `stride` pixels apart from one row to the next. */
void player_picture(const os_picture_t *p, uint16_t *to, size_t stride);
