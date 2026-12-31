/* The live screen: a WebSocket (RFC 6455) for one browser. It gets the picture
 * of mirror.h eight columns at a time, as components/portal/src/screen.c puts
 * them in a message, and sends keys back. Over Wi-Fi, where the network reads
 * along and can take a session, it only watches.
 *
 * Nothing holds a whole picture. A look goes over all columns, one group in a
 * step, and sends those that changed since the browser had them. When another
 * picture comes meanwhile, the next look finds what it changed. So a picture
 * that moves can be of two moments for a while, and one that stands is right. */
#include "internal.h"
#include "../mirror.h"
#include "../vault.h"
#include <stdio.h>

enum {
    PERIOD = 66,  /* ms between two looks: 15 pictures a second. */
    PING = 10000, /* ms. A browser answers by itself, and QUIET ends one that is gone. */
    MASKED = 6,   /* Bytes in front of what a browser sends. */
    COLUMNS = S3_MIRROR_COLUMNS,
    MESSAGE = PORTAL_SCREEN_SIZE(COLUMNS),
    END = 3,      /* A picture is complete. */
    WHOLE = 4 + MESSAGE + END, /* The most that one step sends. */
};
_Static_assert((int)WHOLE <= (int)SEND, "a group and the end of its picture fit in the send buffer");
_Static_assert((int)COLUMNS == (int)PORTAL_SCREEN_UNIT && (int)GFX_ROWS == (int)PORTAL_SCREEN_STRIDE, "strips are what screen.h reads");

enum { TEXT = 1, BINARY = 2, CLOSE = 8, ASK = 9, ANSWER = 10 };
/* Why a connection ends. */
enum { DONE = 1000, WRONG = 1002, STRANGE = 1003, LONG = 1009, LATER = 1013 };

/* ---- To begin ---- */

/* SHA-1 of the key and the name of the protocol, in base64. */
static bool accept(const char key[24], char out[29])
{
    static const char name[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint8_t digest[32] = {0}, block[2][64] = {0};
    memcpy(block[0], key, 24);
    memcpy(block[0] + 24, name, 36);
    block[0][60] = 0x80;
    put16(block[1] + 62, 60 * 8);
    vault_acquire();
    bool ok = vault_sha(true, true, digest, block[0]) && vault_sha(true, false, digest, block[1]);
    vault_release();
    for (unsigned i = 0; i < 20; i += 3) {
        unsigned v = digest[i] << 16 | digest[i + 1] << 8 | (i < 18 ? digest[i + 2] : 0);
        for (unsigned j = 0; j < 4; ++j)
            *out++ = digits[v >> (18 - 6 * j) & 63];
    }
    out[-1] = '=';
    *out = 0;
    return ok;
}

static const client_t *viewer(const s3_net_t *net)
{
    for (unsigned i = 0; net && i < CLIENTS; ++i)
        if (net->clients[i].http.state == HTTP_WATCH && !net->clients[i].http.live.end)
            return &net->clients[i];
    return NULL;
}

void watch_open(s3_net_t *net, http_t *h, uint8_t *buffer, const char *key)
{
    char answer[29];
    bool taken = viewer(net); /* The desktop needs the other connections. */
    if (!accept(key, answer)) {
        net->failed = true; /* As with the random source, no answer is better than a wrong one. */
        return;
    }
    memset(&h->live, 0, sizeof h->live);
    h->live.end = taken ? LATER : 0;
    h->live.began = net->now - PERIOD;
    h->live.pinged = net->now;
    h->ready = snprintf((char *)buffer, SEND, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                        "Connection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n", answer);
    h->state = HTTP_WATCH;
}

/* ---- What it sends ---- */

/* False while there is no place for the key: the message then waits. */
static bool take_key(watch_t *v, uint16_t code, uint8_t held, uint8_t kind)
{
    if (v->count == LIVE_KEYS)
        return false;
    unsigned i = (v->first + v->count++) % LIVE_KEYS;
    v->keys[i].code = code;
    v->keys[i].held = held;
    v->keys[i].kind = kind;
    return true;
}

/* A whole message is in frame. False when it has to stay there. */
static bool message(const s3_net_t *net, watch_t *v)
{
    uint8_t *data = v->frame + MASKED;
    unsigned size = v->used - MASKED;
    for (unsigned i = 0; i < size; ++i)
        data[i] ^= v->frame[2 + i % 4];
    memset(v->frame + 2, 0, 4); /* Once, however often this is called. */
    uint16_t code;
    uint8_t held, kind;
    switch (v->frame[0] & 15) {
    case TEXT:
        return net->wifi || !portal_read_key(data, size, &code, &held, &kind) || take_key(v, code, held, kind);
    case ASK:
        v->echo = true;
        return false; /* watch_step takes it from here. */
    case ANSWER:
        return true;
    }
    v->end = STRANGE;
    return true;
}

unsigned watch_input(s3_net_t *net, http_t *h, const uint8_t *data, unsigned size)
{
    watch_t *v = &h->live;
    unsigned took = 0;
    while (!v->end && !v->echo) {
        if (v->used >= 2 && v->used == MASKED + (v->frame[1] & 127)) {
            if (!message(net, v))
                break;
            v->used = 0;
            continue;
        }
        if (took == size)
            break;
        v->frame[v->used++] = data[took++];
        if (v->used != 2)
            continue;
        /* One that is whole and masked, and no longer than a key is. */
        if ((v->frame[0] & 15) == CLOSE)
            v->end = DONE;
        else if ((v->frame[0] & 0xf0) != 0x80 || !(v->frame[1] & 0x80))
            v->end = WRONG;
        else if (MASKED + (v->frame[1] & 127) > (int)sizeof v->frame)
            v->end = LONG;
    }
    return v->end ? size : took;
}

/* A browser that is new or gone does not hold what the one before it held. */
static bool lets_go(const client_t *c)
{
    return !c || !c->http.live.met;
}

bool watch_keys(const s3_net_t *net, const uint16_t held[S3_PORTAL_HELD])
{
    const client_t *c = viewer(net);
    for (unsigned i = 0; i < S3_PORTAL_HELD; ++i)
        if (held[i] && lets_go(c))
            return true;
    return c && c->http.live.count;
}

bool watch_key(s3_net_t *net, uint16_t held[S3_PORTAL_HELD], os_key_t *out)
{
    const client_t *c = viewer(net);
    for (unsigned i = 0; i < S3_PORTAL_HELD; ++i)
        if (held[i] && lets_go(c)) {
            *out = (os_key_t){.code = held[i], .kind = OS_RELEASE};
            held[i] = 0;
            return true;
        }
    if (!c)
        return false;
    watch_t *v = &net->clients[c - net->clients].http.live;
    v->met = true;
    if (!v->count)
        return false;
    *out = (os_key_t){.code = v->keys[v->first].code, .held = v->keys[v->first].held,
                      .kind = (os_key_kind_t)v->keys[v->first].kind};
    v->first = (v->first + 1) % LIVE_KEYS;
    --v->count;
    uint16_t *place = NULL;
    for (unsigned i = 0; i < S3_PORTAL_HELD; ++i)
        if (held[i] == out->code || (!held[i] && !place))
            place = &held[i];
    if (place && out->kind != OS_REPEAT)
        *place = out->kind == OS_PRESS ? out->code : 0;
    return true;
}

/* ---- What it gets ---- */

static bool put(client_t *c, unsigned kind, const void *data, unsigned size)
{
    uint8_t head[4] = {0x80 | kind, size < 126 ? size : 126, size >> 8, size};
    ip_tcp_write(&c->tcp, head, size < 126 ? 2 : 4);
    ip_tcp_write(&c->tcp, data, size);
    return true;
}

/* Eight columns, if the browser has others. */
static void group(client_t *c, watch_t *v)
{
    uint8_t *out;
    size_t room;
    int x = v->at * COLUMNS, from, count;
    const uint16_t *strip = s3_mirror_strip(x, &out, &room);
    if (room < MESSAGE || !portal_tracker_changed(&v->sent, x, COLUMNS, strip, &from, &count))
        return;
    v->some = put(c, BINARY, out, portal_screen_group(out, from, count, strip + (from - x) * GFX_ROWS));
}

bool watch_step(s3_net_t *net, client_t *c)
{
    static const char *const words[] = {
        [S3_MIRROR_SHOWS] = "{\"screen\":\"on\"}", [S3_MIRROR_PRIVATE] = "{\"screen\":\"private\"}",
        [S3_MIRROR_DARK] = "{\"screen\":\"off\"}",
    };
    http_t *h = &c->http;
    watch_t *v = &h->live;
    if (h->ready) { /* It lies in tx, see http_t. */
        ip_tcp_commit(&c->tcp, h->ready);
        h->ready = 0;
        return true;
    }
    if (sizeof c->tx - c->tcp.tx_used < WHOLE)
        return false; /* The computer has not taken what went before. */
    if (v->end) {
        uint8_t code[2];
        put16(code, v->end);
        put(c, CLOSE, code, sizeof code);
        ip_tcp_close(&c->tcp);
        h->until = net->now + QUIET;
        return c->closing = true;
    }
    if (v->echo) {
        put(c, ANSWER, v->frame + MASKED, v->used - MASKED);
        v->used = 0;
        v->echo = false;
        return true;
    }
    if (net->now - v->pinged >= PING) {
        v->pinged = net->now;
        return put(c, ASK, NULL, 0);
    }
    s3_mirror_t is = s3_mirror();
    if (is == S3_MIRROR_WAITS)
        return false;
    if (v->told != is + 1) {
        v->told = is + 1;
        return put(c, TEXT, words[is], strlen(words[is]));
    }
    if (is != S3_MIRROR_SHOWS)
        return false;
    if (!v->at) {
        if (net->now - v->began < PERIOD)
            return false;
        bool fresh = s3_mirror_fresh();
        if (v->looked && !fresh)
            return false;
        v->looked = true;
        v->began = net->now;
        v->some = false;
    }
    bool some = v->some;
    v->some = false;
    group(c, v);
    v->some |= some;
    v->at = (v->at + 1) % PORTAL_SCREEN_UNITS;
    if (!v->at && v->some) {
        static const uint8_t end = PORTAL_SCREEN_FRAME_END;
        put(c, BINARY, &end, 1);
    }
    return true;
}
