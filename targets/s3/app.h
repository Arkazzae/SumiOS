#pragma once

#include "gfx/surface.h"

bool s3_qr_open(void);
void s3_qr_close(void);
bool s3_qr_key(int key); /* An unhandled Esc returns control to the desktop. */
bool s3_qr_typing(void);
void s3_qr_draw(gfx_surface_t *surface); /* Keep pixels between calls. */
void s3_qr_reset(void); /* Discard the diagnostic session and all RAM records. */
