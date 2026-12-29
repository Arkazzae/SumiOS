/* Notifications: those that came, newest first, and those that wait for their time. Knows no
 * screen, clock or flash: the caller gives the time, asks what to show and keeps the records. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    INBOX_MAX = 16,       /* That came, and as many that wait. */
    INBOX_PER_APP = 8,    /* Of one app, in each of the two. */
    INBOX_MUTED = 8,      /* Apps that may not say anything. */
    INBOX_ID = 16,        /* The id of an app and its NUL. */
    INBOX_TEXT = 48,      /* 47 bytes, cut at a whole character, and NUL. */
    INBOX_RECORDS = 2,    /* That keep the waiting ones. */
    INBOX_RECORD = 1024,  /* Bytes, the most one of them takes. */
    INBOX_QUIET_S = 30,   /* An app makes one banner and one sound in this time. */
};

enum {
    INBOX_UNREAD = 1,
    INBOX_FRESH = 2, /* Came since the list was last closed. */
    INBOX_ALARM = 4, /* What the card of an app said at its end. */
};

typedef struct {
    uint32_t at;     /* Seconds since 1970 in UTC, 0 when the clock was not set. */
    uint16_t tag;    /* A later one of the app with the same tag takes its place. 0 for none. */
    uint16_t serial; /* Tells two apart while the list moves. */
    char app[INBOX_ID]; /* Empty for the system. */
    char title[INBOX_TEXT], line[INBOX_TEXT];
    uint8_t flags;
} inbox_entry_t;

/* What the caller has to keep after a change. */
enum { INBOX_KEEP_WAITING = 1, INBOX_KEEP_SWITCHES = 2 };

typedef struct {
    inbox_entry_t come[INBOX_MAX], waiting[INBOX_MAX]; /* Newest first; soonest first. */
    uint8_t come_n, waiting_n, muted_n;
    bool quiet;  /* Do not disturb. */
    bool silent; /* No sound with a banner. */
    uint8_t keep;
    uint16_t serial;
    char muted[INBOX_MUTED][INBOX_ID];
    struct {
        char app[INBOX_ID];
        uint32_t up;
    } loud[4]; /* Who made the last banners, and when. */
} inbox_t;

typedef enum {
    INBOX_REFUSED, /* No title, no clock, no room, or a muted app. */
    INBOX_CAME,    /* In the list. */
    INBOX_WAITS,   /* For its time. */
    INBOX_SAME,    /* It waited already, with the same words. */
} inbox_result_t;

/* `at` is when, 0 for now; `now` is the clock, 0 when it is not set. `line` may be NULL. */
inbox_result_t inbox_post(inbox_t *in, const char *app, uint16_t tag, const char *title,
                          const char *line, int64_t at, uint32_t now);
/* What a card said at its end. Comes also from a muted app. */
void inbox_alarm(inbox_t *in, const char *app, const char *title, const char *line, uint32_t now);
/* The owner has turned off the alarm of `app`. */
void inbox_alarm_done(inbox_t *in, const char *app);
/* Lets in what is due, oldest first, and returns how many. `*loud` tells whether to show and play
 * them: false when each is of an app that did so a moment ago. `up` is a clock that never jumps. */
int inbox_due(inbox_t *in, uint32_t now, uint32_t up, bool *loud);

/* Takes back those of `app` with `tag`, or all with 0, but not its alarms. */
void inbox_cancel(inbox_t *in, const char *app, uint16_t tag);
/* The app was removed: nothing of it stays, its mute included. */
void inbox_forget(inbox_t *in, const char *app);
void inbox_remove(inbox_t *in, int come);
void inbox_clear(inbox_t *in);

int inbox_unread(const inbox_t *in);
/* The list is on the screen: what was unread is read and marked fresh. True when any was. */
bool inbox_seen(inbox_t *in);
/* The list has closed: nothing is fresh. */
void inbox_left(inbox_t *in);

bool inbox_is_muted(const inbox_t *in, const char *app);
/* False when eight others are muted already. */
bool inbox_mute(inbox_t *in, const char *app);
void inbox_unmute(inbox_t *in, const char *app);
void inbox_set(inbox_t *in, bool quiet, bool silent);

/* Records to keep over a restart. A size of 0 says there is nothing to keep. Reading checks every
 * byte and drops a record that does not fit. */
size_t inbox_pack_waiting(const inbox_t *in, int record, uint8_t to[INBOX_RECORD]);
size_t inbox_pack_switches(const inbox_t *in, uint8_t to[INBOX_RECORD]);
bool inbox_read_waiting(inbox_t *in, const uint8_t *from, size_t size);
bool inbox_read_switches(inbox_t *in, const uint8_t *from, size_t size);
