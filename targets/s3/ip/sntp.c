/* SNTP client from RFC 4330. The local clock is only the millisecond
 * counter, so the offset formula reduces to the server's transmit time
 * plus half the round trip less the server's own delay. */
#include "sntp.h"
#include <string.h>

#define EPOCH INT64_C(2208988800) /* 1900 to 1970 in seconds. */

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

int64_t sntp_unix_us(uint32_t seconds, uint32_t fraction)
{
    int64_t s = seconds;
    if (!(seconds & 0x80000000u))
        s += INT64_C(1) << 32;
    return (s - EPOCH) * 1000000 + (int64_t)(((uint64_t)fraction * 1000000) >> 32);
}

static void finish(sntp_t *t, int result)
{
    if (t->open)
        ip_udp_close(t->stack, &t->socket);
    t->open = t->pending = false;
    t->result = result;
}

static bool send(sntp_t *t)
{
    uint8_t p[48];
    memset(p, 0, sizeof p);
    p[0] = 4 << 3 | 3; /* LI 0, VN 4, client */
    memcpy(p + 40, t->nonce, 8);
    if (ip_udp_send(t->stack, &t->socket, t->server, SNTP_PORT, p, sizeof p) != IP_OK)
        return false;
    t->sent = t->now;
    return true;
}

static void receive(void *context, ip_udp_t *socket, const ip_datagram_t *g);

static void attempt(sntp_t *t)
{
    if (t->tries >= SNTP_TRIES) {
        finish(t, IP_ETIMEDOUT);
        return;
    }
    if (t->open)
        ip_udp_close(t->stack, &t->socket);
    t->open = ip_udp_open(t->stack, &t->socket, NULL, 0, receive, t) == IP_OK;
    if (!t->open) {
        finish(t, IP_EINUSE);
        return;
    }
    ip_random(t->stack, t->nonce, sizeof t->nonce);
    t->nonce[0] |= 0x80; /* Never all zero. */
    t->due = t->now + (2000u << t->tries);
    ++t->tries;
    t->pending = !send(t);
}

static void receive(void *context, ip_udp_t *socket, const ip_datagram_t *g)
{
    (void)socket;
    sntp_t *t = context;
    const uint8_t *p = g->data;
    if (t->result != IP_AGAIN || t->pending || g->source != t->server ||
        g->source_port != SNTP_PORT || g->size < 48)
        return;
    unsigned leap = p[0] >> 6, version = p[0] >> 3 & 7, mode = p[0] & 7, stratum = p[1];
    if (mode != 4 || version < 1 || version > 4 || memcmp(p + 24, t->nonce, 8))
        return;
    if (stratum == 0) {
        finish(t, SNTP_EKISS); /* Kiss-o'-death: stop asking this server. */
        return;
    }
    uint32_t sent = get32(p + 40), sent_fraction = get32(p + 44);
    if (leap == 3 || stratum > 15 || (!sent && !sent_fraction))
        return;
    int64_t t3 = sntp_unix_us(sent, sent_fraction);
    int64_t t2 = get32(p + 32) || get32(p + 36) ? sntp_unix_us(get32(p + 32), get32(p + 36)) : t3;
    int64_t round = (int64_t)(uint32_t)(t->stack->now - t->sent) * 1000;
    if (t2 > t3)
        return;
    int64_t delay = round - (t3 - t2);
    if (delay < 0)
        delay = 0;
    int64_t utc = t3 + delay / 2;
    if (utc < SNTP_FLOOR * 1000000)
        return;
    t->utc_us = utc;
    finish(t, IP_OK);
    if (t->set)
        t->set(t->context, utc);
}

int sntp_start(sntp_t *t, ip_stack_t *s, uint32_t server, sntp_set_fn *set, void *context,
               uint32_t now)
{
    memset(t, 0, sizeof *t);
    t->stack = s;
    t->server = server;
    t->set = set;
    t->context = context;
    t->now = now;
    t->result = IP_AGAIN;
    if (!server) {
        t->result = IP_EINVAL;
        return IP_EINVAL;
    }
    attempt(t);
    return t->result;
}

int sntp_step(sntp_t *t, uint32_t now)
{
    if (t->result != IP_AGAIN)
        return t->result;
    t->now = now;
    if ((int32_t)(now - t->due) >= 0)
        attempt(t);
    else if (t->pending)
        t->pending = !send(t);
    return t->result;
}

void sntp_stop(sntp_t *t)
{
    if (t->result == IP_AGAIN && t->stack)
        finish(t, IP_EABORTED);
}
