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
/* Whether the open app has asked for the motion sensor. */
bool s3_app_tilted(void);
/* Wakes the sensor and gives its first reading, or NULL without one. The
 * runtime sets it. An app that asks while it handles a key waits for it,
 * as in the release. One that asks as it draws gets a reading later. */
extern const os_tilt_t *(*s3_tilt_now)(void);
bool s3_app_key(int key, int64_t now);
bool s3_app_event(const os_key_t *key, int64_t now, const os_tilt_t *sample);
bool s3_app_typing(void);
int64_t s3_app_draw(gfx_surface_t *surface, int64_t now, const os_tilt_t *sample);
void s3_qr_reset(void); /* Discard the diagnostic session and all RAM records. */

/* The packaged board lists and opens the apps of the library on the card
 * (card/apps.h). Other builds keep to the pinned packages. */
#if defined(S3_BOOT_APPS) && defined(S3_FLASH_STORE) && !defined(HOST)
#define S3_LIBRARY 1
/* Opens app `k` of the library, see s3_apps_open. Gives an s3_apps_open_t. */
int s3_app_open_card(int k, int64_t now);
/* The end of the page for the library's state while no app or Portal has
 * the page, otherwise NULL, and a count of the times it went elsewhere. */
void *s3_app_library_memory(void);
uint32_t s3_app_page_lent(void);
#endif

#ifdef S3_BOOT_APPS
/* SD and USB staging may borrow the page outside the shell and running apps. */
uint8_t *s3_app_buffer(unsigned size);
const char *s3_app_id(void);
bool s3_app_game(void); /* The open app is a game, by its package. */
#endif
