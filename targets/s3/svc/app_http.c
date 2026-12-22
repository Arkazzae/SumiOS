/* os_http, os_http_read and os_account for the open app, on the job layer
 * (jobs.h), the HTTP client and the rules (rules.h).
 *
 * The package says which hosts, the owner agrees and types the account,
 * and both are checked before the first byte leaves. The hosts and the
 * auth header come from one reading of the account file, so a value saved
 * meanwhile never goes to the host of the one before.
 *
 * Memory: one lease holds the request and then its answer. Until the last
 * head has come the answer's part holds the account file and the auth
 * header. Both are cleared before the body is read into their place. */
#include <string.h>
#include "access.h"
#include "direct.h"
#include "jobs.h"
#include "svc.h"
#include "../boot/loader/sha256.h"
#include "../vault.h"
#include "sumios/http.h"
#include "system/services.h"

enum { REQUEST_TIME = 60000, REDIRECTS = 3 };

/* From app_host.c. */
const char *app_network(size_t *room);

typedef struct {
    job_t job;
    const char *section;
    char method[7];
    bool account;
    size_t length, limit;
    os_http_meta_t meta;
    char *lines, *body, *area; /* in data, after the URL */
    char data[];
} request_t;
_Static_assert(sizeof(request_t) <= RULES_JOB, "the job outgrew what rules_room counts");

static const char *declared(size_t *size)
{
    size_t room = 0;
    const char *section = app_network(&room);
    *size = section ? rules_section(section, room) : 0;
    return *size ? section : NULL;
}

static void digest_of(const char *section, size_t size, char text[RULES_DIGEST + 1])
{
    s3_sha256_t hash;
    uint8_t bytes[32];
    s3_sha256_begin(&hash);
    s3_sha256_add(&hash, (const uint8_t *)section, size);
    s3_sha256_end(&hash, bytes);
    for (unsigned i = 0; i < sizeof bytes; ++i) {
        text[2 * i] = "0123456789abcdef"[bytes[i] >> 4];
        text[2 * i + 1] = "0123456789abcdef"[bytes[i] & 15];
    }
    text[RULES_DIGEST] = 0;
}

static bool moved(int status)
{
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

/* Up to the head of the last answer. */
static int ask(request_t *q, svc_http_t *h)
{
    const char *account = q->area;
    char *auth = q->area + RULES_ACCOUNT;
    const char *fields[2] = {NULL, NULL};
    if (q->account) {
        int n = rules_auth(q->section, account, auth, RULES_AUTH);
        if (n < 0)
            return OS_UNCONFIGURED;
        if (n)
            fields[0] = auth;
    }
    svc_request_t rq = {
        .post = q->length || q->method[0] == 'P', /* POST, PUT and PATCH */
        .method = q->method,
        .url = q->data,
        .fields = fields,
        .lines = q->lines,
        .type = q->meta.type,
        .body = q->body,
        .body_size = q->length,
        .timeout = REQUEST_TIME,
        .limited = true,
        .deadline = svc_job_deadline(),
    };
    int e = svc_http_open(h, &rq);
    for (unsigned hops = 0; !e && moved(h->status); ++hops) {
        if (hops == REDIRECTS || svc_http_target(h))
            return OS_DENIED;
        int where = rules_redirect(q->section, account, h->conn->url, h->location);
        if (where == RULES_NO)
            return OS_DENIED;
        if (where != RULES_AUTH_HOST) {
            /* Gone for the rest of the chain, wherever that leads. */
            h->request.fields = NULL;
            vault_wipe(auth, RULES_AUTH);
        }
        e = svc_http_follow(h);
    }
    return e ? OS_FAILED_REQUEST : 0;
}

static int body(request_t *q, svc_http_t *h)
{
    if (!h->complete && h->length > (int64_t)q->limit)
        return OS_TOO_LARGE;
    for (size_t at = 0;;) {
        /* One byte more than wanted tells a longer body from its end. */
        char more;
        bool full = at == q->limit;
        int got = svc_http_read(h, full ? &more : q->area + at, full ? 1 : q->limit - at);
        if (got < 0)
            return OS_FAILED_REQUEST;
        if (!got)
            return (int)at;
        if (full)
            return OS_TOO_LARGE;
        at += (size_t)got;
    }
}

static int fetch(job_t *job)
{
    request_t *q = (request_t *)job;
    svc_http_t h = {0};
    int r = network_ready();
    if (!r)
        r = ask(q, &h);
    q->meta.status = (uint16_t)h.status;
    /* The request with the account and the header, before any of the body. */
    vault_wipe(q->data, (size_t)(q->area - q->data) + RULES_AREA);
    if (!r)
        r = body(q, &h);
    svc_http_close(&h);
    return r;
}

int os_http(const os_http_t *r)
{
    size_t size;
    const char *id = app_caller(), *section = id ? declared(&size) : NULL;
    if (!section)
        return OS_DENIED;
    rules_sizes_t s;
    int e = rules_sizes(r, &s);
    if (e)
        return e;
    size_t area = r->limit > RULES_AREA ? r->limit : RULES_AREA;
    job_t *job;
    e = svc_job_start(fetch, sizeof(request_t) + s.url + 1 + s.lines + 1 + r->length + area,
                      REQUEST_TIME, &job);
    if (e)
        return e;
    request_t *q = (request_t *)job;
    q->lines = q->data + s.url + 1;
    q->body = q->lines + s.lines + 1;
    q->area = q->body + r->length;
    job->answer = q->area;
    int n = access_load(id, q->area, RULES_ACCOUNT);
    char digest[RULES_DIGEST + 1];
    digest_of(section, size, digest);
    if (n == -2)
        e = OS_FAILED_REQUEST;
    else if (n < 0 || !rules_agreed(q->area, digest))
        e = OS_DENIED;
    else
        e = rules_request(section, q->area, r, &s);
    if (e) {
        svc_job_finish();
        return e;
    }
    q->section = section;
    strcpy(q->method, r->method);
    memcpy(q->data, r->url, s.url);
    if (s.lines)
        memcpy(q->lines, r->headers, s.lines);
    if (r->length)
        memcpy(q->body, r->body, r->length);
    q->length = r->length;
    q->limit = r->limit;
    q->account = r->flags & OS_HTTP_ACCOUNT;
    return OS_PENDING;
}

int os_http_read(void *out, size_t capacity, os_http_meta_t *meta)
{
    if (!app_caller())
        return OS_DENIED;
    job_t *job;
    int r = svc_job_read(fetch, out, capacity, &job);
    if (r >= 0 && meta)
        *meta = ((request_t *)job)->meta;
    if (job)
        svc_job_finish();
    return r;
}

bool os_account(const char *field, char *out, size_t capacity)
{
    if (!out || !capacity)
        return false;
    out[0] = 0;
    size_t size;
    const char *id = app_caller(), *section = id && field ? declared(&size) : NULL;
    int marks = section ? rules_field(section, field, strlen(field)) : -1;
    if (marks < 0 || marks & RULES_SECRET)
        return false;
    char digest[RULES_DIGEST + 1];
    digest_of(section, size, digest);
    return access_field(id, digest, field, out, capacity);
}

bool access_agree(const char *id, const char *section, size_t room, char *work)
{
    size_t size = section ? rules_section(section, room) : 0;
    if (!size)
        return false;
    char digest[RULES_DIGEST + 1];
    digest_of(section, size, digest);
    enum { LINE = 7 + RULES_DIGEST + 1 };
    int n = access_load(id, work, RULES_ACCOUNT);
    if (n == -2)
        return false;
    size_t old = 0, rest = 0;
    if (n > 0) {
        /* The last word goes, the values stay. */
        old = strncmp(work, "agreed ", 7) ? 0 : strcspn(work, "\n") + 1;
        if (old > (size_t)n)
            old = (size_t)n;
        rest = (size_t)n - old;
    } else {
        work[0] = 0;
    }
    if (LINE + rest >= RULES_ACCOUNT) {
        vault_wipe(work, RULES_ACCOUNT);
        return false;
    }
    memmove(work + LINE, work + old, rest + 1);
    memcpy(work, "agreed ", 7);
    memcpy(work + 7, digest, RULES_DIGEST);
    work[LINE - 1] = '\n';
    bool ok = access_store(id, work);
    vault_wipe(work, RULES_ACCOUNT);
    return ok;
}

bool access_remove(const char *id)
{
    return access_store(id, "");
}
