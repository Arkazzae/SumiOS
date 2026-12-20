/* Passive TCP for one USB peer. Each slot has a single unacknowledged
 * segment, including a private copy of file bytes for retransmission.
 * One HTTP request per connection. Never retransmit an application call. */
#include "internal.h"
#include "../boot/loader/sha256.h"

enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };

static unsigned span(const client_t *c)
{
    return c->length + ((c->flags & (SYN | FIN)) != 0);
}

static unsigned header(uint8_t *out, uint16_t port, uint32_t seq, uint32_t ack, unsigned flags)
{
    memset(out, 0, 20);
    put16(out, 80);
    put16(out + 2, port);
    put32(out + 4, seq);
    put32(out + 8, ack);
    out[12] = 5 << 4;
    out[13] = flags;
    put16(out + 14, 2 * MSS);
    if (flags & SYN) {
        out[12] = 6 << 4;
        put16(out + 20, 0x0204);
        put16(out + 22, MSS);
        return 24;
    }
    return 20;
}

static unsigned acknowledge(client_t *c, uint8_t *out)
{
    return header(out, c->port, c->tx + span(c), c->rx, ACK);
}

static unsigned send(client_t *c, uint8_t *out, uint32_t now)
{
    c->sent = now;
    unsigned h = header(out, c->port, c->tx, c->rx, ACK | c->flags);
    memcpy(out + h, c->data, c->length);
    return h + c->length;
}

static void discard(client_t *c)
{
    http_cancel(&c->http);
    memset(c, 0, sizeof *c);
}

static unsigned next(s3_net_t *net, client_t *c, uint8_t *out)
{
    if (c->state != OPEN || span(c) || c->http.state != REPLY || !c->window)
        return 0;
    unsigned limit = c->mss < c->window ? c->mss : c->window;
    int count = http_output(net, &c->http, c->data, limit);
    if (count < 0) {
        unsigned n = header(out, c->port, c->tx, c->rx, RST | ACK);
        discard(c);
        return n;
    }
    c->length = count;
    c->flags = count ? PSH : 0;
    if (!c->http.left && !c->http.file_left && (unsigned)count < c->window) {
        c->flags |= FIN;
        c->state = CLOSING;
    }
    c->retries = 0;
    return send(c, out, net->now);
}

static unsigned accept(s3_net_t *net, client_t *c, const uint8_t *p, unsigned h, uint8_t *out)
{
    unsigned mss = 536;
    for (unsigned i = 20; i < h;) {
        if (p[i] == 0)
            break;
        if (p[i] == 1) {
            ++i;
            continue;
        }
        if (i + 2 > h || p[i + 1] < 2 || p[i + 1] > h - i)
            return 0;
        if (p[i] == 2 && p[i + 1] == 4) {
            mss = be16(p + i + 2);
            if (!mss)
                return 0;
        }
        i += p[i + 1];
    }
    uint8_t digest[32];
    s3_sha256_t sha;
    s3_sha256_begin(&sha);
    s3_sha256_add(&sha, net->secret, sizeof net->secret);
    s3_sha256_add(&sha, p, 8);
    s3_sha256_add(&sha, &net->counter, sizeof net->counter);
    s3_sha256_end(&sha, digest);
    ++net->counter;
    discard(c);
    c->port = be16(p);
    c->state = SYN_RCVD;
    c->flags = SYN;
    c->mss = mss < MSS ? mss : MSS;
    c->tx = be32(digest) + net->now * 250u;
    c->rx = be32(p + 4) + 1;
    c->last = net->now;
    return send(c, out, net->now);
}

unsigned tcp_input(s3_net_t *net, const uint8_t *p, unsigned size, uint8_t *out)
{
    unsigned port = be16(p), h = (p[12] >> 4) * 4, flags = p[13];
    if (!port || be16(p + 2) != 80 || h < 20 || h > size || (flags & 32))
        return 0;
    uint32_t seq = be32(p + 4), ack = be32(p + 8);
    client_t *c = NULL, *available = NULL;
    for (unsigned i = 0; i < CLIENTS; ++i) {
        client_t *s = &net->clients[i];
        if (s->state == FREE || (!available && s->state == TIME_WAIT))
            available = s;
        if (s->port == port)
            c = s;
    }
    if (flags & RST) {
        if (c && seq == c->rx && c->state != TIME_WAIT)
            discard(c);
        return 0;
    }
    if (flags & SYN) {
        if (flags & (ACK | FIN))
            return 0;
        if (c && c->state == SYN_RCVD && c->rx == seq + 1)
            return send(c, out, net->now);
        if (c && c->state != TIME_WAIT)
            return acknowledge(c, out);
        if (c || available)
            return accept(net, c ? c : available, p, h, out);
        return 0;
    }
    if (!c || !(flags & ACK))
        return 0;
    if (c->state == TIME_WAIT)
        return flags & FIN ? acknowledge(c, out) : 0;
    if (seq != c->rx || ack - c->tx > span(c))
        return acknowledge(c, out);
    if (c->state == SYN_RCVD && ack != c->tx + 1)
        return 0;

    c->window = be16(p + 14);
    unsigned taken = ack - c->tx;
    if (taken) {
        c->last = net->now;
        c->tx = ack;
        c->retries = 0;
        if (taken == span(c)) {
            c->length = c->flags = 0;
            if (c->state == SYN_RCVD)
                c->state = OPEN;
        } else {
            c->length -= taken;
            memmove(c->data, c->data + taken, c->length);
        }
    }

    /* A repeated, pipelined or out-of-order body must not enter the
     * request parser again. A client may half-close after its request. */
    unsigned bytes = size - h;
    if (bytes && !c->eof && c->state == OPEN && c->http.state != REPLY) {
        c->last = net->now;
        c->rx += bytes;
        http_input(net, &c->http, p + h, bytes);
    } else if (bytes) {
        return acknowledge(c, out);
    }
    if (flags & FIN) {
        ++c->rx;
        c->eof = true;
        if (c->state == OPEN && c->http.state != REPLY) {
            unsigned n = header(out, c->port, c->tx, c->rx, RST | ACK);
            discard(c);
            return n;
        }
    }
    if (c->state == CLOSING && !span(c) && c->eof) {
        c->state = TIME_WAIT;
        c->last = net->now;
        http_cancel(&c->http);
    }
    unsigned n = next(net, c, out);
    return n ? n : (bytes || (flags & FIN)) ? acknowledge(c, out) : 0;
}

unsigned tcp_tick(s3_net_t *net, uint8_t *out)
{
    for (unsigned i = 0; i < CLIENTS; ++i) {
        client_t *c = &net->clients[i];
        if (c->state == FREE)
            continue;
        uint32_t idle = net->now - c->last;
        if (idle >= (c->state == TIME_WAIT ? 120000u : 30000u)) {
            discard(c);
            continue;
        }
        if (span(c) && net->now - c->sent >= (1000u << c->retries)) {
            if (c->retries == 4) {
                discard(c);
                continue;
            }
            ++c->retries;
            return send(c, out, net->now);
        }
    }
    return 0;
}
