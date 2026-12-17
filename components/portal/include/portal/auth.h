/* Pairing and sessions of the web portal at sumi.local: the code on the screen, the waits after
 * wrong codes, and the browsers that paired, as section 2 of the portal's HTTP contract says.
 *
 * Nothing here talks to the device. Random bytes and SHA-256 come through portal_io_t and every
 * time is an argument, so all of it is tested on a computer. One portal_auth_t holds the whole
 * state in fixed blocks; the sessions are kept between starts as a blob of PORTAL_BLOB_SIZE
 * bytes. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PORTAL_CODE_DIGITS = 6,
    PORTAL_TOKEN_BYTES = 16,
    PORTAL_TOKEN_HEX = 32, /* Lowercase hex digits of a token as it travels. */
    PORTAL_SESSIONS = 8,
    PORTAL_NAME_MAX = 31, /* Bytes of the name of a session. */
    PORTAL_ADDRESSES = 16,
    PORTAL_EXPIRY_DAYS = 90,
    PORTAL_WRONG_TO_LOCK = 3,      /* Wrong codes in a row from one address. */
    PORTAL_FIRST_WAIT = 30,        /* Seconds, then twice as long after every further wrong code, */
    PORTAL_LONGEST_WAIT = 15 * 60, /* up to this. */
    PORTAL_WRONG_PER_MINUTE = 10,  /* From all addresses together. */
    PORTAL_BLOB_VERSION = 1,
    /* The version byte, per session whether it is on, its hash, name and two days, and a CRC-32. */
    PORTAL_BLOB_SESSION = 1 + 32 + PORTAL_NAME_MAX + 1 + 2 + 2,
    PORTAL_BLOB_SIZE = 1 + PORTAL_SESSIONS * PORTAL_BLOB_SESSION + 4,
};

/* What only the device can do. */
typedef struct {
    void *context;
    /* Bytes that nobody can guess, from the hardware generator. */
    void (*random)(void *context, void *out, size_t size);
    void (*sha256)(void *context, const void *data, size_t size, uint8_t digest[32]);
} portal_io_t;

/* Days count from 1970-01-01 in UTC. Day 0 means that the clock was not set: a session made then
 * starts counting its 90 days on the first day that is known. */
typedef struct {
    bool on;
    uint8_t hash[32]; /* SHA-256 of the 32 hex digits of the token. The token itself is not kept. */
    char name[PORTAL_NAME_MAX + 1];
    uint16_t made, used;
} portal_session_t;

/* An address that sent codes. Times are seconds of a clock that only goes forward, such as the time
 * since start; none of it is kept over a restart. */
typedef struct {
    bool on;
    uint8_t wrong; /* In a row. */
    uint32_t address;
    uint32_t seen;
    uint32_t until; /* Locked before this. */
} portal_address_t;

typedef struct {
    const portal_io_t *io;
    char code[PORTAL_CODE_DIGITS + 1];
    portal_session_t sessions[PORTAL_SESSIONS];
    /* Which session was used last when several were used on the same day, larger is later. Only
     * in RAM: after a restart the days decide alone. */
    uint32_t touched[PORTAL_SESSIONS];
    uint32_t touches;
    portal_address_t addresses[PORTAL_ADDRESSES];
    uint32_t minute;      /* When the minute of the limit for all addresses began. */
    uint8_t minute_wrong; /* Wrong codes in it. */
    /* The sessions differ from what portal_auth_save gave last, so they need to be stored. */
    bool changed;
} portal_auth_t;

/* No sessions, no addresses, and a new code. Then portal_auth_load gives back what was stored. */
void portal_auth_start(portal_auth_t *a, const portal_io_t *io);

/* Draws a new code of six digits, each as likely as any other, leading zeros included. */
void portal_auth_new_code(portal_auth_t *a);

/* Seconds before a code from `address` is even looked at: its own lock or the limit for everyone,
 * whichever ends later. 0 when it may try now. */
uint32_t portal_auth_wait(const portal_auth_t *a, uint32_t address, uint32_t now);

typedef enum {
    PORTAL_PAIRED,
    PORTAL_WRONG_CODE,
    PORTAL_LOCKED, /* The code was not looked at. */
} portal_pair_t;

/* A code from `address`. A locked address, or any while the limit for everyone holds, gets
 * PORTAL_LOCKED and `wait`, and its code is neither checked nor counted. Anything that is not the
 * six digits on the screen is a wrong code. The right one clears the address, makes a session named
 * after the User-Agent `agent`, writes its token as 32 hex digits and a zero, and draws a new code.
 * `now` is in seconds as for portal_auth_wait, `day` as in portal_session_t. */
portal_pair_t portal_auth_pair(portal_auth_t *a, uint32_t address, const char *code,
                               size_t code_size, uint32_t now, uint16_t day, const char *agent,
                               size_t agent_size, char token[PORTAL_TOKEN_HEX + 1], uint32_t *wait);

/* The session of a token, -1 for none, after the expired ones are gone. Marks it used on `day`. */
int portal_auth_find(portal_auth_t *a, const char *token, size_t size, uint16_t day);

/* Ends sessions unused for 90 days. Without a clock (day 0) nothing ends. */
void portal_auth_expire(portal_auth_t *a, uint16_t day);

void portal_auth_logout(portal_auth_t *a, int session);
void portal_auth_logout_all(portal_auth_t *a);

/* The sessions as a blob to keep in NVS. Clears `changed`. */
void portal_auth_save(portal_auth_t *a, uint8_t blob[PORTAL_BLOB_SIZE]);

/* Takes the sessions from a blob that portal_auth_save made. One of another size, version or
 * checksum, or with anything out of place, is refused whole: no sessions, and false. */
bool portal_auth_load(portal_auth_t *a, const void *blob, size_t size);

/* A short name for a session from its User-Agent: "Chrome on Mac", "Firefox on Windows", "sumi"
 * for the command line, "Browser" when nothing is known. Made only of fixed words, so any bytes
 * can come in. At most PORTAL_NAME_MAX bytes and a zero. */
void portal_device_name(const char *agent, size_t size, char out[PORTAL_NAME_MAX + 1]);
