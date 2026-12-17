/* An address of a stream split for connecting, and the request sent to its server. Addresses come
 * from apps, lists and redirects of strangers, so anything that could end a header line or hide
 * another host is refused. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PLAYER_HOST_MAX = 253, /* The longest name DNS allows. */
    PLAYER_REQUEST_MAX = 1024,
};

typedef struct {
    bool secure;
    uint16_t port;
    char host[PLAYER_HOST_MAX + 1];
    const char *path; /* Into the address, from its "/" or "?", or "" for none. */
} player_url_t;

/* Splits http:// or https://, a host of letters, digits, dots and dashes, an optional port and
 * the rest, which may hold only printable ASCII. No user name, no IPv6. False for anything else. */
bool player_url(player_url_t *u, const char *url);

/* The GET request for `u`, asking for song names. Returns its length, 0 when it does not fit. */
size_t player_request(char *out, size_t size, const player_url_t *u);
