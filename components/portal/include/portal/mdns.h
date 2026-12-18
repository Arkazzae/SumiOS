/* The device's own name on the local network, sumi.local, answered by multicast DNS (RFC 6762)
 * while the portal is on. Only an IPv4 address record is held, and a NSEC record that says there
 * is no other, so that a resolver asking for IPv6 stops waiting at once.
 *
 * Nothing here talks to the network. A portal_mdns_t is driven by two events, a packet that
 * arrived and time that passed, and each of them may give back one packet to send. Every buffer is
 * inside the struct or on the stack, so all of it is tested on a computer.
 *
 * The name is first probed three times, 250 ms apart. If another host answers for it, or probes
 * for it at the same moment and wins the tie, the name moves to sumi-2.local and on up to
 * sumi-9.local; after that the core gives up. A name that survived probing is announced twice,
 * one second apart, and then answered for until portal_mdns_goodbye.
 *
 * Addresses are IPv4 as a << 24 | b << 16 | c << 8 | d, as portal_host_ok takes them. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PORTAL_MDNS_PORT = 5353,
    PORTAL_MDNS_BASE_MAX = 15,             /* Bytes of the first label, such as sumi. */
    PORTAL_MDNS_NAME_MAX = PORTAL_MDNS_BASE_MAX + 8, /* With -9 and .local. */
    PORTAL_MDNS_PACKET_MAX = 512, /* Bytes of a packet this side builds; they are far smaller. */
    PORTAL_MDNS_TTL = 120,        /* Seconds, as the RFC gives for address records. */
    PORTAL_MDNS_LEGACY_TTL = 10,  /* For resolvers that are not multicast DNS. */
    PORTAL_MDNS_LAST = 9,         /* The highest number a name can take. */
    PORTAL_MDNS_PROBES = 3,
    PORTAL_MDNS_PROBE_MS = 250,
    PORTAL_MDNS_ANNOUNCES = 2,
    PORTAL_MDNS_ANNOUNCE_MS = 1000,
    PORTAL_MDNS_DEFER_MS = 1000, /* Before probing again after losing a tie. */
    /* Most questions and records looked at in one packet. Queries for one name carry a few. */
    PORTAL_MDNS_QUESTIONS = 16,
    PORTAL_MDNS_RECORDS = 32,
};

/* 224.0.0.251, where every query and most answers go. */
#define PORTAL_MDNS_GROUP (224u << 24 | 251u)

/* Nothing to wait for: no timed packet is due. */
#define PORTAL_MDNS_NEVER UINT32_MAX

typedef enum {
    PORTAL_MDNS_OFF,
    PORTAL_MDNS_PROBING,
    PORTAL_MDNS_ANNOUNCING, /* The name is held: it is answered for and announced. */
    PORTAL_MDNS_READY,
    PORTAL_MDNS_FAILED, /* sumi-9.local was taken too. Nothing is sent. */
} portal_mdns_state_t;

typedef struct {
    uint8_t data[PORTAL_MDNS_PACKET_MAX];
    size_t size;
    /* Where it goes: the group 224.0.0.251:5353, or one host. */
    uint32_t address;
    uint16_t port;
    bool unicast;
} portal_mdns_packet_t;

typedef struct {
    portal_mdns_state_t state;
    uint32_t address;
    uint8_t number; /* 1 for the bare name, then 2 to PORTAL_MDNS_LAST. */
    uint8_t step;   /* Probes or announcements sent of the current round. */
    uint32_t wait;  /* Milliseconds until the next timed packet, or PORTAL_MDNS_NEVER. */
    char base[PORTAL_MDNS_BASE_MAX + 1];
    /* The name being probed or held, such as sumi-2.local, and its labels as they travel. */
    char name[PORTAL_MDNS_NAME_MAX + 1];
    uint8_t wire[PORTAL_MDNS_NAME_MAX + 2];
    size_t wire_size;
} portal_mdns_t;

/* Starts probing `base`.local for `address`. The first probe goes on the first call of
 * portal_mdns_time. False, with the state off, for a base that is empty, too long, or not made of
 * letters, digits and inner hyphens. */
bool portal_mdns_begin(portal_mdns_t *m, const char *base, uint32_t address);

/* A packet arrived from `address`:`port`. True when `out` holds the reply. Any bytes are safe. */
bool portal_mdns_receive(portal_mdns_t *m, const uint8_t *data, size_t size, uint32_t address,
                         uint16_t port, portal_mdns_packet_t *out);

/* `ms` milliseconds passed. True when `out` holds a probe or an announcement. At most one is due
 * per call; call again with 0 while it returns true. */
bool portal_mdns_time(portal_mdns_t *m, uint32_t ms, portal_mdns_packet_t *out);

/* Milliseconds until portal_mdns_time has something to send, or PORTAL_MDNS_NEVER. */
uint32_t portal_mdns_wait(const portal_mdns_t *m);

/* The device's address changed, as when DHCP gives another. A held name is announced again with
 * it; a name being probed carries on with it. */
void portal_mdns_moved(portal_mdns_t *m, uint32_t address);

/* Stops. True when `out` holds the goodbye: the record with a TTL of 0, so that caches drop it at
 * once. Only a name that was announced gets one. */
bool portal_mdns_goodbye(portal_mdns_t *m, portal_mdns_packet_t *out);

/* The name held, for the screen and the Host check, or NULL while probing, off or failed. */
const char *portal_mdns_held(const portal_mdns_t *m);
