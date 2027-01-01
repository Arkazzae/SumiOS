/* An HTTP/1.1 client for one request per connection, written from
 * RFC 9110 (semantics) and RFC 9112 (message syntax). It sends
 * Connection: close, so a body ends at its length, at the last chunk or
 * when the server closes. Under TLS only close_notify ends a body that
 * has neither length nor chunks. */
#include <string.h>
#include "svc.h"
#include "../vault.h"

enum {
    LINE_MAX = 256,         /* chunk size line or one trailer field */
    CHUNK_SIZE, CHUNK_DATA, CHUNK_END, CHUNK_TRAILER,
};

static bool prefix(const char *s, const char *p)
{
    while (*p)
        if (svc_lower(*s++) != *p++)
            return false;
    return true;
}

static bool host_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '.';
}

/* A bounded writer for the request head. */
typedef struct {
    char *p;
    size_t at, cap;
    bool full;
} text_t;

static void add(text_t *t, const char *s, size_t n)
{
    if (t->full || n > t->cap - t->at) {
        t->full = true;
        return;
    }
    memcpy(t->p + t->at, s, n);
    t->at += n;
}

static void put(text_t *t, const char *s)
{
    add(t, s, strlen(s));
}

static void put_number(text_t *t, uint64_t v)
{
    char digits[24];
    size_t n = sizeof digits;
    do
        digits[--n] = (char)('0' + v % 10);
    while ((v /= 10));
    add(t, digits + n, sizeof digits - n);
}

/* Field values must not smuggle a line break or other controls. */
static bool clean(const char *s)
{
    for (; *s; ++s)
        if (((unsigned char)*s < 32 && *s != '\t') || *s == 127)
            return false;
    return true;
}

static int send_head(svc_http_t *h, const char *host, uint16_t port, bool tls, const char *path)
{
    svc_conn_t *c = h->conn;
    const svc_request_t *r = &h->request;
    text_t t = {(char *)c->head, 0, sizeof c->head, false};
    put(&t, r->method ? r->method : r->post ? "POST" : "GET");
    put(&t, " ");
    size_t n = strcspn(path, "#");
    if (!n || *path == '?')
        put(&t, "/");
    for (size_t i = 0; i < n; ++i)
        if ((unsigned char)path[i] <= 32 || path[i] == 127)
            return SVC_REFUSED;
    add(&t, path, n);
    put(&t, " HTTP/1.1\r\nHost: ");
    put(&t, host);
    if (port != (tls ? 443 : 80)) {
        put(&t, ":");
        put_number(&t, port);
    }
    if (r->agent && !clean(r->agent))
        return SVC_REFUSED;
    const char *lines = r->lines ? r->lines : "";
    if (!rules_has(lines, "user-agent")) {
        put(&t, "\r\nUser-Agent: ");
        put(&t, r->agent ? r->agent : "SumiOS");
    }
    put(&t, "\r\nAccept-Encoding: ");
    put(&t, r->gzip ? "gzip" : "identity");
    put(&t, "\r\nConnection: close\r\n");
    for (const char *const *f = r->fields; f && *f; ++f) {
        if (!clean(*f) || !strchr(*f, ':'))
            return SVC_REFUSED;
        put(&t, *f);
        put(&t, "\r\n");
    }
    if (r->post) {
        put(&t, "Content-Length: ");
        put_number(&t, r->body_size);
        put(&t, "\r\n");
    }
    if (!*lines)
        put(&t, "\r\n");
    int e = t.full ? SVC_REFUSED : svc_conn_write(c, c->head, t.at);
    /* The caller's lines can be longer than the head has room for. */
    if (!e && *lines)
        e = svc_conn_write(c, lines, strlen(lines));
    if (!e && *lines)
        e = svc_conn_write(c, "\r\n", 2);
    if (!e && r->post && r->body_size)
        e = svc_conn_write(c, r->body, r->body_size);
    /* The head can carry an Authorization field. */
    vault_wipe(c->head, t.at);
    return e;
}

/* Field value without surrounding spaces and tabs. */
static void trim(const char **v, const char **end)
{
    while (*v < *end && (**v == ' ' || **v == '\t'))
        ++*v;
    while (*end > *v && ((*end)[-1] == ' ' || (*end)[-1] == '\t'))
        --*end;
}

static bool same(const char *a, const char *end, const char *word)
{
    size_t n = strlen(word);
    if ((size_t)(end - a) != n)
        return false;
    for (size_t i = 0; i < n; ++i)
        if (svc_lower(a[i]) != word[i])
            return false;
    return true;
}

static bool printable(const char *p, const char *end)
{
    for (; p < end; ++p)
        if (((unsigned char)*p < 32 && *p != '\t') || *p == 127)
            return false;
    return true;
}

/* `part`: the line goes on past `end`. */
static bool field(svc_http_t *h, const char *name, const char *colon, const char *v, const char *end,
                  bool part)
{
    svc_conn_t *c = h->conn;
    trim(&v, &end);
    if (!printable(v, end))
        return false;
    if (same(name, colon, "content-length")) {
        if (v == end || end - v > 18)
            return false;
        int64_t value = 0;
        for (const char *p = v; p < end; ++p) {
            if (*p < '0' || *p > '9')
                return false;
            value = value * 10 + (*p - '0');
        }
        /* Repeated fields must agree (RFC 9110 section 8.6). */
        if (h->length >= 0 && h->length != value)
            return false;
        h->length = value;
    } else if (same(name, colon, "transfer-encoding")) {
        /* Only chunked, which must come last and only once (RFC 9112 6.1).
         * We asked for identity, so no other coding is acceptable. */
        if (h->chunked || !same(v, end, "chunked"))
            return false;
        h->chunked = true;
    } else if (same(name, colon, "location")) {
        size_t n = (size_t)(end - v);
        if (n > SVC_URL_MAX)
            n = 0;
        memcpy(c->location, v, n);
        c->location[n] = 0;
    } else if (h->request.type && same(name, colon, "content-type")) {
        const char *cut = memchr(v, ';', (size_t)(end - v));
        if (cut)
            end = cut;
        trim(&v, &end);
        size_t n = end - v < SVC_TYPE ? (size_t)(end - v) : 0;
        for (size_t i = 0; i < n; ++i)
            h->request.type[i] = svc_lower(v[i]);
        h->request.type[n] = 0;
    } else if (h->request.cookies && same(name, colon, "set-cookie")) {
        /* All of it or nothing: half a cookie could be a wrong one. It goes before the last LF. */
        char *at = h->request.cookies + h->cookies_size - 1;
        size_t n = (size_t)(end - v);
        if (!part && n && n < h->request.cookies_room - h->cookies_size) {
            memcpy(at, v, n);
            at[n] = at[n + 1] = '\n';
            h->cookies_size += n + 1;
        }
    }
    return true;
}

static void forget_head(svc_http_t *h)
{
    h->status = 0;
    h->length = -1;
    h->chunked = false;
    h->conn->location[0] = 0;
    if (h->request.type)
        h->request.type[0] = 0;
    h->cookies_size = 0;
    if (h->request.cookies)
        h->request.cookies[h->cookies_size++] = '\n';
}

/* HTTP-version SP 3DIGIT SP [reason] (RFC 9112 section 4). */
static bool status_line(svc_http_t *h, const char *p, const char *end)
{
    if (end - p < 12 || memcmp(p, "HTTP/1.", 7) || (p[7] != '0' && p[7] != '1') || p[8] != ' ' ||
        (end - p > 12 && p[12] != ' '))
        return false;
    for (int i = 9; i < 12; ++i) {
        if (p[i] < '0' || p[i] > '9')
            return false;
        h->status = h->status * 10 + (p[i] - '0');
    }
    return h->status >= 100;
}

/* Read heads until a final one, skipping 1xx interim responses. A line at a time, as the heads of
 * big sites are longer than the buffer. They also hold single fields that are, such as a content
 * policy: of those the start goes to field(), which has no use for so long a value, and the rest
 * is only checked. Lines may end with LF alone (RFC 9112 2.2). */
static int read_head(svc_http_t *h)
{
    svc_conn_t *c = h->conn;
    size_t total = 0;
    bool first = true, rest = false;
    forget_head(h);
    c->head_at = c->head_size = 0;
    for (;;) {
        const char *p = (const char *)c->head + c->head_at;
        size_t n = c->head_size - c->head_at;
        const char *eol = memchr(p, '\n', n);
        /* A CR may belong to an LF that is still on its way. */
        size_t size = eol ? (size_t)(eol - p) : n - (n && p[n - 1] == '\r');
        if (!eol && (rest ? !size : n < sizeof c->head)) {
            memmove(c->head, p, n);
            c->head_at = 0;
            c->head_size = n;
            int got = svc_conn_read(c, c->head + n, sizeof c->head - n);
            if (got <= 0)
                return got ? got : SVC_FAILED;
            c->head_size += (size_t)got;
            continue;
        }
        const char *end = eol && eol > p && eol[-1] == '\r' ? eol - 1 : p + size;
        c->head_at += size + (eol != NULL);
        if ((total += size + 1) > SVC_HEADS_MAX)
            return SVC_FAILED;
        if (rest) {
            if (!printable(p, end))
                return SVC_FAILED;
        } else if (first) {
            if (!eol || !status_line(h, p, end) || !printable(p, end))
                return SVC_FAILED;
            first = false;
        } else if (end == p) {
            if (h->status == 101 || h->status > 999)
                return SVC_FAILED;
            if (h->status >= 200)
                return 0;
            forget_head(h);
            first = true;
        } else {
            /* No line folding and no space before the colon (RFC 9112 5.1, 5.2). */
            const char *colon = p;
            while (colon < end && svc_token_char(*colon))
                ++colon;
            if (colon == p || colon == end || *colon != ':' || !field(h, p, colon, colon + 1, end, !eol))
                return SVC_FAILED;
        }
        rest = !eol;
    }
}

static int attempt(svc_http_t *h)
{
    svc_conn_t *c = h->conn;
    const svc_request_t *r = &h->request;
    bool tls = false;
    uint16_t port = 0;
    const char *path = "";
    char host[SVC_HOST_MAX + 1] = "";
    svc_conn_close(c);
    if (!svc_url_split(c->url, &tls, host, &port, &path))
        return SVC_REFUSED;
    c->timeout = r->timeout;
    c->limited = r->limited;
    c->deadline = r->deadline;
    c->stop = r->stop;
    c->identity = r->identity;
    h->complete = h->until_close = false;
    h->chunk_state = 0;
    h->left = 0;
    h->location = c->location;
    int e = svc_conn_open(c, host, port, tls);
    if (!e)
        e = send_head(h, host, port, tls, path);
    if (!e)
        e = read_head(h);
    if (e)
        return e;
    /* Message body length (RFC 9112 section 6.3). */
    if (h->status < 200 || h->status == 204 || h->status == 304 ||
        (r->method && !strcmp(r->method, "HEAD"))) {
        h->complete = true;
    } else if (h->chunked) {
        h->chunk_state = CHUNK_SIZE;
    } else if (h->length >= 0) {
        h->left = (uint64_t)h->length;
        h->complete = !h->left;
    } else {
        h->until_close = true;
    }
    return 0;
}

int svc_http_open(svc_http_t *h, const svc_request_t *request)
{
    memset(h, 0, sizeof *h);
    h->request = *request;
    h->length = -1;
    if (!request->url || strlen(request->url) > SVC_URL_MAX)
        return SVC_REFUSED;
    h->conn = svc_conn_take();
    if (!h->conn)
        return SVC_NO_ROOM;
    strcpy(h->conn->url, request->url);
    return attempt(h);
}

/* Resolve the Location against the current URL (RFC 3986 section 5.2,
 * without dot segments). The scheme must stay the same. */
int svc_http_target(svc_http_t *h)
{
    svc_conn_t *c = h->conn;
    int s = h->status;
    /* A client certificate is never presented to another host. */
    if (!c || (s != 301 && s != 302 && s != 303 && s != 307 && s != 308) || !c->location[0] ||
        h->request.identity)
        return SVC_REFUSED;
    bool tls = prefix(c->url, "https://");
    const char *scheme = tls ? "https:" : "http:";
    size_t origin = strlen(scheme) + 2;
    while (host_char(c->url[origin]) || c->url[origin] == ':' ||
           (c->url[origin] >= '0' && c->url[origin] <= '9'))
        ++origin;
    const char *loc = c->location;
    text_t t = {(char *)c->head, 0, SVC_URL_MAX, false};
    if (prefix(loc, "https://") || prefix(loc, "http://")) {
        if (prefix(loc, "https://") != tls)
            return SVC_REFUSED;
        put(&t, loc);
    } else if (loc[0] == '/' && loc[1] == '/') {
        put(&t, scheme);
        put(&t, loc);
    } else if (loc[0] == '/') {
        add(&t, c->url, origin);
        put(&t, loc);
    } else if (strchr(loc, ':') && strcspn(loc, ":") < strcspn(loc, "/?#")) {
        return SVC_REFUSED;     /* another scheme */
    } else {
        size_t base = strcspn(c->url + origin, "?#") + origin;
        while (base > origin && c->url[base - 1] != '/')
            --base;
        add(&t, c->url, base);
        if (base == origin)
            put(&t, "/");
        put(&t, loc);
    }
    if (t.full)
        return SVC_REFUSED;
    memcpy(c->location, c->head, t.at);
    c->location[t.at] = 0;
    return 0;
}

int svc_http_follow(svc_http_t *h)
{
    svc_request_t *r = &h->request;
    int s = h->status;
    strcpy(h->conn->url, h->conn->location);
    /* A 303 always and a 301 or 302 after POST become GET (RFC 9110 15.4). */
    bool post = r->method ? !strcmp(r->method, "POST") : r->post;
    if (s == 303 || (post && (s == 301 || s == 302))) {
        if (r->method && strcmp(r->method, "HEAD"))
            r->method = NULL;
        r->post = false;
        r->body = NULL;
        r->body_size = 0;
    }
    return attempt(h);
}

int svc_http_redirect(svc_http_t *h)
{
    int e = svc_http_target(h);
    return e ? e : svc_http_follow(h);
}

/* Bytes from the read-ahead buffer, refilled from the connection. */
static int pull(svc_http_t *h, void *data, size_t size)
{
    svc_conn_t *c = h->conn;
    if (c->head_at == c->head_size) {
        int got = svc_conn_read(c, c->head, sizeof c->head);
        if (got <= 0)
            return got;
        c->head_at = 0;
        c->head_size = (size_t)got;
    }
    size_t n = c->head_size - c->head_at;
    if (n > size)
        n = size;
    memcpy(data, c->head + c->head_at, n);
    c->head_at += n;
    return (int)n;
}

/* One line without its end, at most LINE_MAX bytes. */
static int line(svc_http_t *h, char *out, size_t *size)
{
    size_t n = 0;
    for (;;) {
        char ch;
        int got = pull(h, &ch, 1);
        if (got <= 0)
            return got ? got : SVC_FAILED;
        if (ch == '\n')
            break;
        if (n == LINE_MAX)
            return SVC_FAILED;
        out[n++] = ch;
    }
    if (n && out[n - 1] == '\r')
        --n;
    for (size_t i = 0; i < n; ++i)
        if (out[i] == '\r' || out[i] == 0)
            return SVC_FAILED;
    *size = n;
    return 0;
}

static int hex(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    c = svc_lower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* chunk-size [ chunk-ext ] CRLF (RFC 9112 section 7.1). */
static int chunk_size(svc_http_t *h)
{
    char text[LINE_MAX];
    size_t n = 0;
    int e = line(h, text, &n);
    if (e)
        return e;
    uint64_t size = 0;
    size_t i = 0;
    for (; i < n && hex(text[i]) >= 0; ++i) {
        if (size >> 59)
            return SVC_FAILED;
        size = size << 4 | (uint64_t)hex(text[i]);
    }
    if (!i)
        return SVC_FAILED;
    while (i < n && (text[i] == ' ' || text[i] == '\t'))
        ++i;
    if (i < n && text[i] != ';')
        return SVC_FAILED;
    h->left = size;
    h->chunk_state = size ? CHUNK_DATA : CHUNK_TRAILER;
    return 0;
}

static int chunked(svc_http_t *h, void *data, size_t size)
{
    for (;;) {
        int e = 0;
        char text[LINE_MAX];
        size_t n = 0;
        switch (h->chunk_state) {
        case CHUNK_SIZE:
            e = chunk_size(h);
            break;
        case CHUNK_DATA: {
            if (size > h->left)
                size = (size_t)h->left;
            int got = pull(h, data, size);
            if (got <= 0)
                return got ? got : SVC_FAILED;
            h->left -= (uint64_t)got;
            if (!h->left)
                h->chunk_state = CHUNK_END;
            return got;
        }
        case CHUNK_END:
            /* The data must be followed by exactly CRLF. */
            e = line(h, text, &n);
            if (!e && n)
                e = SVC_FAILED;
            h->chunk_state = CHUNK_SIZE;
            break;
        case CHUNK_TRAILER:
            /* Trailer fields are read and dropped, up to an empty line. */
            e = line(h, text, &n);
            if (!e && !n) {
                h->complete = true;
                return 0;
            }
            if (!e && (h->left += n + 2) > SVC_HEAD_MAX)
                e = SVC_FAILED;
            break;
        default:
            return SVC_FAILED;
        }
        if (e)
            return e;
    }
}

int svc_http_read(svc_http_t *h, void *data, size_t size)
{
    if (!h->conn)
        return SVC_FAILED;
    if (h->complete || !size)
        return 0;
    if (size > INT32_MAX)
        size = INT32_MAX;
    if (h->chunked)
        return chunked(h, data, size);
    if (h->until_close) {
        int got = pull(h, data, size);
        if (!got)
            h->complete = true;
        return got;
    }
    if (size > h->left)
        size = (size_t)h->left;
    int got = pull(h, data, size);
    if (got <= 0)
        return got ? got : SVC_FAILED;      /* closed before Content-Length */
    h->left -= (uint64_t)got;
    h->complete = !h->left;
    return got;
}

void svc_http_close(svc_http_t *h)
{
    svc_conn_give(h->conn);
    h->conn = NULL;
}
