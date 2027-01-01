/* What an app may ask of os_http, without any I/O: the `network` section of
 * its package, the account file's text, URLs, header lines and the auth
 * header. The device (app_http.c), the stage and the simulator check with
 * this one file, and the HTTP client (http.c) splits URLs with it.
 *
 * The section is what tools/apps/network.py packs from app.json: strings
 * that each end with a zero, and an empty one at the end. The first letter
 * says what a string is, and they come in this order:
 *
 *   f<name><marks>  a field of the account, marks from ? ! *
 *   h<host[:port]>  a host, or h{field} for one the owner sets
 *   H...            the same, and the auth header may go there
 *   a<Name>: <text> the auth header, with {field} and {user,password:basic}
 *
 * Web access is h* instead of all these, and h+ behind it for an app that
 * may also send.
 *
 * The account file is text, and part of it is secret:
 *
 *   agreed <SHA-256 of the section, 64 digits>
 *   <field>=<value>
 *   <field>*=<value>   saved as a secret
 *
 * A value saved as a secret stays one, whatever a later version of the app
 * declares. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sumios/http.h"

enum {
    SVC_HOST_MAX = 253,
    SVC_URL_MAX = 512,
    RULES_HOSTS = 8,
    RULES_FIELDS = 8,
    RULES_FIELD = 15,       /* letters of a field's name */
    RULES_VALUE = 256,      /* bytes of a field's value */
    RULES_ACCOUNT = 2304,   /* the account file with its end */
    RULES_AUTH_TEXT = 192,  /* name and template of the auth header */
    /* The longest section: fields with two marks, hosts with a port, the
     * auth header and the empty string at the end. */
    RULES_SECTION = RULES_FIELDS * (1 + RULES_FIELD + 2 + 1) + RULES_HOSTS * (1 + SVC_HOST_MAX + 6 + 1) +
                    1 + RULES_AUTH_TEXT + 1 + 1,
    RULES_AUTH = 896,       /* the auth header line with its end */
    RULES_DIGEST = 64,
    /* What a request needs of the page beside its own bytes: a worker's
     * stack, the job, and room for the account while it is sent. */
    RULES_PAGE = 65536,     /* the page with the app's own memory */
    RULES_STACK = 10240,
    RULES_JOB = 256,
    RULES_AREA = RULES_ACCOUNT + RULES_AUTH,
};

static inline char svc_lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}
/* A letter of an HTTP token, such as a header's name (RFC 9110 5.6.2). */
bool svc_token_char(char c);

/* RFC 3986 authority without user information or IPv6 literals. host has
 * room for SVC_HOST_MAX + 1 and comes in lower case. */
bool svc_url_split(const char *url, bool *tls, char *host, uint16_t *port, const char **path);

/* The whole section in at most `room` bytes, or 0 when a part breaks a
 * rule. Everything below takes a section that passed. */
size_t rules_section(const char *section, size_t room);

/* h* alone, or h* and h+. Always requires explicit consent. Never
 * accompanied by an account. */
bool rules_web(const char *section);
/* h* and h+: the app may also send forms and cookies. The word is part of
 * the section, so it is part of the digest that the owner agreed to: a yes
 * to reading is never a yes to this, and an app that says only h* keeps
 * its limits. */
bool rules_sends(const char *section);

/* Only hosts by name that get nothing of the owner's: no field, no host
 * that the owner sets and no auth header. */
bool rules_fixed(const char *section);

/* A host name, in any case, with an optional port, 443 without one. The
 * last label starts with a letter, so no IPv4 address passes. */
bool rules_host(const char *text, size_t size, size_t *name, uint16_t *port);

enum { RULES_OPTIONAL = 1, RULES_SWITCH = 2, RULES_SECRET = 4 };
/* The marks of a declared field, or -1. */
int rules_field(const char *section, const char *name, size_t size);

/* The value in one line of an account file if it is this field's. */
const char *rules_line(const char *line, size_t size, const char *name, size_t name_size,
                       size_t *value_size, bool *secret);
/* The same in the whole text. NULL when the field is missing or empty. */
const char *rules_value(const char *account, const char *name, size_t name_size, size_t *value_size,
                        bool *secret);
/* Whether a line, or the text, says that the owner agreed to a section
 * with this digest. */
bool rules_agreed_line(const char *line, size_t size, const char *digest);
bool rules_agreed(const char *account, const char *digest);

/* Where a URL may lead: nowhere, to a declared host, or to one that also
 * gets the auth header. */
enum { RULES_NO, RULES_HOST, RULES_AUTH_HOST };
int rules_url(const char *section, const char *account, const char *url);
/* The same for a redirect. The auth header goes on only to the same host
 * and port. The caller drops it for good at the first RULES_HOST, so a
 * chain that comes back does not get it again. */
int rules_redirect(const char *section, const char *account, const char *from, const char *to);

/* The auth header line without its end, and its length. 0 when all its
 * fields are empty, -1 when there is none or it does not fit. A NULL out
 * only measures. */
int rules_auth(const char *section, const char *account, char *out, size_t capacity);

/* A header line of this name, given in lower case, is among the lines. */
bool rules_has(const char *lines, const char *name);

typedef struct {
    size_t url, lines; /* without their ends */
} rules_sizes_t;
/* The first of what os_http refuses, before it asks for memory: missing
 * parts and too much of any. 0 or the error. */
int rules_sizes(const os_http_t *r, rules_sizes_t *sizes);
/* All of it, before it asks for the network, in an app whose owner has
 * agreed. 0 or the error. */
int rules_request(const char *section, const char *account, const os_http_t *r, rules_sizes_t *sizes);

/* Bytes of the page with which one request always fits, also while other
 * services run and its worker needs a stack from the page. */
static inline size_t rules_room(const os_http_t *r, const rules_sizes_t *s)
{
    size_t area = r->limit > RULES_AREA ? r->limit : RULES_AREA;
    return RULES_STACK + ((RULES_JOB + s->url + s->lines + 2 + r->length + area + 15) & ~(size_t)15);
}
