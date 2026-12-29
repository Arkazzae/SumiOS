#pragma once
#include "desktop.h"

/* The screens of lock.c, on any columns of a GFX_WHITE4 surface. Reads state
 * only, as it runs once a window. */
void s3_lock_draw(gfx_surface_t *s, const desktop_t *d);
/* Before a picture of the lock. When it needs the next one. */
int64_t s3_lock_prepare(const desktop_t *d);
/* Before an app takes the page that the library's list is in: whose cards may
 * end while it is open. */
void s3_lock_names(void);
