/* The page before an app from outside SumiOS starts for the first time. It
 * names the app and says what it gets, and the owner allows these bytes or
 * goes back. card/permit.h keeps the answer, and the library asks it again
 * for every other build. What the app may contact is another page, after
 * this one (consent.h).
 *
 * Settings show the switch for such apps, one for the question, and the
 * builds that the owner allowed, which are taken away there. */
#pragma once
#include "desktop.h"
#include "card/apps.h"

enum { S3_APP_ALLOWS = -2 }; /* What s3_app_open gives when this page comes first. */

/* Fills the page, in memory that s3_app_staging lends until the next open or
 * the desktop goes home. The question may be in it. False without that
 * memory. */
bool s3_sideload_asks(const s3_apps_question_t *question, int64_t now);
/* The page has just come up in answer to a start from the launcher. For an
 * owner who does not want the question it answers with yes, and the view is
 * what became of the start. A build in place of an official one still asks.
 * If the build does not fit, an older one in flash opens, as with an official
 * app. Returns as s3_launched. */
bool s3_sideload_answers(desktop_t *d);
/* The list for Settings, in the view ALLOWING. False while the page or the
 * card is lent. */
bool s3_sideload_listed(void);
bool s3_sideload_list(desktop_t *d);
/* Once a picture in the view ALLOWING. Makes the list ready, or is false for
 * a page, which s3_sideload_draw draws. */
bool s3_sideload_render(desktop_t *d);
void s3_sideload_draw(gfx_surface_t *s);
/* One key in the view ALLOWING. True if it did something: the view is then
 * ALLOWING again, HOME, or what s3_launched made of the start. */
bool s3_sideload_key(desktop_t *d, const os_key_t *event);
