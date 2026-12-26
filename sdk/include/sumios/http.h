/* One HTTPS request at a time, to the hosts the app declares under `network` in its app.json. The
 * system makes the request and adds the account's credentials. The app never sees a secret.
 *
 * Native build only: the release system gives OS_DENIED. The owner first agrees to the hosts, and
 * until then os_http gives OS_DENIED too. The errors are those of sumios/connect.h, and so is
 * os_cancel, which drops this request as well. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sumios/connect.h"

/* Add the header of `auth` in app.json. The URL's host must be one of those that it names. */
enum { OS_HTTP_ACCOUNT = 1 };

typedef struct {
    const char *method;  /* GET, HEAD, POST, PUT, PATCH or DELETE. */
    const char *url;     /* https://host[:port]/path?query, at most 512 bytes, the host declared. */
    const char *headers; /* More lines, each "Name: value\r\n", or NULL. */
    const void *body;    /* Any bytes. None with GET and HEAD. */
    size_t length;       /* Of the body. With the URL and the headers at most OS_REQUEST_MAX. */
    size_t limit;        /* The longest body to accept, 1 to OS_RESPONSE_MAX. */
    uint32_t flags;      /* 0 or OS_HTTP_ACCOUNT. */
} os_http_t;

typedef struct {
    uint16_t status; /* 200, 404 and so on. */
    char type[64];   /* Of the content, such as "application/json", in lower case. May be empty. */
} os_http_meta_t;

/* Everything is copied. OS_PENDING, or an error, and then nothing was sent. Shares the app's one
 * job with os_request. Gives up after 60 s and never tries again by itself. */
int os_http(const os_http_t *request);
/* OS_PENDING, an error, or the number of bytes copied, without a terminator. Reading a result
 * consumes it. A status such as 404 is a result. `meta` may be NULL and is filled with a result. */
int os_http_read(void *out, size_t capacity, os_http_meta_t *meta);
/* As os_http, but limit bounds ONE piece. os_http_read gives successive
 * pieces, OS_PENDING between them, then zero at the end or an error. Only
 * publish a file after zero. max_bytes bounds the whole response. */
int os_http_stream(const os_http_t *request, size_t max_bytes);

/* A field of the app's account as text. False when it is empty, unknown or a secret, before the
 * owner has agreed, or when it does not fit. `out` is then "". Reads the card, so not in draw(). */
bool os_account(const char *field, char *out, size_t capacity);
