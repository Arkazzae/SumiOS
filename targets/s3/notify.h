/* Notifications on the board: the inbox with the clock, the store, the open
 * app and the banner around it. Civil time (civil.h) keeps the cards. */
#pragma once

#include "desktop.h"
#include "inbox/inbox.h"
#include "shell/shell.h"

/* What the system itself says. Each has its texts in three languages in
 * notify.c, in flash. The number is the entry's tag, so a later one of a kind
 * takes the place of the one before, and the shell knows its sign by it. */
typedef enum {
    S3_NOTIFY_BATTERY = SHELL_SAYS_BATTERY,
    S3_NOTIFY_EMPTY = SHELL_SAYS_EMPTY,
    S3_NOTIFY_STOPPED = SHELL_SAYS_STOPPED, /* `detail` is the app's name. Without a banner: a dialog says it. */
    S3_NOTIFY_KINDS,
} s3_notify_t;
/* Tells the owner now, from anywhere but an interrupt. `detail` is the text
 * the kind has no words for, or NULL. */
void s3_notify(s3_notify_t kind, const char *detail);
/* Each measured level. Speaks at 15 and at 5 percent, once until the level
 * has risen by five. */
void s3_notify_battery(int percent);

/* Once the store is mounted, before the shell starts. */
void s3_notify_start(void);
inbox_t *s3_notify_inbox(void); /* For the shell. */
unsigned s3_notify_unread(void); /* All that a locked screen may show. */
/* The app was removed. One whose card is out has not been. */
void s3_notify_gone(const char *id);

/* Every quarter of a second, and at once with the cards that have just ended,
 * as s3_notice_tick gives them. */
enum { S3_NOTIFY_MS = 256 };
enum { S3_NOTIFY_DRAW = 1, S3_NOTIFY_WAKE = 2 /* And light the screen. */ };
unsigned s3_notify_step(desktop_t *d, unsigned alarms);
/* Before a picture: takes a banner away that the lock has come over, and the
 * app's icon off it once the library has changed, as its place in flash may
 * have other bytes now. */
void s3_notify_look(desktop_t *d);
