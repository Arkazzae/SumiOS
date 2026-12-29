#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "gfx/types.h"

/* The panel in column order, fed with strips by DMA. A picture is sent as
 *
 *   fill the first s3_display_strip()
 *   while ((us = s3_display_window(x, columns)) > 0)   wait us, or do other work
 *   s3_display_send(n), then for each more strip: fill it, send it
 *
 * The first strip is filled before the window is asked for: the refresh does
 * not wait, and a start more than 0.1 ms late can tear.
 *
 * A strip is columns of GFX_ROWS pixels from top to bottom, as gfx_stream
 * writes them. There are no interrupts: the next queued strip starts at the
 * next call of send, strip, window or poll. Single caller. See display.md. */
/* A board whose DMA does not work gets the same pictures from the CPU's FIFO,
 * slower. Once on that way the driver stays on it until the system starts
 * again. After a failed picture:
 *
 *   if (!s3_display_again()) give up, else draw the whole picture again
 */
enum {
    S3_DISPLAY_COLUMNS = 16,                       /* the most columns in a strip */
    S3_DISPLAY_STRIP = S3_DISPLAY_COLUMNS * GFX_ROWS * 2, /* 4,352 bytes */
    S3_DISPLAY_STRIPS = 4,                         /* the most strips, 2 is the least */
};

/* Why the driver failed. */
enum {
    S3_DISPLAY_TIMEOUT = 1,  /* a transfer did not end */
    S3_DISPLAY_LOST = 2,     /* the DMA lost its clock or setup during a transfer */
    S3_DISPLAY_UNDERRUN = 4, /* SPI2 ran out of data */
    S3_DISPLAY_DMA = 8,      /* the DMA did not read the whole strip */
    S3_DISPLAY_SPI = 16,     /* a command to the panel did not finish */
};

/* After s3_panel_init. `memory` holds `strips` strips, is 16-byte aligned and
 * internal, and belongs to the driver until s3_display_stop returns. Turns
 * the panel to column order: no s3_panel_draw or s3_panel_read until stop,
 * and no s3_panel_probe or s3_panel_madctl inside a picture. */
bool s3_display_start(void *memory, unsigned strips);
/* Waits for the wire, gives memory back and returns the panel to the row
 * order of s3_panel_draw. */
void s3_display_stop(void);
/* A picture of `columns` columns from `x`, `columns` a multiple of 8.
 * Positive: it can not start yet, ask again after that many microseconds.
 * 0: the window is set, send the first strip now. Negative: bad arguments,
 * not started or failed. Never waits for the refresh or the wire. */
int s3_display_window(unsigned x, unsigned columns);
/* The next strip to fill, or NULL while all are queued or on the wire. */
uint16_t *s3_display_strip(void);
/* Queues the strip that s3_display_strip returned. `columns` is 8 or 16 and
 * no more than the window still takes. */
bool s3_display_send(unsigned columns);
/* Starts the next queued strip if the wire is free. True while strips are
 * queued or on the wire. */
bool s3_display_poll(void);
/* Stays until s3_display_start. */
bool s3_display_failed(void);
unsigned s3_display_error(void); /* S3_DISPLAY_* of the last failure, or 0 */
/* SPI_DMA_INT_RAW and OUT_INT_RAW as the last failure found them, and whether
 * the transfer was still on the wire. Zero and false again after
 * s3_display_start; a failure on the CPU's way leaves them. */
bool s3_display_fault(uint32_t *spi_raw, uint32_t *dma_raw);
/* After a picture failed on the DMA's way: starts again with the same memory,
 * by the CPU after two such pictures in a row. False if nothing failed, if the
 * failure was on the CPU's way or if the start fails. s3_display_fault keeps
 * its values. */
bool s3_display_again(void);
bool s3_display_by_cpu(void); /* a strip is sent whole in the call that starts it */

/* The other CPU sends the rest of a picture. After any s3_display_send:
 *
 *   this one    s3_display_lend, false if the picture has failed or a strip is
 *               out to be filled
 *   the other   s3_display_take, then _strip, _send, _poll and _failed as above,
 *               to the end of the picture
 *   this one    s3_display_back
 *
 * The strips that are queued or on the wire go with it, and the other CPU starts
 * the next one with its first call. That has to come before the one on the wire
 * has left, 0.87 ms at most. From _lend to _back nobody else calls anything here
 * or in panel.h but s3_panel_light, and nothing here writes a register that other
 * drivers share. So a failure only stops the picture, and s3_display_back does the
 * rest of it. Not on the CPU's way (s3_display_by_cpu). */
bool s3_display_lend(void);
/* Each CPU counts cycles of its own, so the strip on the wire gets its time
 * limit anew. */
void s3_display_take(void);
/* `whole` is false if the other CPU was stopped somewhere on its way: the
 * picture has then failed. After a failure s3_display_again starts anew. */
void s3_display_back(bool whole);
