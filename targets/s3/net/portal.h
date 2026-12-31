#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "sumios/key.h"

typedef struct {
    enum { USB_OFF, USB_START, USB_LISTEN, USB_FAILED } state;
    char code[7], host[24];
    uint8_t paired; /* Browsers. */
    bool wifi;        /* Over Wi-Fi and not the cable. */
    bool ended;       /* It ran over Wi-Fi, or could not, and is off for */
    uint8_t why;      /* this link_portal_why_t. */
    uint32_t address; /* Over Wi-Fi, while it listens. */
} s3_portal_view_t;

/* What the screen shows. Only reads, so a picture may ask many times. The
 * work and every change are in s3_portal_step, once per turn. */
const s3_portal_view_t *s3_portal(void);
/* The Portal runs beside the shell and small apps, in memory of its own. It
 * does not open beside a large app, the card lent to a computer or an open app,
 * and it stops the music. */
void s3_portal_open(void);
/* The same Portal over Wi-Fi instead, never both. It holds Wi-Fi on, waits for
 * the network and refuses one without a password. It ends by itself when that
 * network goes, after ten minutes in which no paired browser asked for
 * anything, and with the tenth wrong code. It says so and does not start when
 * something else is about to have the card, not `free`. */
void s3_portal_open_wifi(bool free);
void s3_portal_close(void);
/* It has its memory: from an open that worked until it ends. What shares that
 * memory (tools/ram) must not start meanwhile. */
bool s3_portal_on(void);
bool s3_portal_pending(void); /* It has the USB port, or still has it. */
bool s3_portal_runs(void);    /* One of the two: s3_portal_step has work. */
/* `app` while an app is open, waits or is asked about: nothing may change the
 * apps, their accounts or what they may contact then. True when the screen
 * changed, or something that it shows. */
bool s3_portal_step(uint32_t now, int battery, bool app);
/* An app is about to open, which may write to flash. Ends an install. */
void s3_portal_yield(void);
/* An install is writing to free pages of flash. */
bool s3_portal_writes(void);
/* Milliseconds from this step to the next, 0 while bytes move. */
uint32_t s3_portal_wait(void);
/* The next key from the live screen in a browser, once a turn before the next
 * picture. Over Wi-Fi there are none. `held` belongs to the caller and begins
 * with zeros: the keys that are down. When the browser goes away they come as
 * released, also after the end of the Portal. */
enum { S3_PORTAL_HELD = 4 };
bool s3_portal_key(uint16_t held[S3_PORTAL_HELD], os_key_t *out);
bool s3_portal_keys(const uint16_t held[S3_PORTAL_HELD]); /* There is one. */
