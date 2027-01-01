#pragma once

#include "app_account.h"
#include "gfx/surface.h"
#include "sumios/system.h"
#include "sumios/key.h"

/* Packaged builds take every app from the library (card/apps.h) and know
 * none of them by name. The RAM and rescue builds have QR alone, linked in. */
#ifdef S3_BOOT_APPS
#define S3_LIBRARY 1
#endif
/* What System's microSD screen looks for. Apps open from the launcher. */
enum { S3_CARD_NATIVE, S3_CARD_RELEASE, S3_CARD_ITEMS };
/* Opens app `k` of the library, see s3_apps_open, or the linked one.
 * Gives an s3_apps_open_t, 0 when it is open, or a page that comes first:
 * S3_APP_ALLOWS (sideload.h), then S3_APP_ASKS (consent.h).
 * After S3_APPS_WAIT ask s3_app_opening once a turn. */
int s3_app_open(int k, int64_t now);
#ifdef S3_BOOT_APPS
/* The same for the version in flash, without a look at the card. */
int s3_app_open_flash(int k, int64_t now);
/* The same as s3_app_open for these bytes alone, which the owner has just
 * allowed. With no room for them in flash the library opens the version
 * before, and here that is S3_APPS_FULL. */
int s3_app_open_only(int k, const uint8_t sha256[32], int64_t now);
#endif
/* Closes the open app, or gives up on the one that waits, also in a change. */
void s3_app_close(void);
#ifdef S3_BOOT_APPS
/* An app could not save a value as it closed, and had no screen left to say
 * so. True once. */
bool s3_app_lost(void);
/* The open app asked for music or the USB keyboard and did not get it. If
 * that is because the Portal runs, s3_app_denied is true once. */
void s3_app_deny(void);
bool s3_app_denied(void);
#endif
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

#ifdef S3_LIBRARY
/* One more turn for a large app that waits for its memory. Opens it in the
 * call that says S3_APPS_READY. Gives up with S3_APPS_BUSY, with
 * S3_APPS_PORTAL while the Portal over USB runs, or with
 * S3_APPS_NO_CARD once the card is lent to the USB drive. Until then the
 * functions below lend nothing, as with an app open. */
int s3_app_opening(int64_t now);
/* The name of the app that waits, in the owner's language, or NULL. */
const char *s3_app_waiting(void);
/* os_become. The open app has asked for its other table. From then on it is
 * only closed, by s3_app_change once the call of the app has returned. The
 * answer is that of s3_app_opening, which goes on from there: a table that
 * gets no memory gives way to the one before it, and that is a wait too. */
bool s3_app_changes(void);
int s3_app_change(int64_t now);
/* The owner does not want to wait for the change: the table before it opens
 * again. False without a change, or when it is on its way back already. */
bool s3_app_change_back(void);
/* Whether the app that waits was open before, and is in a change. */
bool s3_app_changing(void);
/* Clears what one table of an app has kept for the other (os_become_with). At
 * the start of the system that memory holds anything. */
void s3_app_forget_kept(void);
/* The end of the page for the library's state while no app has the
 * page, otherwise NULL, and a count of the times it went elsewhere. */
void *s3_app_library_memory(void);
uint32_t s3_app_page_lent(void);
/* The page outside the shell and running apps, up to all of it. More than
 * s3_app_staging gives takes the library's state too. */
uint8_t *s3_app_buffer(unsigned size);
/* Room for a package to install, clear of the library's state, or NULL. */
uint8_t *s3_app_staging(unsigned size);
/* `size` bytes of the page above the open app's memory, not cleared, or NULL.
 * They go back before the app has closed: s3_app_close calls s3_pcm_close. */
void *s3_app_spare(size_t size);
void s3_app_spare_back(void *spare);
const char *s3_app_id(void);
const char *s3_app_name(void); /* In the owner's language. */
bool s3_app_keyed(void); /* Inside key() of the open app. */
bool s3_app_game(void); /* The open app is a game, by its package. */
bool s3_app_playing(void); /* Or an emulator. */
/* The open app is Sushi by the gate's verdict and not by its id alone. It may
 * type (usb/hid.c) and has random numbers fit for keys (vault.c). */
#define S3_SUSHI "sushi"
bool s3_app_sushi(void);
/* The official Torch asks for a temporary backlight. -1 for no request. */
#define S3_TORCH "torch"
int s3_app_torch(void);
#endif
