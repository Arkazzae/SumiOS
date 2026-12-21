/* SNTP client (RFC 4330) for one server. One request at a time with a
 * random transmit timestamp as nonce. The time is set only from a reply
 * that passes every check. Poll sntp_step after ip_input. */
#pragma once
#include "ip.h"

enum { SNTP_TRIES = 3, SNTP_PORT = 123 };
enum {
    SNTP_EKISS = -30, /* Stratum 0: the server asks us to stop. */
};
/* 1 January 2024. Earlier results are refused. */
#define SNTP_FLOOR INT64_C(1704067200)

typedef void sntp_set_fn(void *context, int64_t utc_us);

typedef struct {
    ip_stack_t *stack;
    ip_udp_t socket;
    uint32_t server;
    sntp_set_fn *set;
    void *context;
    uint8_t nonce[8];
    uint32_t now, sent, due;
    int64_t utc_us; /* The time set, valid after IP_OK. */
    uint8_t tries;
    bool open, pending;
    int8_t result; /* IP_AGAIN while running. */
} sntp_t;

int sntp_start(sntp_t *t, ip_stack_t *s, uint32_t server, sntp_set_fn *set, void *context,
               uint32_t now);
/* IP_AGAIN, IP_OK once the time was set, or a negative error. */
int sntp_step(sntp_t *t, uint32_t now);
void sntp_stop(sntp_t *t);
/* An NTP timestamp as Unix microseconds, with the RFC 4330 era rule:
 * seconds with the top bit clear count from 7 February 2036. */
int64_t sntp_unix_us(uint32_t seconds, uint32_t fraction);
