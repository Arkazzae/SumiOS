/* See rules.h. No I/O, no memory of its own and nothing but the C library's
 * string functions, so the device, the stage and the tests run one copy. */
#include <string.h>
#include "rules.h"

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
        host[i] = svc_lower(url[i]);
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

bool svc_token_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c && strchr("!#$%&'*+-.^_`|~", c));
}

/* The size bytes are the lower case word, in any case. */
static bool same(const char *s, size_t size, const char *word)
{
    if (strlen(word) != size)
        return false;
    for (size_t i = 0; i < size; ++i)
        if (svc_lower(s[i]) != word[i])
            return false;
    return true;
}

static bool visible(char c)
{
    return (unsigned char)c >= 32 && c != 127;
}

/* ---- The section ---- */

bool rules_host(const char *text, size_t size, size_t *name, uint16_t *port)
{
    size_t n = 0, label = 0;
    for (; n < size && host_char(text[n]); ++n) {
        if (text[n] != '.')
            continue;
        if (n == label || n - label > 63 || text[label] == '-' || text[n - 1] == '-')
            return false;
        label = n + 1;
    }
    if (n == label || n - label > 63 || n > SVC_HOST_MAX || text[n - 1] == '-')
        return false;
    char first = svc_lower(text[label]);
    if (first < 'a' || first > 'z')
        return false;
    *name = n;
    *port = 443;
    if (n == size)
        return true;
    size_t digits = size - n - 1;
    if (text[n] != ':' || !digits || digits > 5 || text[n + 1] == '0')
        return false;
    uint32_t value = 0;
    for (size_t i = n + 1; i < size; ++i) {
        if (text[i] < '0' || text[i] > '9')
            return false;
        value = value * 10 + (uint32_t)(text[i] - '0');
    }
    *port = (uint16_t)value;
    return value <= 65535;
}

static const char *next(const char *part)
{
    return part + strlen(part) + 1;
}

static size_t name_size(const char *s, size_t room)
{
    size_t n = 0;
    while (n < room && s[n] >= 'a' && s[n] <= 'z')
        ++n;
    return n;
}

int rules_field(const char *section, const char *name, size_t size)
{
    for (const char *p = section; size && *p == 'f'; p = next(p)) {
        size_t n = name_size(p + 1, RULES_FIELD + 1);
        if (n != size || memcmp(p + 1, name, n))
            continue;
        int marks = 0;
        for (const char *m = p + 1 + n; *m; ++m)
            marks |= *m == '?' ? RULES_OPTIONAL : *m == '!' ? RULES_SWITCH : RULES_SECRET;
        return marks;
    }
    return -1;
}

static bool good_field(const char *p)
{
    size_t n = name_size(p, RULES_FIELD + 1);
    if (!n || n > RULES_FIELD)
        return false;
    const char *m = p + n;
    bool secret = false;
    if (*m == '?')
        ++m;
    if (*m == '!')
        ++m;
    else if (*m == '*') {
        secret = true;
        ++m;
    }
    return !*m && (secret || !(same(p, n, "password") || same(p, n, "token")));
}

/* One {...} of a template, from its brace. The first name, and the second
 * of a Basic pair or NULL. Returns the byte after it, or NULL. */
static const char *slot(const char *p, const char **a, size_t *an, const char **b, size_t *bn)
{
    *a = ++p;
    *an = name_size(p, RULES_FIELD + 1);
    *b = NULL;
    *bn = 0;
    p += *an;
    if (*p == ',') {
        *b = ++p;
        *bn = name_size(p, RULES_FIELD + 1);
        p += *bn;
        if (!*bn || !prefix(p, ":basic"))
            return NULL;
        p += 6;
    }
    return *an && *p == '}' ? p + 1 : NULL;
}

/* Names that belong to the system or change how a message is framed. */
static bool reserved(const char *name, size_t size)
{
    static const char *const names[] = {
        "accept-encoding", "authorization", "connection", "content-length", "cookie",
        "expect", "host", "keep-alive", "te", "trailer", "transfer-encoding", "upgrade",
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i)
        if (same(name, size, names[i]))
            return true;
    return size >= 6 && prefix(name, "proxy-");
}

static size_t token_size(const char *s)
{
    size_t n = 0;
    while (svc_token_char(s[n]))
        ++n;
    return n;
}

static bool good_auth(const char *section, const char *p)
{
    size_t n = token_size(p);
    if (!n || strlen(p) > RULES_AUTH_TEXT || (reserved(p, n) && !same(p, n, "authorization")) ||
        p[n] != ':' || p[n + 1] != ' ')
        return false;
    bool any = false;
    for (p += n + 2; *p;) {
        if (*p == '{') {
            const char *a, *b;
            size_t an, bn;
            p = slot(p, &a, &an, &b, &bn);
            if (!p || rules_field(section, a, an) < 0 || (b && rules_field(section, b, bn) < 0))
                return false;
            any = true;
        } else if (*p == '}' || !visible(*p) || (unsigned char)*p > 126) {
            return false;
        } else {
            ++p;
        }
    }
    return any;
}

static bool good_host(const char *section, const char *p)
{
    size_t size = strlen(p), n;
    uint16_t port;
    if (*p != '{')
        return rules_host(p, size, &n, &port);
    n = name_size(p + 1, RULES_FIELD + 1);
    int marks = rules_field(section, p + 1, n);
    return n + 2 == size && p[size - 1] == '}' && marks >= 0 &&
           !(marks & (RULES_SECRET | RULES_SWITCH));
}

size_t rules_section(const char *section, size_t room)
{
    /* First the end, so that every string below has one. */
    size_t size = 0;
    for (;;) {
        const char *end = size < room ? memchr(section + size, 0, room - size) : NULL;
        if (!end)
            return 0;
        size_t at = size;
        size = (size_t)(end - section) + 1;
        if (end == section + at)
            break;
    }
    if (rules_web(section))
        return size == (rules_sends(section) ? 7 : 4) ? size : 0;
    const char *p = section;
    unsigned fields = 0, hosts = 0, allowed = 0;
    for (; *p == 'f'; p = next(p)) {
        size_t n = name_size(p + 1, RULES_FIELD + 1);
        if (!good_field(p + 1) || ++fields > RULES_FIELDS)
            return 0;
        /* The first of a name is the one that counts, so there is one. */
        for (const char *q = section; q < p; q = next(q))
            if (name_size(q + 1, RULES_FIELD + 1) == n && !memcmp(q + 1, p + 1, n))
                return 0;
    }
    for (; *p == 'h' || *p == 'H'; p = next(p)) {
        if (!good_host(section, p + 1) || ++hosts > RULES_HOSTS)
            return 0;
        allowed += *p == 'H';
    }
    bool auth = *p == 'a';
    if (auth) {
        if (!good_auth(section, p + 1))
            return 0;
        p = next(p);
    }
    return !*p && hosts && auth == !!allowed ? size : 0;
}

static bool reads(const char *section)
{
    return section[0] == 'h' && section[1] == '*' && !section[2];
}

bool rules_sends(const char *section)
{
    return reads(section) && section[3] == 'h' && section[4] == '+' && !section[5] && !section[6];
}

bool rules_web(const char *section)
{
    return reads(section) && (!section[3] || rules_sends(section));
}

bool rules_fixed(const char *section)
{
    if (rules_web(section))
        return false;
    const char *p = section;
    while (*p == 'h' && p[1] && p[1] != '{')
        p = next(p);
    return p != section && !*p;
}

/* ---- The account ---- */

const char *rules_line(const char *line, size_t size, const char *name, size_t length,
                       size_t *value_size, bool *secret)
{
    if (size <= length || memcmp(line, name, length))
        return NULL;
    size_t at = length;
    *secret = line[at] == '*';
    at += *secret;
    if (at >= size || line[at] != '=')
        return NULL;
    ++at;
    *value_size = size - at;
    return *value_size && *value_size <= RULES_VALUE ? line + at : NULL;
}

const char *rules_value(const char *account, const char *name, size_t length, size_t *value_size,
                        bool *secret)
{
    for (const char *p = account; *p;) {
        size_t n = strcspn(p, "\n");
        const char *value = rules_line(p, n, name, length, value_size, secret);
        if (value)
            return value;
        p += n + (p[n] == '\n');
    }
    return NULL;
}

bool rules_agreed_line(const char *line, size_t size, const char *digest)
{
    return size == 7 + RULES_DIGEST && !memcmp(line, "agreed ", 7) &&
           !memcmp(line + 7, digest, RULES_DIGEST);
}

bool rules_agreed(const char *account, const char *digest)
{
    return rules_agreed_line(account, strcspn(account, "\n"), digest);
}

/* ---- Where a request may go ---- */

/* The entry's host and port are these. */
static bool match(const char *entry, const char *account, const char *host, uint16_t port)
{
    size_t size = strlen(entry), n;
    uint16_t wanted;
    if (*entry == '{') {
        bool secret;
        entry = rules_value(account, entry + 1, size - 2, &size, &secret);
        if (!entry || secret)
            return false;
    }
    return rules_host(entry, size, &n, &wanted) && wanted == port && same(entry, n, host);
}

static int declared(const char *section, const char *account, const char *host, uint16_t port)
{
    int found = RULES_NO;
    for (const char *p = section; *p; p = next(p))
        if ((*p == 'h' || *p == 'H') && found != RULES_AUTH_HOST &&
            match(p + 1, account, host, port))
            found = *p == 'H' ? RULES_AUTH_HOST : RULES_HOST;
    return found;
}

int rules_url(const char *section, const char *account, const char *url)
{
    char host[SVC_HOST_MAX + 1];
    uint16_t port;
    const char *path;
    bool tls;
    if (!svc_url_split(url, &tls, host, &port, &path) || !tls)
        return RULES_NO;
    for (; *path; ++path)
        if (*path <= 32 || *path > 126)
            return RULES_NO;
    if (rules_web(section)) {
        size_t name;
        uint16_t ignored;
        return strchr(host, '.') && !strchr(url, '\\') &&
                       rules_host(host, strlen(host), &name, &ignored)
                   ? RULES_HOST
                   : RULES_NO;
    }
    return declared(section, account, host, port);
}

int rules_redirect(const char *section, const char *account, const char *from, const char *to)
{
    int found = rules_url(section, account, to);
    if (found != RULES_AUTH_HOST)
        return found;
    char a[SVC_HOST_MAX + 1], b[SVC_HOST_MAX + 1];
    uint16_t pa, pb;
    const char *path;
    bool tls;
    bool stays = svc_url_split(from, &tls, a, &pa, &path) && tls &&
                 svc_url_split(to, &tls, b, &pb, &path) && pa == pb && !strcmp(a, b);
    return stays ? RULES_AUTH_HOST : RULES_HOST;
}

/* ---- The auth header ---- */

typedef struct {
    char *out;
    size_t at, cap;
    /* Bytes that wait for a whole base64 group. */
    uint32_t bits;
    unsigned held;
} line_t;

static void put(line_t *l, char c)
{
    if (l->out && l->at < l->cap)
        l->out[l->at] = c;
    ++l->at;
}

static void encode(line_t *l, char c)
{
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    l->bits = l->bits << 8 | (unsigned char)c;
    if (++l->held < 3)
        return;
    for (int shift = 18; shift >= 0; shift -= 6)
        put(l, digits[l->bits >> shift & 63]);
    l->bits = l->held = 0;
}

static void encode_end(line_t *l)
{
    unsigned held = l->held;
    if (!held)
        return;
    while (l->held)
        encode(l, 0);
    /* The groups that held no byte are padding. */
    for (unsigned i = held; i < 3; ++i)
        if (l->out && l->at - (i - held) - 1 < l->cap)
            l->out[l->at - (i - held) - 1] = '=';
}

int rules_auth(const char *section, const char *account, char *out, size_t capacity)
{
    const char *p = section;
    while (*p && *p != 'a')
        p = next(p);
    if (!*p)
        return -1;
    line_t l = {.out = out, .cap = capacity};
    bool any = false;
    for (++p; *p;) {
        if (*p != '{') {
            put(&l, *p++);
            continue;
        }
        const char *name[2];
        size_t length[2];
        p = slot(p, &name[0], &length[0], &name[1], &length[1]);
        if (!p)
            return -1;
        bool basic = name[1] != NULL;
        for (int i = 0; i <= basic; ++i) {
            size_t n = 0;
            bool secret;
            const char *v = rules_value(account, name[i], length[i], &n, &secret);
            any |= v != NULL;
            for (size_t k = 0; v && k < n; ++k) {
                /* A colon would move the end of a Basic user's name. */
                if (!visible(v[k]) || (basic && !i && v[k] == ':'))
                    return -1;
                if (basic)
                    encode(&l, v[k]);
                else
                    put(&l, v[k]);
            }
            if (basic && !i)
                encode(&l, ':');
        }
        if (basic)
            encode_end(&l);
    }
    if (!any)
        return 0;
    if (l.at >= (out ? capacity : RULES_AUTH))
        return -1;
    if (out)
        out[l.at] = 0;
    return (int)l.at;
}

/* ---- The request ---- */

/* Whole lines "Name: value\r\n" with names an app may use. */
static bool good_lines(const char *p, const char *auth, size_t auth_size)
{
    while (*p) {
        size_t n = token_size(p);
        if (!n || p[n] != ':' || reserved(p, n))
            return false;
        if (n == auth_size) {
            size_t i = 0;
            while (i < n && svc_lower(p[i]) == svc_lower(auth[i]))
                ++i;
            if (i == n)
                return false;
        }
        p += n + 1;
        while (visible(*p) || *p == '\t')
            ++p;
        if (p[0] != '\r' || p[1] != '\n')
            return false;
        p += 2;
    }
    return true;
}

/* What an app that sends may say beside the URL: a cookie, and with a POST the type of a form and
 * the page that the form is on, which servers check against forged forms. Each once, and nothing
 * else, so the permission stays what its name says. */
static bool sent_lines(const char *p, bool post)
{
    static const char form[] = "application/x-www-form-urlencoded", tls[] = "https://";
    enum { COOKIE = 1, TYPE = 2, ORIGIN = 4 };
    int seen = 0;
    while (*p) {
        size_t n = token_size(p), size = 0, name;
        uint16_t port;
        int line = same(p, n, "cookie") ? COOKIE : same(p, n, "content-type") ? TYPE
                 : same(p, n, "origin") ? ORIGIN : 0;
        if (!line || seen & line || p[n] != ':' || p[n + 1] != ' ')
            return false;
        seen |= line;
        p += n + 2;
        while (visible(p[size]))
            ++size;
        if (!size || p[size] != '\r' || p[size + 1] != '\n' ||
            (line == TYPE && !same(p, size, form)) ||
            (line == ORIGIN && (size < sizeof tls || memcmp(p, tls, sizeof tls - 1) ||
                                !rules_host(p + sizeof tls - 1, size - sizeof tls + 1, &name, &port))))
            return false;
        p += size + 2;
    }
    return post ? seen & TYPE : !(seen & ~COOKIE);
}

bool rules_has(const char *lines, const char *name)
{
    while (*lines) {
        if (same(lines, token_size(lines), name))
            return true;
        lines += strcspn(lines, "\n");
        lines += *lines == '\n';
    }
    return false;
}

/* Bytes before the end, or most + 1 without looking further. */
static size_t length_to(const char *s, size_t most)
{
    size_t n = 0;
    while (n <= most && s[n])
        ++n;
    return n;
}

int rules_sizes(const os_http_t *r, rules_sizes_t *sizes)
{
    if (!r || !r->method || !r->url || (r->length && !r->body))
        return OS_DENIED;
    sizes->url = length_to(r->url, SVC_URL_MAX);
    sizes->lines = r->headers ? length_to(r->headers, OS_REQUEST_MAX) : 0;
    if (sizes->url > SVC_URL_MAX || !r->limit || r->limit > OS_RESPONSE_MAX ||
        r->length > OS_REQUEST_MAX || sizes->url + sizes->lines + r->length > OS_REQUEST_MAX)
        return OS_TOO_LARGE;
    return 0;
}

int rules_request(const char *section, const char *account, const os_http_t *r, rules_sizes_t *sizes)
{
    static const char methods[][7] = {"GET", "HEAD", "POST", "PUT", "PATCH", "DELETE"};
    int e = rules_sizes(r, sizes);
    if (e)
        return e;
    size_t m = 0;
    while (m < 6 && strcmp(methods[m], r->method))
        ++m;
    bool web = rules_web(section), sends = rules_sends(section);
    uint32_t flags = OS_HTTP_GZIP | (sends ? OS_HTTP_COOKIES : web ? 0 : OS_HTTP_ACCOUNT);
    if (m == 6 || (m < 2 && r->length) || r->flags & ~flags)
        return OS_DENIED;
    if (web && (sends ? m > 2 || !sent_lines(r->headers ? r->headers : "", m == 2) : m > 1 || sizes->lines))
        return OS_DENIED;
    int found = rules_url(section, account, r->url);
    if (found == RULES_NO)
        return OS_DENIED;
    if (web)
        return 0;
    const char *auth = "";
    if (r->flags & OS_HTTP_ACCOUNT) {
        auth = section;
        while (*auth && *auth != 'a')
            auth = next(auth);
        if (!*auth)
            return OS_UNCONFIGURED;
        ++auth;
        if (found != RULES_AUTH_HOST)
            return OS_DENIED;
    }
    if (!good_lines(r->headers ? r->headers : "", auth, token_size(auth)))
        return OS_DENIED;
    if (!*auth)
        return 0;
    for (const char *p = section; *p == 'f'; p = next(p)) {
        size_t n = name_size(p + 1, RULES_FIELD + 1), size;
        bool secret;
        if (!(rules_field(section, p + 1, n) & (RULES_OPTIONAL | RULES_SWITCH)) &&
            !rules_value(account, p + 1, n, &size, &secret))
            return OS_UNCONFIGURED;
    }
    return rules_auth(section, account, NULL, 0) < 0 ? OS_UNCONFIGURED : 0;
}
