/* What Bluetooth says to the owner, in English and Polish. The shell's
 * dictionary has no such lines, and an image without Bluetooth does not carry
 * them. The Keyboard app has no words of its own for them either, so the
 * system writes them over its picture, until a key. */
#pragma once
#include "system.h"
#ifdef S3_BLE
#include "gfx/surface.h"

/* One line, without a full stop. */
const char *s3_ble_words(s3_ble_says_t what);
/* Over the open app, in its own picture. Nothing without a message. */
void s3_ble_cover(gfx_surface_t *s);
#endif
