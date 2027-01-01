/* Blocking network calls for services that run on fibers. A call parks
 * its fiber while it waits for the network and returns when the data is
 * there, the wait times out or the fiber is cancelled. Outside a fiber
 * every wait fails at once. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../tls/client.h"
#include "rules.h"

/* One TLS connection at once. Others wait for it (room.h). */
#ifndef SVC_CONNECTIONS
#define SVC_CONNECTIONS 1
#endif

enum {
    SVC_FAILED = -1,     /* network or protocol error */
    SVC_TIMEOUT = -2,
    SVC_NO_ROOM = -3,    /* every connection is in use */
    SVC_REFUSED = -4,    /* a URL, scheme or redirect this client will not follow */
    SVC_STOPPED = -5,    /* the fiber was cancelled or the caller gave up */
    SVC_TYPE = 64,       /* the longest media type with its end */
    SVC_HEAD_MAX = 2048,   /* the longest line of a head that is read whole */
    SVC_HEADS_MAX = 32768, /* status line and header fields before one response's body */
};

/* Platform hooks. svc_random must come from a strong source. svc_utc is
 * seconds since 1970 for certificate dates, 0 while the clock is unset. */
void svc_random(void *out, size_t size);
int64_t svc_utc(void);
/* A counter that runs within a fiber's turn, modulo 2^32, and how many of
 * its counts one turn may spend on a handshake. 0 for a single piece of work
 * a turn, while sound or a game needs the passes to stay short. */
uint32_t svc_count(void);
uint32_t svc_turn(void);
/* A server's own CA with this side's certificate and private key, all
 * DER, for mutual TLS. The buffers stay valid until the connection closes. */
typedef struct {
    const uint8_t *ca, *cert, *key;
    size_t ca_size, cert_size, key_size;
} svc_identity_t;

/* The single place that decides which certificates a host may present.
 * The name is already set. Fills now and the trust: the built-in Mozilla
 * roots, or only the identity's CA when one is given, along with its
 * client certificate. False while the clock is unset. */
bool svc_trust(tls_peer_t *peer, const svc_identity_t *identity);
#ifdef SVC_TEST_TRUST
/* Host tests only: one more CA trusted next to the roots. NULL clears. */
void svc_trust_test_ca(const uint8_t *der, size_t size);
#endif

/* One TCP connection, optionally under TLS. */
typedef struct channel {
    int tcp;
    bool secure, ended;
    uint32_t timeout;           /* longest single wait, ms */
    uint32_t deadline;          /* absolute, when limited */
    bool limited;
    bool (*stop)(void);         /* polled before each wait */
    const uint8_t *plain;       /* decrypted bytes not yet returned */
    size_t plain_size;
    size_t rx_at, rx_size;
    const svc_identity_t *identity; /* for mutual TLS, NULL otherwise */
    char host[SVC_HOST_MAX + 1];
    uint8_t rx[1024];
    uint8_t out[TLS_SEND];
    /* Used by the HTTP client on this connection. */
    size_t head_at, head_size;
    uint8_t head[SVC_HEAD_MAX];
    char url[SVC_URL_MAX + 1], location[SVC_URL_MAX + 1];
    tls_client_t tls;
} svc_conn_t;

/* From the room (room.c). On a fiber that holds no connection yet, waits
 * in line while every connection is in use. NULL when none came in time,
 * the fiber was cancelled, or outside a fiber with none free. */
svc_conn_t *svc_conn_take(void);
void svc_conn_give(svc_conn_t *c);
/* Connect, then run the TLS handshake if tls. 0 or an SVC_ error. */
int svc_conn_open(svc_conn_t *c, const char *host, uint16_t port, bool tls);
/* Start TLS on an open plain connection with nothing buffered. */
int svc_conn_secure(svc_conn_t *c);
/* Bytes read, 0 at a clean end, or an SVC_ error. Waits for at least one byte.
 * A TLS stream ends cleanly only with close_notify. */
int svc_conn_read(svc_conn_t *c, void *data, size_t size);
int svc_conn_write(svc_conn_t *c, const void *data, size_t size);
/* Whether svc_conn_read would start without waiting for the network:
 * plaintext or received bytes are buffered, TCP has data or its end, or
 * the connection failed. A TLS record may still need more bytes. For a
 * reader that also waits for other things, such as the stream player. */
bool svc_conn_ready(const svc_conn_t *c);
/* Sends close_notify under TLS, closes TCP and clears secrets. */
void svc_conn_close(svc_conn_t *c);

/* HTTP/1.1 client from RFC 9110 and RFC 9112. One request per
 * connection with Connection: close. */
typedef struct {
    bool post;                     /* the body goes along, also an empty one */
    const char *method;            /* when it is not GET, or POST with a body */
    const char *url;               /* https:// or http:// */
    const char *const *fields;     /* extra "Name: value" lines, NULL ended */
    const char *lines;             /* more, each ended by CR LF and checked (rules.h), or NULL */
    char *type;                    /* gets the answer's media type, SVC_TYPE bytes, or NULL */
    char *cookies;                 /* gets each Set-Cookie value and an LF, then one more LF, or NULL */
    size_t cookies_room;           /* at least 1. A value that does not fit is left out. */
    const void *body;
    size_t body_size;
    uint32_t timeout;              /* longest single wait, ms */
    uint32_t deadline;             /* absolute ms when limited */
    bool limited;
    bool (*stop)(void);
    const svc_identity_t *identity; /* mutual TLS, NULL for the built-in roots */
    const char *agent;             /* User-Agent, "SumiOS" when NULL */
    bool gzip;                     /* the body may come as gzip, and is passed on that way */
} svc_request_t;

typedef struct {
    svc_conn_t *conn;
    svc_request_t request;
    int status;
    int64_t length;                /* Content-Length, -1 when absent */
    size_t cookies_size;           /* with the last LF, 0 without request.cookies */
    bool chunked, complete, until_close;
    uint64_t left;                 /* bytes left in this chunk or body */
    unsigned chunk_state;
    const char *location;          /* in the connection, valid until close */
} svc_http_t;

/* Send the request and read the final response's head. 0 or an SVC_ error.
 * On success the status, length and location are set. */
int svc_http_open(svc_http_t *h, const svc_request_t *request);
/* Repeat the request at the response's Location. Only https:// targets,
 * or http:// when the first request was plain. A 303 becomes a GET. */
int svc_http_redirect(svc_http_t *h);
/* The same in two steps, to look at the target in between: the first puts
 * the whole URL into location, next to the last one in conn->url. The
 * request's fields can change before the second. */
int svc_http_target(svc_http_t *h);
int svc_http_follow(svc_http_t *h);
/* Body bytes, 0 after the whole body, or an SVC_ error. */
int svc_http_read(svc_http_t *h, void *data, size_t size);
void svc_http_close(svc_http_t *h);
