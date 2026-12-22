/* The page before an app that declares `network` in its app.json. It names
 * the app and the hosts, and the owner agrees or opens the app without.
 * svc/access.h keeps the word and os_http looks for it, so an app opened
 * without it gets OS_DENIED, and the page comes again at the next open. An
 * official app with fixed hosts opens without the page.
 *
 * Settings show the same page from a list of these apps, and there the
 * owner takes the permission back or gives it.
 *
 * A build without the service layer never asks and has no list
 * (svc/offline.c). */
#pragma once
#include "desktop.h"
#include "card/apps.h"
#include "sumios/app.h"

enum { S3_APP_ASKS = -1 }; /* What s3_app_open gives when the page comes first. */

/* Whether the owner has to answer before this app starts, which the library
 * has just mapped. The page is then ready, in memory that s3_app_staging
 * lends until the app starts or the desktop goes home. *official is the
 * gate's verdict for s3_app_run, false when nobody had to ask the gate. */
bool s3_consent_due(const os_app_t *app, const os_package_t *package, bool *official, int64_t now);
/* The list from Settings, in the view ASKING. False when this build has
 * none, or while the page or the card is lent. */
bool s3_consent_listed(void);
bool s3_consent_list(desktop_t *d);
/* Prepares the list as a scene, once a picture. False when the page shows. */
bool s3_consent_render(const desktop_t *d);
/* The page. Only reads, as it runs once for each window of the picture. */
void s3_consent_draw(gfx_surface_t *s);
/* One key in the view ASKING. True if it did something: the view is then
 * ASKING again, HOME, or what s3_launched made of the start. */
bool s3_consent_key(desktop_t *d, const os_key_t *event);

/* Starts the app that s3_app_open mapped, or waits for its memory first.
 * Answers like s3_app_open. In app_host.c. The page is gone afterwards. */
int s3_app_run(const os_app_t *app, const os_package_t *package, bool official, int64_t now);
