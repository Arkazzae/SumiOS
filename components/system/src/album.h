#pragma once

#include "player/machine.h"
#include "update/json.h"

enum {
    ALBUM_URL = 640,
    ALBUM_MAX = 32768,
    ALBUM_STACK = 9216,
    ALBUM_WORK = ALBUM_STACK + 4096, /* URL, request, task control and allocator headers. */
    ALBUM_PIXELS = OS_ALBUM_SIZE * OS_ALBUM_SIZE * sizeof(uint16_t),
};

typedef struct {
    json_t json;
    char group[37];
} album_search_t;

bool album_query(char url[ALBUM_URL], const char *says);
bool album_redirect(const char *url);
void album_start(album_search_t *s);

/* Stops at the first complete release-group id. A recording can have hundreds of releases. */
bool album_feed(album_search_t *s, const void *bytes, size_t n);

/* Called with a fresh URL. The callback cancels work on a changed or closed player. */
/* The caller takes ownership of the decoded pixels. NULL on failure. */
uint16_t *album_fetch(char url[ALBUM_URL], bool (*current)(void));

/* A change of station can get ahead of an album task unwinding TLS. */
player_event_t album_pressure(bool live, bool busy, int64_t released, int64_t now);
