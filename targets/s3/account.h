/* The form of the system for the account of an app, on the device: the seven
 * services and every official app whose `network` section has fields. The
 * Portal has the same form in the browser. Both read and write through
 * svc/settings.h, so the checks, the limits and the files are the same.
 *
 * An app never sees any of it. The app closes before the form opens and
 * starts again after it, so it is not there to read keys, memory or the
 * screen, and the form clears its memory first. What is stored as a secret
 * is not read back: the form knows only that it is there.
 *
 * Three ways in: the list in Settings, the system's page over an app whose
 * service says that there is no account or that the server refused it, and
 * Fn + A in an app that has one.
 *
 * A build without the service layer has none of this (svc/offline.c). */
#pragma once
#include "card/apps.h"
#include "desktop.h"

bool s3_account_listed(void);
/* The list for Settings, in the view FILLING. False when the page or the
 * card is lent. */
bool s3_account_list(desktop_t *d);
/* The account of an app that the owner has just let connect and that has
 * none. No app is open, and this one starts afterwards. */
void s3_account_first(desktop_t *d, const os_package_t *package);

/* Prepares the form as a scene, once a picture. */
void s3_account_render(const desktop_t *d);
/* One key in the view FILLING. True if it did something. */
bool s3_account_key(desktop_t *d, const os_key_t *event);

/* A key while an app is open, before the app gets it. It is the system's
 * while its page is over the app, and Fn + A always is. */
enum { S3_ACCOUNT_PASS, S3_ACCOUNT_KEPT, S3_ACCOUNT_DID };
int s3_account_over(desktop_t *d, const os_key_t *event);
/* After a key: the app may have asked for the form. */
bool s3_account_asked(desktop_t *d);
/* The page over the app's picture, if its service said something. */
void s3_account_cover(gfx_surface_t *s);
