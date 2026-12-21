/* A virtual Ethernet link for host tests of targets/s3/ip. Frames the
 * stack sends queue up in out. Frames for the stack queue up in in.
 * Helpers build Ethernet, IPv4, UDP and TCP with correct checksums. */
#pragma once
#include "../ip/ip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIRE_FRAMES = 64, WIRE_SIZE = 1518 };

typedef struct {
    ip_link_t link;
    uint8_t tx[WIRE_SIZE], current[WIRE_SIZE];
    uint8_t out[WIRE_FRAMES][WIRE_SIZE], in[WIRE_FRAMES][WIRE_SIZE];
    unsigned out_size[WIRE_FRAMES], in_size[WIRE_FRAMES];
    unsigned out_head, out_count, in_head, in_count, submitted;
    bool busy; /* The driver has no free transmit buffer. */
} wire_t;

static uint8_t *wire_buffer(void *context)
{
    wire_t *w = context;
    return w->busy || w->out_count == WIRE_FRAMES ? NULL : w->tx;
}

static bool wire_submit(void *context, unsigned size)
{
    wire_t *w = context;
    if (w->busy || w->out_count == WIRE_FRAMES || size < 60 || size > 1514)
        return false;
    unsigned at = (w->out_head + w->out_count++) % WIRE_FRAMES;
    memcpy(w->out[at], w->tx, size);
    w->out_size[at] = size;
    ++w->submitted;
    return true;
}

static unsigned wire_receive(void *context, const uint8_t **frame)
{
    wire_t *w = context;
    if (!w->in_count)
        return 0;
    unsigned size = w->in_size[w->in_head];
    memcpy(w->current, w->in[w->in_head], size);
    w->in_head = (w->in_head + 1) % WIRE_FRAMES;
    --w->in_count;
    *frame = w->current;
    return size;
}

static const ip_link_ops_t wire_ops = {wire_buffer, wire_submit, wire_receive};

static inline void wire_init(wire_t *w, const uint8_t mac[6])
{
    memset(w, 0, sizeof *w);
    w->link.ops = &wire_ops;
    w->link.context = w;
    memcpy(w->link.mac, mac, 6);
    w->link.up = true;
}

/* Queue a frame for the stack. False when the queue is full. */
static inline bool wire_put(wire_t *w, const void *frame, unsigned size)
{
    if (w->in_count == WIRE_FRAMES || size > WIRE_SIZE)
        return false;
    unsigned at = (w->in_head + w->in_count++) % WIRE_FRAMES;
    memcpy(w->in[at], frame, size);
    w->in_size[at] = size;
    return true;
}

/* Take the oldest frame the stack sent. Returns its size or 0. */
static inline unsigned wire_take(wire_t *w, uint8_t *frame)
{
    if (!w->out_count)
        return 0;
    unsigned size = w->out_size[w->out_head];
    memcpy(frame, w->out[w->out_head], size);
    w->out_head = (w->out_head + 1) % WIRE_FRAMES;
    --w->out_count;
    return size;
}

static inline void wire_drop(wire_t *w)
{
    w->out_head = w->out_count = 0;
}

static inline unsigned wire_be16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static inline uint32_t wire_be32(const uint8_t *p) { return (uint32_t)wire_be16(p) << 16 | wire_be16(p + 2); }
static inline void wire_put16(uint8_t *p, unsigned x) { p[0] = x >> 8; p[1] = x; }
static inline void wire_put32(uint8_t *p, uint32_t x) { wire_put16(p, x >> 16); wire_put16(p + 2, x); }

static inline unsigned wire_sum(const uint8_t *p, size_t n, uint32_t sum)
{
    for (; n >= 2; p += 2, n -= 2)
        sum += wire_be16(p);
    if (n)
        sum += *p << 8;
    while (sum >> 16)
        sum = (sum & 65535) + (sum >> 16);
    return sum;
}

static inline unsigned wire_pseudo(uint32_t src, uint32_t dst, unsigned proto, unsigned len)
{
    return (src >> 16) + (src & 65535) + (dst >> 16) + (dst & 65535) + proto + len;
}

/* Ethernet and IPv4 around a payload. The UDP, TCP or ICMP checksum
 * inside the payload is filled in. Returns the frame size. */
static inline unsigned wire_ipv4(uint8_t *f, const uint8_t to[6], const uint8_t from[6],
                                 uint32_t src, uint32_t dst, unsigned proto,
                                 const void *payload, unsigned size)
{
    memcpy(f, to, 6);
    memcpy(f + 6, from, 6);
    wire_put16(f + 12, 0x800);
    uint8_t *p = f + 14, *t = f + 34;
    memset(p, 0, 20);
    p[0] = 0x45;
    wire_put16(p + 2, size + 20);
    wire_put16(p + 4, 0x1234);
    p[8] = 64;
    p[9] = proto;
    wire_put32(p + 12, src);
    wire_put32(p + 16, dst);
    wire_put16(p + 10, ~wire_sum(p, 20, 0));
    memcpy(t, payload, size);
    if (proto == 17 || proto == 6) {
        unsigned at = proto == 17 ? 6 : 16;
        wire_put16(t + at, 0);
        unsigned sum = ~wire_sum(t, size, wire_pseudo(src, dst, proto, size)) & 65535;
        wire_put16(t + at, !sum && proto == 17 ? 65535 : sum);
    } else if (proto == 1) {
        wire_put16(t + 2, 0);
        wire_put16(t + 2, ~wire_sum(t, size, 0));
    }
    unsigned total = size + 34;
    if (total < 60) {
        memset(f + total, 0, 60 - total);
        total = 60;
    }
    return total;
}

static inline unsigned wire_udp(uint8_t *f, const uint8_t to[6], const uint8_t from[6],
                                uint32_t src, unsigned sport, uint32_t dst, unsigned dport,
                                const void *data, unsigned size)
{
    uint8_t u[1500];
    wire_put16(u, sport);
    wire_put16(u + 2, dport);
    wire_put16(u + 4, size + 8);
    wire_put16(u + 6, 0);
    memcpy(u + 8, data, size);
    return wire_ipv4(f, to, from, src, dst, 17, u, size + 8);
}

static inline unsigned wire_tcp(uint8_t *f, const uint8_t to[6], const uint8_t from[6],
                                uint32_t src, unsigned sport, uint32_t dst, unsigned dport,
                                uint32_t seq, uint32_t ack, unsigned flags, unsigned window,
                                const void *options, unsigned option_size,
                                const void *data, unsigned size)
{
    uint8_t t[1500];
    unsigned header = 20 + option_size;
    memset(t, 0, header);
    wire_put16(t, sport);
    wire_put16(t + 2, dport);
    wire_put32(t + 4, seq);
    wire_put32(t + 8, ack);
    t[12] = header / 4 << 4;
    t[13] = flags;
    wire_put16(t + 14, window);
    if (option_size)
        memcpy(t + 20, options, option_size);
    if (size)
        memcpy(t + header, data, size);
    return wire_ipv4(f, to, from, src, dst, 6, t, header + size);
}

/* Check a frame the stack sent: lengths and every checksum. */
static inline bool wire_valid(const uint8_t *f, unsigned size)
{
    if (size < 60 || size > 1514)
        return false;
    if (wire_be16(f + 12) == 0x806)
        return true;
    if (wire_be16(f + 12) != 0x800)
        return false;
    const uint8_t *p = f + 14;
    unsigned total = wire_be16(p + 2), header = (p[0] & 15) * 4;
    if (p[0] >> 4 != 4 || header != 20 || total < 20 || total > size - 14 ||
        wire_sum(p, 20, 0) != 65535)
        return false;
    const uint8_t *t = p + 20;
    unsigned length = total - 20;
    uint32_t src = wire_be32(p + 12), dst = wire_be32(p + 16);
    if (p[9] == 6 || p[9] == 17)
        return wire_sum(t, length, wire_pseudo(src, dst, p[9], length)) == 65535;
    if (p[9] == 1)
        return wire_sum(t, length, 0) == 65535;
    return true;
}
