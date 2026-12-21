/* One locally confirmed request on the USB Serial/JTAG channel. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "portal/path.h"

typedef enum {
    LINK_CLOSED, LINK_LISTEN, LINK_CONFIRM, LINK_BUSY, LINK_DONE, LINK_ERROR,
} s3_transfer_state_t;
enum { LINK_PUT = 1, LINK_GET, LINK_APP };

typedef struct {
    s3_transfer_state_t state;
    unsigned op, percent, error;
    uint32_t size;
    char name[PORTAL_PATH_MAX + 1], code[7];
} s3_transfer_view_t;

typedef struct {
    unsigned (*receive)(uint8_t *bytes, unsigned room);
    unsigned (*send)(const uint8_t *bytes, unsigned count);
    /* Whether an official package has this id, size and SHA-256. */
    bool (*official)(const char *id, uint32_t size, const uint8_t sha256[32]);
    uint8_t *(*buffer)(unsigned size); /* Or NULL when it does not fit. */
    bool (*install)(const uint8_t *package, uint32_t size);
} s3_transfer_link_t;

extern const s3_transfer_link_t s3_transfer_usb;
const s3_transfer_view_t *s3_transfer(void);
void s3_transfer_open(uint32_t now);
bool s3_transfer_allow(uint32_t now);
void s3_transfer_cancel(void);
void s3_transfer_close(void);
/* A single bounded packet fragment per turn. Negative means idle. */
int s3_transfer_step(uint32_t now, const s3_transfer_link_t *link);
