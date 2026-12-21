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

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static bool prefix(const char *s, const char *p)
{
    while (*p)
        if (lower(*s++) != *p++)
            return false;
    return true;
}

static bool host_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '.';
}

/* RFC 3986 authority without user information or IP literals. */
bool svc_url_split(const char *url, bool *tls, char *host, uint16_t *port, const char **path)
{
    if (prefix(url, "https://")) {
        *tls = true;
        *port = 443;
        url += 8;
    } else if (prefix(url, "http://")) {
        *tls = false;
        *port = 80;
        url += 7;
    } else {
        return false;
    }
    size_t n = 0;
    while (host_char(url[n]))
        ++n;
    if (!n || n > SVC_HOST_MAX || url[0] == '.' || url[n - 1] == '.')
        return false;
    for (size_t i = 0; i < n; ++i)
        host[i] = lower(url[i]);
    host[n] = 0;
    url += n;
    if (*url == ':') {
        uint32_t value = 0;
        size_t digits = 0;
        while (url[1 + digits] >= '0' && url[1 + digits] <= '9' && digits < 5)
            value = value * 10 + (uint32_t)(url[1 + digits++] - '0');
        if (!digits || !value || value > 65535)
            return false;
        *port = (uint16_t)value;
        url += 1 + digits;
    }
    if (*url && *url != '/' && *url != '?' && *url != '#')
        return false;
    *path = url;
    return true;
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
    put(&t, r->post ? "POST " : "GET ");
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
    put(&t, "\r\nUser-Agent: ");
    put(&t, r->agent ? r->agent : "SumiOS");
    put(&t, "\r\nAccept-Encoding: identity\r\nConnection: close\r\n");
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
    put(&t, "\r\n");
    if (t.full)
        return SVC_REFUSED;
    int e = svc_conn_write(c, c->head, t.at);
    if (!e && r->post && r->body_size)
        e = svc_conn_write(c, r->body, r->body_size);
    /* The head can carry an Authorization field. */
    vault_wipe(c->head, t.at);
    return e;
}

static bool token_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c && strchr("!#$%&'*+-.^_`|~", c));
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
        if (lower(a[i]) != word[i])
            return false;
    return true;
}

static bool field(svc_http_t *h, const char *name, const char *colon, const char *v, const char *end)
{
    svc_conn_t *c = h->conn;
    trim(&v, &end);
    for (const char *p = v; p < end; ++p)
        if (((unsigned char)*p < 32 && *p != '\t') || *p == 127)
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
    }
    return true;
}

/* Find the empty line that ends the head. Accepts LF alone (RFC 9112 2.2). */
static size_t head_end(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        if (p[i] != '\n')
            continue;
        if (i + 1 < n && p[i + 1] == '\n')
            return i + 2;
        if (i + 2 < n && p[i + 1] == '\r' && p[i + 2] == '\n')
            return i + 3;
    }
    return 0;
}

static int parse_head(svc_http_t *h, size_t size)
{
    svc_conn_t *c = h->conn;
    const char *p = (const char *)c->head, *stop = p + size;
    h->status = 0;
    h->length = -1;
    h->chunked = false;
    c->location[0] = 0;
    bool first = true;
    while (p < stop) {
        const char *eol = memchr(p, '\n', (size_t)(stop - p));
        if (!eol)
            return SVC_FAILED;
        const char *end = eol > p && eol[-1] == '\r' ? eol - 1 : eol;
        if (memchr(p, '\r', (size_t)(end - p)) || memchr(p, 0, (size_t)(end - p)))
            return SVC_FAILED;
        if (first) {
            /* HTTP-version SP 3DIGIT SP [reason] (RFC 9112 section 4). */
            if (end - p < 12 || memcmp(p, "HTTP/1.", 7) || (p[7] != '0' && p[7] != '1') ||
                p[8] != ' ' || (end - p > 12 && p[12] != ' '))
                return SVC_FAILED;
            for (int i = 9; i < 12; ++i) {
                if (p[i] < '0' || p[i] > '9')
                    return SVC_FAILED;
                h->status = h->status * 10 + (p[i] - '0');
            }
            if (h->status < 100)
                return SVC_FAILED;
            first = false;
        } else if (end == p) {
            break;
        } else {
            /* No line folding and no space before the colon (RFC 9112 5.1, 5.2). */
            const char *colon = p;
            while (colon < end && token_char(*colon))
                ++colon;
            if (colon == p || colon == end || *colon != ':' ||
                !field(h, p, colon, colon + 1, end))
                return SVC_FAILED;
        }
        p = eol + 1;
    }
    return first ? SVC_FAILED : 0;
}

/* Read heads until a final one, skipping 1xx interim responses. */
static int read_head(svc_http_t *h)
{
    svc_conn_t *c = h->conn;
    c->head_at = c->head_size = 0;
    for (;;) {
        size_t end = head_end(c->head, c->head_size);
        if (!end) {
            if (c->head_size == sizeof c->head)
                return SVC_FAILED;
            int got = svc_conn_read(c, c->head + c->head_size, sizeof c->head - c->head_size);
            if (got <= 0)
                return got ? got : SVC_FAILED;
            c->head_size += (size_t)got;
            continue;
        }
        int e = parse_head(h, end);
        if (e)
            return e;
        if (h->status == 101 || h->status > 999)
            return SVC_FAILED;
        if (h->status >= 200) {
            c->head_at = end;
            return 0;
        }
        memmove(c->head, c->head + end, c->head_size - end);
        c->head_size -= end;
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
    if (h->status < 200 || h->status == 204 || h->status == 304) {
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
int svc_http_redirect(svc_http_t *h)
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
    memcpy(c->url, c->head, t.at);
    c->url[t.at] = 0;
    /* A 303 always and a 301 or 302 after POST become GET (RFC 9110 15.4). */
    if (s == 303 || (h->request.post && (s == 301 || s == 302))) {
        h->request.post = false;
        h->request.body = NULL;
        h->request.body_size = 0;
    }
    return attempt(h);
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
    c = lower(c);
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
