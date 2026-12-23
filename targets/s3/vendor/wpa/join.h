/* Joining a network, in a build with S3_VENDOR_JOIN. Called from a task on
 * CPU1, after vs_start() and before vs_stop(), by one task at a time. With
 * vr_receive_only set (radio.h) no network answers.
 *
 *     if (vs_join(name, size, password) && vs_settled(20000) == VS_JOINED)
 *         ...
 *     else
 *         look at vs_link.why
 *
 * A connection that ends does so in the background: vs_link.state goes back to
 * VS_APART, with the reason beside it. Nothing here tries again by itself. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* vs_link.state */
enum { VS_APART, VS_JOINING, VS_JOINED, VS_LEAVING };

/* vs_link.why. The library reports a number; wrong passwords have several and
 * share them with an access point that stopped answering in the middle. */
enum {
    VS_NOTHING_WRONG,
    VS_ABSENT,          /* no network of this name was heard */
    VS_PASSWORD,        /* the keys do not match, most likely */
    VS_SECURITY,        /* open, WEP or WPA, or TKIP in it */
    VS_GONE,            /* joined, and then no beacon any more */
    VS_SENT_AWAY,       /* the access point ended it: reason below 200 */
    VS_LEFT,            /* vs_leave() */
    VS_NO_LUCK,         /* anything else */
};

typedef struct {
    volatile uint8_t state;
    uint8_t why;
    uint8_t reason;     /* Espressif's wifi_err_reason_t, 0 for none */
    bool wpa3;          /* the connection uses SAE */
    int32_t error;      /* the library's, where vs_join() or vs_leave() is false */
    uint16_t joined, ended;
} vs_link_t;
extern vs_link_t vs_link;

/* Starts to join: scans, then takes the strongest access point of this name,
 * with WPA3 where it has that. A name of 1 to 32 octets, none of them zero.
 * A password of 8 to 63 printable characters, or a key as 64 hexadecimal
 * digits for WPA2. The library keeps the password in RAM. False: nothing was
 * started. */
bool vs_join(const uint8_t *name, size_t size, const char *password);
/* The same network again. A WPA3 key that is still in the cache is used
 * without a new exchange. */
bool vs_rejoin(void);
bool vs_leave(void);
/* The state once it is neither joining nor leaving, or when the time is up. */
unsigned vs_settled(uint32_t ms);

/* station.c: an event of the library, and the end of it all. */
void vs_link_event(int32_t id, const void *data, size_t size);
void vs_link_reset(void);
