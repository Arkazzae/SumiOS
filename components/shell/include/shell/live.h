/* The list that plays, as home and the strip know it. Plain data, like link_t: the caller owns it,
 * changes it only between calls into the shell and then calls shell_played. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sumios/play.h"

enum {
    LIVE_TEXT_MAX = 95, /* Bytes of the title and the line, cut at a whole character. */
    LIVE_ID = 16,       /* Bytes of the id of an app. */
};

typedef struct {
    uint8_t state;        /* os_play_state_t, OS_SILENT when nothing plays. */
    uint8_t why;          /* os_play_why_t, while waiting or broken. */
    uint8_t track, count; /* `count` is 0 when there is no list. */
    bool live;
    uint16_t colour;
    uint32_t seconds, length; /* Played of this track, and its length, 0 when not known. */
    /* Readable for as long as it is given here, or NULL: then the first letter of the title
     * stands for it. */
    const os_picture_t *picture;
    char title[LIVE_TEXT_MAX + 1], line[LIVE_TEXT_MAX + 1];
    char says[OS_SAYS_MAX + 1]; /* What the stream says it plays, "" when nothing. */
    char owner[LIVE_ID];        /* The id of the app whose list it is, zeros when none. */
} live_play_t;
