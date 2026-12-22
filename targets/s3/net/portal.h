#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    enum { USB_OFF, USB_START, USB_LISTEN, USB_FAILED } state;
    char code[7], host[24];
    unsigned paired;
} s3_portal_view_t;

/* What the screen shows. Only reads, so a picture may ask many times. The
 * work and every change are in s3_portal_step, once per turn. */
const s3_portal_view_t *s3_portal(void);
/* The Portal runs beside the shell and small apps, in memory of its own. It
 * does not open beside a large app, the card lent to a computer or an open app,
 * and it stops the music. */
void s3_portal_open(void);
void s3_portal_close(void);
/* It has its memory: from an open that worked until it ends. What shares that
 * memory (tools/ram) must not start meanwhile. */
bool s3_portal_on(void);
bool s3_portal_pending(void); /* Or it still has the USB port. */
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
