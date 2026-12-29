#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sumios/key.h"

/* The PIN in front of everything. The lock knows nothing of the screens: the
 * desktop gives it every key first, lock_view.c draws it and runtime.c gives it
 * its turns. While it is there nothing behind it gets a key or draws. */

/* Nothing of what the device holds may show or be started. For everybody. */
bool s3_locked(void);

/* In the store under S3_SYSTEM_ID, as bytes, the numbers low byte first. */
#define S3_LOCK_KEY "lock"
enum { S3_PIN_LEAST = 4, S3_PIN_MOST = 8, S3_LOCK_BYTES = 56 };
#ifndef S3_LOCK_ROUNDS
/* About a quarter of a second by an estimate, see docs/architecture.md. */
#define S3_LOCK_ROUNDS 40000
#endif
/* When the screen has been dark for so long it locks. It always does at a start. */
enum s3_lock_when { S3_LOCK_DARK, S3_LOCK_MINUTE, S3_LOCK_FIVE, S3_LOCK_START, S3_LOCK_WHENS };
/* Wrong tries before the first wait. */
enum { S3_LOCK_TRIES = 5 };

/* After the store is mounted, before the first picture. */
void s3_lock_restore(int64_t now);
/* There is a record, and what it says. One that cannot be read counts. */
bool s3_lock_set(void);
enum s3_lock_when s3_lock_when(void);
/* Takes the new choice into the record. */
bool s3_lock_choose(unsigned when);

/* Locks at once, from wherever it is. False without a PIN. */
bool s3_lock_now(int64_t now);
/* `dark`: how long the screen has been dark, -1 while it is lit. `busy`: a
 * recording, a transfer or an update goes on, and the lock waits for its end.
 * True if it has locked or there is something new to draw. */
bool s3_lock_tick(int64_t now, int64_t dark, bool busy);
/* It locks once `busy` ends. */
void s3_lock_later(void);

/* Settings asks for a PIN in the same screen: a new one, another one, none. */
enum s3_lock_ask { S3_LOCK_NEW, S3_LOCK_CHANGE, S3_LOCK_REMOVE };
void s3_lock_ask(enum s3_lock_ask what, int64_t now);

/* What a key was: not for the lock, kept from everybody, or kept and something
 * changed on the screen. The release of a key held from before the lock came is
 * not for the lock: who got the press hears that it ended. */
enum { S3_LOCK_PASS, S3_LOCK_KEPT, S3_LOCK_DID };
int s3_lock_key(const os_key_t *event, int64_t now);
/* G0 while Settings asks: the question is dropped. */
void s3_lock_drop(void);
/* A shortcut took this press: its repeats and its release go nowhere. */
void s3_lock_swallow(uint16_t code);

/* The check of a PIN, in turns. */
bool s3_lock_working(void);
bool s3_lock_step(int64_t now); /* True when it has ended. */

/* The owner asked twice for everything to be erased, once. */
bool s3_lock_erases(void);
void s3_lock_erase_failed(void);
/* A card has ended with an alert: back to the clock, where it is said. */
void s3_lock_rings(void);

/* What to draw. */
typedef struct {
    enum { S3_LOCK_AWAY, S3_LOCK_CLOCK, S3_LOCK_PIN } shows;
    enum { S3_LOCK_TYPE, S3_LOCK_PRESENT, S3_LOCK_FIRST, S3_LOCK_AGAIN } wants;
    enum { S3_LOCK_SAYS_KEYS, S3_LOCK_SAYS_WRONG, S3_LOCK_SAYS_DIFFER, S3_LOCK_SAYS_UNSAVED,
           S3_LOCK_SAYS_FAILED, S3_LOCK_SAYS_UNERASED } says;
    uint8_t typed;     /* Digits, never which. */
    uint8_t left;      /* Tries before the next wait. */
    uint16_t wait;     /* Seconds until the next try, 0 for now. */
    bool working, broken; /* Has checked a PIN for a while; the record cannot be read. */
    bool offers;       /* To erase the device. */
    bool asks, again;  /* The dialog about that, and once more. */
    uint8_t choice;
    int64_t next;      /* When it changes by itself, INT64_MAX for never. */
} s3_lock_view_t;
s3_lock_view_t s3_lock_view(int64_t now);
