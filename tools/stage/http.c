#include "stage/internal.h"
#include "stage/stage.h"

#include <string.h>

#include "../../targets/s3/svc/rules.h" /* The device's own checks, so the refusals are the same. */

enum { COOKIE_ROOM = 2048 }; /* Of one answer. */

static struct {
    const char *section; /* NULL while the app declares nothing. */
    char account[RULES_ACCOUNT];
    bool refused; /* By the owner. */
    /* What the app asked last. */
    os_http_t sent;
    char method[8], url[SVC_URL_MAX + 1], lines[OS_REQUEST_MAX + 1], body[OS_REQUEST_MAX + 1];
    char auth[RULES_AUTH];
    bool pending;
    size_t stream, at;
    /* The answer for the next read. */
    char data[OS_RESPONSE_MAX + 1], cookies[COOKIE_ROOM];
    bool cookies_due;
    os_http_meta_t meta;
    int result;
    bool ready;
} http;

void stage_declares(const char *section, size_t size)
{
    stage_require(!section || size <= 1 || rules_section(section, size),
                  "a network section that tools/apps/network.py would not make");
    http.section = section && size > 1 ? section : NULL;
}

void stage_account(const char *values)
{
    size_t size = values ? strlen(values) : 0;
    stage_require(size < sizeof http.account, "an account has at most 2303 bytes");
    memcpy(http.account, values ? values : "", size + 1);
}

void stage_agrees(bool yes)
{
    http.refused = !yes;
}

void stage_http(int status, const char *type, const void *body, int length)
{
    stage_require(length <= OS_RESPONSE_MAX + 1 && (body || length <= 0) &&
                      strlen(type ? type : "") < sizeof http.meta.type,
                  "invalid HTTP fixture");
    http.meta = (os_http_meta_t){.status = (uint16_t)status};
    strcpy(http.meta.type, type ? type : "");
    if (length > 0)
        memcpy(http.data, body, (size_t)length);
    http.result = length;
    http.ready = true;
}

void stage_http_text(int status, const char *type, const char *body)
{
    stage_http(status, type, body, (int)strlen(body));
}

void stage_http_cookies(const char *lines)
{
    size_t n = strlen(lines);
    stage_require(n + 1 < sizeof http.cookies && (!n || lines[n - 1] == '\n'),
                  "cookies are lines that end with \\n, at most 2046 bytes");
    strcpy(http.cookies, lines);
}

const os_http_t *stage_http_sent(const char **auth)
{
    if (auth)
        *auth = http.auth;
    return http.sent.method ? &http.sent : NULL;
}

bool stage_http_busy(void)
{
    return http.pending;
}

void stage_http_drop(void)
{
    if (http.pending)
        http.ready = false;
    http.pending = false;
}

/* In the order of the device, targets/s3/svc/app_http.c. */
static int ask(const os_http_t *r)
{
    if (!http.section)
        return OS_DENIED;
    rules_sizes_t s;
    int e = rules_sizes(r, &s);
    if (e)
        return e;
    if (http.pending || stage_link_busy())
        return OS_IN_USE;
    if (stage_large())
        return OS_OFFLINE;
    size_t memory = (stage_app()->memory + 15) & ~(size_t)15;
    if (memory + rules_room(r, &s) > RULES_PAGE)
        return OS_TOO_LARGE;
    e = http.refused ? OS_DENIED : rules_request(http.section, http.account, r, &s);
    if (e)
        return e;
    strcpy(http.method, r->method);
    strcpy(http.url, r->url);
    strcpy(http.lines, r->headers ? r->headers : "");
    if (r->length)
        memcpy(http.body, r->body, r->length);
    http.body[r->length] = 0;
    http.auth[0] = 0;
    if (r->flags & OS_HTTP_ACCOUNT)
        rules_auth(http.section, http.account, http.auth, sizeof http.auth);
    http.sent = *r;
    http.sent.method = http.method;
    http.sent.url = http.url;
    http.sent.headers = http.lines;
    http.sent.body = http.body;
    http.stream = http.at = 0;
    http.cookies_due = false;
    http.pending = true;
    return OS_PENDING;
}

int os_http(const os_http_t *r)
{
    return r && r->flags & OS_HTTP_COOKIES ? OS_DENIED : ask(r);
}

int os_http_stream(const os_http_t *r, size_t max_bytes)
{
    if (!max_bytes || max_bytes > INT32_MAX)
        return OS_TOO_LARGE;
    int result = ask(r);
    if (result == OS_PENDING) {
        http.stream = max_bytes;
        http.cookies_due = r->flags & OS_HTTP_COOKIES;
    }
    return result;
}

/* The first piece, in the form that targets/s3/svc/http.c gives it. */
static int cookies(char *out, size_t capacity)
{
    size_t n = 0, size;
    size_t room = http.sent.limit < capacity ? http.sent.limit : capacity;
    for (const char *p = http.cookies; *p; p += size) {
        size = strcspn(p, "\n") + 1;
        if (n + size + 1 <= room) {
            memcpy(out + n, p, size);
            n += size;
        }
    }
    http.cookies[0] = 0;
    http.cookies_due = false;
    out[n++] = '\n';
    return (int)n;
}

int os_http_read(void *out, size_t capacity, os_http_meta_t *meta)
{
    if (!http.pending)
        return OS_FAILED_REQUEST;
    if (!http.ready && stage_link_waits())
        return OS_PENDING;
    int r = http.ready ? http.result : OS_OFFLINE;
    if (r > 0 && !strcmp(http.method, "HEAD"))
        r = 0;
    if (r >= 0 && http.cookies_due) {
        if (meta)
            *meta = http.meta;
        return cookies(out, capacity);
    }
    if (http.stream && r >= 0) {
        size_t n = (size_t)r - http.at;
        if (n > http.sent.limit)
            n = http.sent.limit;
        if ((size_t)r > http.stream || n > capacity || (n && !out))
            r = OS_TOO_LARGE;
        else if (n) {
            memcpy(out, http.data + http.at, n);
            http.at += n;
            if (meta)
                *meta = http.meta;
            return (int)n;
        } else
            r = 0;
    }
    http.pending = http.ready = false;
    if (r > 0 && ((size_t)r > http.sent.limit || !out || (size_t)r > capacity))
        return OS_TOO_LARGE;
    if (r > 0)
        memcpy(out, http.data, (size_t)r);
    if (r >= 0 && meta)
        *meta = http.meta;
    return r;
}

bool os_account(const char *field, char *out, size_t capacity)
{
    if (!out || !capacity)
        return false;
    out[0] = 0;
    size_t size;
    bool secret;
    int marks = http.section && field ? rules_field(http.section, field, strlen(field)) : -1;
    if (marks < 0 || marks & RULES_SECRET || http.refused)
        return false;
    const char *value = rules_value(http.account, field, strlen(field), &size, &secret);
    if (!value || secret || size >= capacity)
        return false;
    memcpy(out, value, size);
    out[size] = 0;
    return true;
}
