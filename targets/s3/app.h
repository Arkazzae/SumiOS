#pragma once

#include "gfx/surface.h"
#include "sumios/system.h"
#include "sumios/key.h"

/* Append packages to the list. Existing indices own permanent cache pages. */
enum {
    S3_APP_QR,
#define S3_PACKAGE(name, key) S3_APP_##key,
#include "boot/catalog/apps.inc"
#undef S3_PACKAGE
    S3_APP_COUNT
};
enum { S3_CARD_NATIVE = S3_APP_COUNT, S3_CARD_RELEASE, S3_CARD_ITEMS };
bool s3_app_open(unsigned index, int64_t now);
void s3_app_close(void);
bool s3_app_key(int key, int64_t now);
bool s3_app_event(const os_key_t *key, int64_t now, const os_tilt_t *sample);
bool s3_app_typing(void);
int64_t s3_app_draw(gfx_surface_t *surface, int64_t now, const os_tilt_t *sample);
void s3_qr_reset(void); /* Discard the diagnostic session and all RAM records. */

#ifdef S3_BOOT_APPS
/* SD and USB staging may borrow the page outside the shell and running apps. */
uint8_t *s3_app_buffer(unsigned size);
const char *s3_app_id(void);
#endif
