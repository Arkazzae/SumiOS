/* The answer of a stream server: status, headers and a body that may come in chunks. Bytes arrive
 * in pieces of any size. Old servers answer "ICY 200 OK" and some end lines with a bare LF. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sumios/play.h"
#include "player/machine.h"

enum {
    PLAYER_LINE_MAX = 600,   /* Bytes of a header line that are looked at. Location fits. */
    PLAYER_HEAD_MAX = 16384, /* A longer head is not an answer. */
    PLAYER_NAME_MAX = 63,    /* Bytes of icy-name. */
    PLAYER_METAINT_MAX = 1 << 20,
};

typedef enum {
    PLAYER_TYPE_UNKNOWN, /* No content-type, or one that says nothing, such as octet-stream. */
    PLAYER_TYPE_MP3,
    PLAYER_TYPE_LIST, /* .m3u or .pls: read it and open its first stream. */
    PLAYER_TYPE_OTHER,
} player_type_t;

typedef struct {
    uint16_t status; /* 0 until the status line has come. */
    uint8_t type;    /* player_type_t */
    bool done;       /* The head is over. What follows is the body. */
    bool bad;        /* Not an answer, or a broken chunk. */
    bool chunked;
    bool over;        /* The last chunk or the last byte of Content-Length has come. */
    uint32_t metaint; /* Bytes of sound between two blocks of names, 0 for none. */
    char location[OS_SOURCE_MAX + 1];
    char name[PLAYER_NAME_MAX + 1]; /* icy-name, as player_text makes it. */

    /* The rest is private. */
    uint16_t length; /* Of the line so far. */
    uint32_t total;  /* Of the head so far. */
    uint8_t chunk;   /* Where in the chunk framing. */
    bool digits, blank, sized;
    uint32_t left; /* Bytes of the chunk, or of a body of known length, still to come. */
    char line[PLAYER_LINE_MAX];
} player_http_t;

void player_http_start(player_http_t *h);

/* Reads the head from `in`. Returns how many bytes belong to it: when `done` is set, the rest
 * starts the body. */
size_t player_http_head(player_http_t *h, const uint8_t *in, size_t size);

/* Takes the chunk framing out of `size` bytes of the body, in place, and returns how many bytes
 * of the body are left at the front. Without chunks they all are, up to Content-Length. After the
 * end of the body none. */
size_t player_http_body(player_http_t *h, uint8_t *data, size_t size);

/* What the answer means once the head is done. PLAYER_TICK: go on with the body. PLAYER_MOVED:
 * open `location`, which is http:// or https://, and https:// when `secure`, because a secure
 * stream never moves to a plain one. */
player_event_t player_http_verdict(const player_http_t *h, bool secure);
