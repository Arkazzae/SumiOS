#pragma once

#include "desktop.h"

/* A prepared picture (desktop.h) to the panel, through the strips of
 * display.h. Every image but the rescue shows its pictures this way. */

/* After s3_panel_init: the display in column order, with the strips. */
bool s3_show_start(void);
/* Composes and sends the picture, and returns when it has left. A picture
 * that fails is composed and sent again, as long as s3_display_again allows,
 * from the same prepared state. False when it gives up. With nothing prepared
 * the panel keeps its picture. */
bool s3_show(const desktop_t *d);
/* s3_picture_crc in one of the strips, between pictures. */
uint32_t s3_show_crc(const desktop_t *d);
/* The strips as memory between two pictures, aligned to 16. Until the owner is
 * done with it, neither of the two above may be called. */
void *s3_show_lend(size_t *size);
