/* Blocking network calls for services that run on fibers. A call parks
 * its fiber while it waits for the network and returns when the data is
 * there, the wait times out or the fiber is cancelled. Outside a fiber
 * every wait fails at once. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../tls/client.h"

#ifndef SVC_CONNECTIONS
#define SVC_CONNECTIONS 2
#endif

enum {
    SVC_FAILED = -1,     /* network or protocol error */
    SVC_TIMEOUT = -2,
    SVC_NO_ROOM = -3,    /* every connection is in use */
    SVC_REFUSED = -4,    /* a URL, scheme or redirect this client will not follow */
    SVC_STOPPED = -5,    /* the fiber was cancelled or the caller gave up */
    SVC_HEAD_MAX = 2048, /* status line and header fields of one response */
    SVC_HOST_MAX = 253,
    SVC_URL_MAX = 512,
};

/* Platform hooks. svc_random must come from a strong source. svc_utc is
 * seconds since 1970 for certificate dates, 0 while the clock is unset. */
void svc_random(void *out, size_t size);
int64_t svc_utc(void);
/* The single place that decides which certificates a host may present.
 * Fills issuers, count and now. The name is already set. */
bool svc_trust(tls_peer_t *peer);
/* Pin the issuing certificates trusted for every host. NULL clears. */
void svc_trust_pins(const uint8_t (*pins)[32], size_t count);

/* One TCP connection, optionally under TLS. */
typedef struct channel {
    int tcp;
    bool used, secure, ended;
    uint32_t timeout;           /* longest single wait, ms */
    uint32_t deadline;          /* absolute, when limited */
    bool limited;
    bool (*stop)(void);         /* polled before each wait */
    const uint8_t *plain;       /* decrypted bytes not yet returned */
    size_t plain_size;
    size_t rx_at, rx_size;
    char host[SVC_HOST_MAX + 1];
    uint8_t rx[1024];
    uint8_t out[TLS_SEND];
    /* Used by the HTTP client on this connection. */
    size_t head_at, head_size;
    uint8_t head[SVC_HEAD_MAX];
    char url[SVC_URL_MAX + 1], location[SVC_URL_MAX + 1];
    tls_client_t tls;
} svc_conn_t;

/* NULL when every connection is in use. */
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
/* Sends close_notify under TLS, closes TCP and clears secrets. */
void svc_conn_close(svc_conn_t *c);

/* HTTP/1.1 client from RFC 9110 and RFC 9112. One request per
 * connection with Connection: close. */
typedef struct {
    bool post;
    const char *url;               /* https:// or http:// */
    const char *const *fields;     /* extra "Name: value" lines, NULL ended */
    const void *body;
    size_t body_size;
    uint32_t timeout;              /* longest single wait, ms */
    uint32_t deadline;             /* absolute ms when limited */
    bool limited;
    bool (*stop)(void);
} svc_request_t;

typedef struct {
    svc_conn_t *conn;
    svc_request_t request;
    int status;
    int64_t length;                /* Content-Length, -1 when absent */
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
/* Body bytes, 0 after the whole body, or an SVC_ error. */
int svc_http_read(svc_http_t *h, void *data, size_t size);
void svc_http_close(svc_http_t *h);

/* Shared by the parser tests. */
bool svc_url_split(const char *url, bool *tls, char *host, uint16_t *port, const char **path);
