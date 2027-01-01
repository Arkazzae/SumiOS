/* One HTTPS request at a time, under the permission declared in app.json. For a list of hosts, the
 * system can add the account's credentials. The app never sees a secret.
 * With "network": {"web": true} the owner must consent even for official apps. Only GET and
 * HEAD to HTTPS domains are allowed, with no body, custom headers or OS_HTTP_ACCOUNT. For 301, 302, 303,
 * 307 and 308 the body is the validated absolute Location. Finish or cancel the stream before
 * requesting it and limit redirects in the app.
 *
 * {"web": true, "send": true} asks the owner for one thing more: to send forms and cookies. It adds
 * POST with a body of the type application/x-www-form-urlencoded, the lines Cookie, Content-Type
 * and Origin, and the flag OS_HTTP_COOKIES.
 *
 * Without permission os_http gives OS_DENIED. The errors are those of sumios/connect.h, and so is
 * os_cancel, which drops this request as well. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sumios/connect.h"

/* OS_HTTP_ACCOUNT: add the header of `auth` in app.json. The URL's host must be one of those that it
 * names. OS_HTTP_COOKIES: os_http_stream gives the cookies of the answer as a piece of its own, the
 * first. It has the value of every Set-Cookie line that fits in `limit`, each ended by \n, and then
 * an empty line, so it is never empty itself. Needs "send". OS_HTTP_GZIP: the server may compress the
 * body, which makes a web page about five times smaller. You get the body as it was sent. A
 * compressed one starts with the bytes 1f 8b. */
enum { OS_HTTP_ACCOUNT = 1, OS_HTTP_COOKIES = 2, OS_HTTP_GZIP = 4 };

typedef struct {
    const char *method;  /* GET, HEAD, POST, PUT, PATCH or DELETE. */
    const char *url;     /* https://host[:port]/path?query, at most 512 bytes, within the permission. */
    const char *headers; /* More lines, each "Name: value\r\n", or NULL. */
    const void *body;    /* Any bytes. None with GET and HEAD. */
    size_t length;       /* Of the body. With the URL and the headers at most OS_REQUEST_MAX. */
    size_t limit;        /* The longest body to accept, 1 to OS_RESPONSE_MAX. */
    uint32_t flags;      /* 0, or any of the flags above together. */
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
