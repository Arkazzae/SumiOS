/* The picture on the panel once more, for the browser that watches it over the
 * Portal (net/watch.c).
 *
 * No copy of a picture is kept. Its columns are composed again between two
 * pictures, from the state that the last one was prepared from, in the strips
 * of show.h. All calls are for the scheduler's stack. */
#pragma once

#include "desktop.h"

typedef enum {
    S3_MIRROR_WAITS,   /* Another picture is about to come. */
    S3_MIRROR_SHOWS,
    S3_MIRROR_PRIVATE, /* A code or a password is on the screen, or may be. */
    S3_MIRROR_DARK,    /* The panel is off. */
} s3_mirror_t;

enum { S3_MIRROR_COLUMNS = 8 };

/* ---- For who watches ---- */
s3_mirror_t s3_mirror(void);
/* True once for each picture. */
bool s3_mirror_fresh(void);
/* Eight columns from `x`, a multiple of 8, with GFX_ROWS pixels each. Only
 * while it shows, and gone with the next picture. `rest` is memory of the same
 * kind for what becomes of them, `size` bytes. */
const uint16_t *s3_mirror_strip(unsigned x, uint8_t **rest, size_t *size);
/* ---- For the runtime ---- */
/* The prepared picture is on the panel. It stands until one of the other two. */
void s3_mirror_shown(const desktop_t *d);
/* Something changed that the next picture will show, and the state of the last
 * one may be gone. */
void s3_mirror_moved(void);
void s3_mirror_dark(void);
