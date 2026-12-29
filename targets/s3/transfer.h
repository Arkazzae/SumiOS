/* One locally confirmed request on the USB Serial/JTAG channel. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "portal/path.h"
#include "card/apps.h"

typedef enum {
    LINK_CLOSED, LINK_LISTEN, LINK_CONFIRM, LINK_BUSY, LINK_DONE, LINK_ERROR,
} s3_transfer_state_t;
enum { LINK_PUT = 1, LINK_GET, LINK_APP };
/* The largest package, which waits in the app page below the library's
 * state. transfer.py has the same number. */
enum { S3_TRANSFER_MAX = 64144 };

typedef struct {
    s3_transfer_state_t state;
    unsigned op, percent, error;
    uint32_t size;
    char name[PORTAL_PATH_MAX + 1], code[7];
    bool outside; /* Not from SumiOS: the confirmation allows it to start, too. */
} s3_transfer_view_t;

typedef struct {
    unsigned (*receive)(uint8_t *bytes, unsigned room);
    unsigned (*send)(const uint8_t *bytes, unsigned count);
    /* S3_APPS_READY for an official package or an allowed one, S3_APPS_ASKS
     * for one that the owner has to allow, or why it is refused. */
    s3_apps_open_t (*says)(const char *id, uint32_t size, const uint8_t sha256[32]);
    uint8_t *(*buffer)(unsigned size); /* Or NULL when it does not fit. */
    /* `id` is what the screen showed. `allow` is the SHA-256 that the owner
     * has just allowed, or NULL. */
    s3_apps_open_t (*install)(const char *id, const uint8_t *package, uint32_t size, const uint8_t *allow);
} s3_transfer_link_t;

extern const s3_transfer_link_t s3_transfer_usb;
/* The last two on the device, in transfer_apps.c. */
s3_apps_open_t s3_transfer_says(const char *id, uint32_t size, const uint8_t sha256[32]);
s3_apps_open_t s3_transfer_install(const char *id, const uint8_t *package, uint32_t size,
                                   const uint8_t *allow);
const s3_transfer_view_t *s3_transfer(void);
void s3_transfer_open(uint32_t now);
bool s3_transfer_allow(uint32_t now);
void s3_transfer_cancel(void);
void s3_transfer_close(void);
/* A single bounded packet fragment per turn. Negative means idle. */
int s3_transfer_step(uint32_t now, const s3_transfer_link_t *link);
