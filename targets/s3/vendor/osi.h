/* What the closed Wi-Fi library asks of an operating system, on the kernel
 * and the heap of this folder. One tick is one millisecond.
 *
 * The library's log lines are thrown away: they may hold the names of networks
 * and addresses. Of a single one, about the state of the link, two words of
 * its own are read. It gets no storage either, so it keeps nothing about them. */
#pragma once
#include "wifi_abi.h"

extern wa_osi_t vo_osi;

/* The library's events (WA_EVENT_...), in the task that sends them. Short,
 * and without a call back into the library. */
void vo_on_event(void (*fn)(int32_t id, const void *data, size_t size));

/* A new state of the link, "init", "auth", "assoc" or "run", and why: in the
 * lowest octet the first one of the frame that led to it (0xb0 authentication,
 * 0x10 association, 0xc0 and 0xa0 an end), or zero without one, and above it
 * the status or the reason in that frame. The library tells nobody else about
 * a refused association. In its task, and it may hold a lock there. */
void vo_on_state(void (*fn)(const char *to, unsigned code));

typedef struct {
    uint32_t interrupts;        /* requests for one that the CPU cannot give */
    uint32_t log_lines;         /* thrown away */
    uint32_t events;
} vo_facts_t;
extern vo_facts_t vo_facts;

/* The chip below: port_s3.c and radio.c, on the host the test. */
bool vo_port_route(uint32_t source, uint32_t number);   /* false: not one of ours */
bool vo_port_handler(uint32_t number, void (*fn)(void *), void *arg);
void vo_port_interrupts(uint32_t on, uint32_t off);
uint32_t vo_port_random(void);
void vo_port_mac(uint8_t mac[6]);                       /* the station's */
uint32_t vo_port_slow_clock(void);                      /* us per cycle, 12 bits of fraction */
void vo_port_phy(bool on);
void vo_port_clock(bool on);
void vo_port_reset_mac(void);
