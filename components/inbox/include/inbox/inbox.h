/* Notifications: those that came, newest first, and those that wait for their time. Knows no
 * screen, clock or flash: the caller gives the time, a place for records, and asks what to show.
 *
 * Those that wait are only in the records, as they have to outlive a restart anyway and their texts
 * would take as much memory again. The functions that touch them read and write whole records, with
 * a buffer of INBOX_RECORD bytes on the stack. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    INBOX_MAX = 12,       /* That came. */
    INBOX_WAIT_MAX = 16,  /* That wait. */
    INBOX_PER_APP = 8,    /* Of one app, in each of the two. */
    INBOX_MUTED = 8,      /* Apps that may not say anything. */
    INBOX_ID = 16,        /* The id of an app and its NUL. */
    INBOX_TEXT = 48,      /* 47 bytes, cut at a whole character, and NUL. */
    INBOX_SWITCHES = 2,   /* The record of the switches, after those of the waiting ones, 0 and 1. */
    INBOX_RECORDS = 3,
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

/* Where the records are. `load` gives the size, 0 without one. `save` changes all of a record or, with
 * false, nothing, and a size of 0 takes it away. It is called only for a change. */
typedef struct {
    size_t (*load)(int record, uint8_t to[INBOX_RECORD]);
    bool (*save)(int record, const uint8_t *from, size_t size);
} inbox_store_t;

typedef struct {
    const inbox_store_t *store; /* NULL for none: then nothing can wait. */
    inbox_entry_t come[INBOX_MAX]; /* Newest first. */
    uint32_t next; /* When the first of the waiting ones is due, 0 without any. */
    uint8_t come_n, muted_n;
    bool quiet;  /* Do not disturb. */
    bool silent; /* No sound with a banner. */
    uint16_t serial;
    char muted[INBOX_MUTED][INBOX_ID];
    struct {
        char app[INBOX_ID];
        uint32_t up;
    } loud[4]; /* Who made the last banners, and when. */
} inbox_t;

typedef enum {
    INBOX_REFUSED, /* No title, no clock, no room, also in the store, or a muted app. */
    INBOX_CAME,    /* In the list. */
    INBOX_WAITS,   /* For its time. */
    INBOX_SAME,    /* It waited already, with the same words. */
} inbox_result_t;

/* Empty, with the switches and the waiting ones of the records. A record that is damaged counts as
 * none. */
void inbox_start(inbox_t *in, const inbox_store_t *store);

/* `at` is when, 0 for now; `now` is the clock, 0 when it is not set. `line` may be NULL. */
inbox_result_t inbox_post(inbox_t *in, const char *app, uint16_t tag, const char *title,
                          const char *line, int64_t at, uint32_t now);
/* What a card said at its end. Comes also from a muted app. */
void inbox_alarm(inbox_t *in, const char *app, const char *title, const char *line, uint32_t now);
/* The owner has turned off the alarm of `app`. */
void inbox_alarm_done(inbox_t *in, const char *app);
/* Lets in what is due, oldest first, and returns how many of them the list holds. `*loud` tells whether to show and play
 * them: false when each is of an app that did so a moment ago. `up` is a clock that never jumps. */
int inbox_due(inbox_t *in, uint32_t now, uint32_t up, bool *loud);

/* Takes back those of `app` with `tag`, or all with 0, but not its alarms. */
void inbox_cancel(inbox_t *in, const char *app, uint16_t tag);
/* The app was removed: nothing of it stays, its mute included. */
void inbox_forget(inbox_t *in, const char *app);
void inbox_remove(inbox_t *in, int come);
void inbox_clear(inbox_t *in);

/* The one that comes as number `i` from now, 0 for the next. False when fewer wait. */
bool inbox_waiting(const inbox_t *in, int i, inbox_entry_t *out);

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
