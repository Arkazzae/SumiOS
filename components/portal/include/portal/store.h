/* One offer at a time. The browser has the full public index. The device
 * resolves the id itself and never accepts a URL or file name from the web. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { PORTAL_STORE_IDS_PER_PAGE = 32, PORTAL_STORE_BODY = 40 };

typedef enum {
    WEB_STORE_STATUS,
    WEB_STORE_IDS,
    WEB_STORE_SELECT,
    WEB_STORE_INSTALL,
    WEB_STORE_REMOVE,
    WEB_STORE_STOP,
    WEB_STORE_CLOSE,
#ifdef SUMIOS_USB_PORTAL
    WEB_STORE_PIECE,
#endif
} portal_store_command_t;

typedef struct {
    portal_store_command_t command;
    uint8_t session[32]; /* Hash from the authenticated session. Never serialized. */
    char id[16];
    uint32_t token, offset;
#ifdef SUMIOS_USB_PORTAL
    bool usb; /* Actual listener, never supplied by the browser. */
#endif
    /* The screen task copies the offer. Response strings are literals or inline. */
    uint32_t api, done;
    const char *state, *why;
    union {
        struct {
            uint32_t count, next;
            char ids[PORTAL_STORE_IDS_PER_PAGE][16];
        };
        struct {
            const char *offer;
            char name[32], summary[128], version[16], have[16];
            uint32_t requires_api, size;
            bool card, card_error, card_foreign;
#ifdef SUMIOS_USB_PORTAL
            char file[96], sha256[65];
#endif
        };
#ifdef SUMIOS_USB_PORTAL
        struct {
            const void *chunk; /* Borrowed only for the synchronous exchange. */
            size_t length;
        };
#endif
    };
} portal_store_request_t;

#ifdef SUMIOS_USB_PORTAL
enum { PORTAL_STORE_PIECE_MAX = 2048 };
bool portal_store_piece(portal_store_request_t *r, const char *query, size_t n,
                        const void *data, size_t length);
#endif
bool portal_store_command(portal_store_request_t *r, const char *body, size_t n);
bool portal_store_offset(portal_store_request_t *r, const char *query, size_t n);
size_t portal_store_json(void *out, size_t size, const portal_store_request_t *r);
