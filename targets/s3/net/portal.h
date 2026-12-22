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
void s3_portal_open(void);
void s3_portal_close(void);
bool s3_portal_pending(void);
bool s3_portal_step(uint32_t now, int battery); /* True when the screen changed. */
/* Milliseconds from this step to the next, 0 while bytes move. */
uint32_t s3_portal_wait(void);
