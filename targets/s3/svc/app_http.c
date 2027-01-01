/* os_http, os_http_read and os_account for the open app, on the job layer
 * (jobs.h), the HTTP client and the rules (rules.h).
 *
 * The package says which hosts, the owner agrees and types the account,
 * and both are checked before the first byte leaves. access_word says which
 * app needs no agreement. The hosts and the auth header come from one
 * reading of the account file, so a value saved meanwhile never goes to the
 * host of the one before.
 *
 * Memory: one lease holds the request and then its answer. Until the last
 * head has come the answer's part holds the account file and the auth
 * header. Both are cleared before the body is read into their place. */
#include <string.h>
#include "access.h"
#include "direct.h"
#include "jobs.h"
#include "svc.h"
#include "../app_account.h"
#include "../vault.h"
#include "sumios/http.h"
#include "system/services.h"

enum { REQUEST_TIME = 60000, REDIRECTS = 3 };

/* From app_host.c. */
const char *app_network(size_t *room, bool *official);

typedef struct {
    job_t job;
    const char *section;
    char method[7];
    bool account, cookies, gzip;
    size_t length, limit, stream;
    os_http_meta_t meta;
    char *lines, *body, *area; /* in data, after the URL */
    char data[];
} request_t;
_Static_assert(sizeof(request_t) <= RULES_JOB, "the job outgrew what rules_room counts");

static const char *declared(size_t *size, bool *official)
{
    size_t room = 0;
    const char *section = app_network(&room, official);
    *size = section ? rules_section(section, room) : 0;
    return *size ? section : NULL;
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
        /* Sites look for the first word, which every browser sends. The rest says who it is. */
        .agent = rules_web(q->section) ? "Mozilla/5.0 (compatible; SumiBrowser; SumiOS)" : NULL,
        .gzip = q->gzip,
        /* Web access has no account, so the answer's part is free during the head. */
        .cookies = q->cookies ? q->area : NULL,
        .cookies_room = q->limit,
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
        /* The browser must know the new document URL for relative links.
         * Give it the checked absolute Location and let it request that page. */
        if (rules_web(q->section))
            break;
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
    size_t left = q->stream ? q->stream : q->limit;
    if (!h->complete && h->length > (int64_t)left)
        return OS_TOO_LARGE;
    size_t at = 0;
    for (;;) {
        /* One byte more than wanted tells a longer body from its end. */
        char more;
        size_t room = q->limit - at;
        if (room > left)
            room = left;
        int got = svc_http_read(h, room ? q->area + at : &more, room ? room : 1);
        if (got < 0)
            return OS_FAILED_REQUEST;
        if (!got && !q->stream)
            return (int)at;
        if (got && !room)
            return OS_TOO_LARGE;
        at += (size_t)got;
        left -= (size_t)got;
        if (q->stream && at && (!got || at == q->limit)) {
            if (!svc_job_part(&q->job, (int)at))
                return OS_FAILED_REQUEST;
            at = 0;
        }
        if (!got)
            return 0;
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
    if (!r && q->cookies) {
        vault_wipe(q->data, (size_t)(q->area - q->data));
        if (!svc_job_part(job, (int)h.cookies_size))
            r = OS_FAILED_REQUEST;
    }
    vault_wipe(q->data, (size_t)(q->area - q->data) + RULES_AREA);
    if (!r && moved(h.status) && rules_web(q->section)) {
        size_t n = strlen(h.location);
        if (!n || n > q->limit || (q->stream && n > q->stream))
            r = OS_TOO_LARGE;
        else {
            memcpy(q->area, h.location, n);
            r = q->stream ? (svc_job_part(job, (int)n) ? 0 : OS_FAILED_REQUEST) : (int)n;
        }
    } else if (!r)
        r = body(q, &h);
    svc_http_close(&h);
    return r;
}

static int begin(const os_http_t *r, size_t stream)
{
    size_t size;
    bool official;
    const char *id = app_caller(), *section = id ? declared(&size, &official) : NULL;
    if (!section)
        return OS_DENIED;
    access_word_t word = access_word(id, section, official);
    if (word == ACCESS_TAKEN)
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
    char digest[RULES_DIGEST + 1];
    int n = 0;
    q->area[0] = 0;
    if (word == ACCESS_ORDINARY) {
        n = access_load(id, q->area, RULES_ACCOUNT);
        access_digest(section, size, digest);
    }
    if (n == -2)
        e = OS_FAILED_REQUEST;
    else if (word == ACCESS_ORDINARY && (n < 0 || !rules_agreed(q->area, digest)))
        e = OS_DENIED;
    else
        e = rules_request(section, q->area, r, &s);
    if (!e && r->flags & OS_HTTP_COOKIES && !stream)
        e = OS_DENIED; /* They are a piece of their own. */
    if (e) {
        svc_job_finish();
        if (e == OS_UNCONFIGURED)
            s3_app_account(S3_APP_ACCOUNT_MISSING);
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
    q->stream = stream;
    q->account = r->flags & OS_HTTP_ACCOUNT;
    q->cookies = r->flags & OS_HTTP_COOKIES;
    q->gzip = r->flags & OS_HTTP_GZIP;
    return OS_PENDING;
}

int os_http(const os_http_t *r)
{
    return begin(r, 0);
}

int os_http_stream(const os_http_t *r, size_t max_bytes)
{
    return max_bytes && max_bytes <= INT32_MAX ? begin(r, max_bytes) : OS_TOO_LARGE;
}

int os_http_read(void *out, size_t capacity, os_http_meta_t *meta)
{
    if (!app_caller())
        return OS_DENIED;
    job_t *job;
    int r = svc_job_read(fetch, out, capacity, &job);
    if (r >= 0 && meta)
        *meta = ((request_t *)job)->meta;
    if (job && r >= 0) {
        const request_t *q = (const request_t *)job;
        if (q->stream && r > 0)
            return r;
        s3_app_account(q->account && q->meta.status == 401 ? S3_APP_ACCOUNT_REFUSED : S3_APP_ACCOUNT_FINE);
    }
    if (job)
        svc_job_finish();
    return r;
}

bool os_account(const char *field, char *out, size_t capacity)
{
    if (!out || !capacity)
        return false;
    out[0] = 0;
    /* An app with a field never connects without the word in the file. */
    size_t size;
    bool official;
    const char *id = app_caller(), *section = id && field ? declared(&size, &official) : NULL;
    int marks = section ? rules_field(section, field, strlen(field)) : -1;
    if (marks < 0 || marks & RULES_SECRET)
        return false;
    char digest[RULES_DIGEST + 1];
    access_digest(section, size, digest);
    return access_field(id, digest, field, out, capacity);
}
