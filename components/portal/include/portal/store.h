/* The words of the Store's calls, and the list of apps. The browser has the
 * public catalogue. The device looks an id up in its own signed list and never
 * takes a version, a size, a checksum, a URL or a file name from the web. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PORTAL_STORE_BODY = 40,        /* Bytes of a command. */
    PORTAL_STORE_PIECE_MAX = 2048, /* Of a package in one request. */
};

typedef enum {
    WEB_STORE_SELECT,
    WEB_STORE_INSTALL,
    WEB_STORE_REMOVE,
    WEB_STORE_STOP,
} portal_store_command_t;

typedef struct {
    portal_store_command_t command;
    char id[16];
    uint32_t token, offset;
} portal_store_request_t;

/* select <id>, install <id> <token>, remove <id> <token> or stop <token>. */
bool portal_store_command(portal_store_request_t *r, const char *body, size_t n);
/* id=&token=&offset= in this order, for a piece of `length` bytes. */
bool portal_store_piece(portal_store_request_t *r, const char *query, size_t n, size_t length);

enum { PORTAL_APPS_PER_PAGE = 5, PORTAL_APP_ICON_MAX = 512 };
typedef struct {
    const char *id, *name, *version;
    const uint8_t *icon;
    size_t icon_size;
} portal_app_t;

size_t portal_apps_json(void *out, size_t size, const portal_app_t *apps, size_t count,
                        uint32_t next);
