/* The pictures of a large app leave from CPU1 for a good part, and CPU0 goes on
 * with the next one meanwhile. CPU0 usually starts the transfer. CPU1 takes a copy
 * of the rest, or reads the frame directly when the app opts in by acquiring
 * its pixels before writing. Every other picture goes through show.h, on CPU0.
 *
 * The display has one owner at a time. s3_send gives it to CPU1 for the rest
 * of a picture. Before reusing the panel, the strips of show.c or SPI2 while a
 * large app is open, call s3_send_pause or wait for s3_send to return false.
 * All calls are for the scheduler's stack on CPU0. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "desktop.h"

/* The switch. sources.sh gives it to the images that have an arena: S3_SEND=0 in
 * its environment builds one where CPU0 waits for every picture. */
#ifndef S3_SEND
#define S3_SEND 0
#endif

#if S3_SEND
/* The arena is taken and an app opens next. Before that the memory of the copy has
 * other owners. Nothing here does anything until the next app if the pictures leave
 * by the CPU's FIFO. */
void s3_send_open(bool emulator);
/* The app will acquire the pixels before writing. Until close CPU1 can
 * read them directly between presentation and the next acquisition. */
void s3_send_acquire(void);
/* A hint before starting a picture. No wait and no ownership change. */
bool s3_send_ready(void);
bool s3_send_line(unsigned y, const uint16_t *line);
/* Before the arena is given back: the last picture has left and CPU1 is in its
 * reset. */
void s3_send_close(void);
/* The prepared picture. True when the rest of it is on its way. False when s3_show has to
 * show it: it is not the app's frame alone, or CPU1 does not send. The display
 * is CPU0's then. */
bool s3_send(const desktop_t *d);
/* Nothing is shown for a while: the last picture has left and CPU1 is in its
 * reset until the next s3_send. */
void s3_send_pause(void);
/* Never waits. True once after a picture did not arrive: draw it again. */
bool s3_send_lost(void);

/* Why CPU1 no longer sends. */
enum {
    S3_SEND_FINE,
    S3_SEND_DISPLAY, /* the picture failed (s3_display_error), until the app closes */
    S3_SEND_TAKEN,   /* the radio driver has CPU1, until the app closes */
    S3_SEND_DEAF,    /* CPU1 did not answer in time, until the system starts again */
    S3_SEND_FAULT,   /* CPU1 stopped, likewise */
};
/* True when that has changed since the last call, and once for the first picture.
 * The reason, and of a fault the address, and the kind (crash.h) over the cause. */
bool s3_send_news(uint32_t out[3]);
#else
static inline void s3_send_open(bool emulator) { (void)emulator; }
static inline void s3_send_close(void) {}
static inline void s3_send_acquire(void) {}
static inline bool s3_send_ready(void) { return true; }
static inline bool s3_send_line(unsigned y, const uint16_t *line) { (void)y; (void)line; return false; }
static inline bool s3_send(const desktop_t *d) { (void)d; return false; }
static inline void s3_send_pause(void) {}
static inline bool s3_send_lost(void) { return false; }
#endif
