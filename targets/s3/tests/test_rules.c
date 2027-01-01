/* The rules of os_http without any I/O: sections, URLs, hosts, header lines,
 * the auth header, redirects and the account text. Then random and broken
 * input, in buffers of the exact size, under ASan and UBSan. */
#include "../../../tests/test.h"
#include "../svc/rules.h"
#include <stdint.h>
#include <string.h>

#define SECTION(...) SECTION_(__VA_ARGS__)
/* A literal's own end is the empty string that closes the section. */
#define SECTION_(s) s, sizeof(s)

static const char shop[] =
    "fserver\0fuser?\0ftoken*\0"
    "hapi.example.com\0Hbooks.example.com:8443\0H{server}\0"
    "aAuthorization: Bearer {token}\0";
static const char account[] = "agreed 0000\nserver=nas.Example.org:444\nuser=ann\ntoken*=s3cret=x\n";

static void sections(void)
{
    CHECK_EQ(rules_section(shop, sizeof shop), sizeof shop);
    CHECK_EQ(rules_section(shop, sizeof shop + 0), sizeof shop);
    CHECK_EQ(rules_section(shop, sizeof shop - 1), 0);
    CHECK_EQ(rules_section(shop, 0), 0);
    static const struct {
        const char *s;
        size_t size;
        bool good;
    } all[] = {
        {SECTION("ha.example\0"), true},
        {SECTION("ha\0"), true},
        {SECTION("ha.example:1\0"), true},
        {SECTION("ha.example:65535\0"), true},
        {SECTION("ha.example:65536\0"), false},
        {SECTION("ha.example:0\0"), false},
        {SECTION("ha.example:080\0"), false},
        {SECTION("ha.example:\0"), false},
        {SECTION("ha.example/x\0"), false},
        {SECTION("h*.example\0"), false},
        {SECTION("h.example\0"), false},
        {SECTION("ha.example.\0"), false},
        {SECTION("ha..example\0"), false},
        {SECTION("h-a.example\0"), false},
        {SECTION("ha-.example\0"), false},
        {SECTION("h1.2.3.4\0"), false},
        {SECTION("h0x7f000001\0"), false},
        {SECTION("h[::1]\0"), false},
        {SECTION("hu@a.example\0"), false},
        {SECTION(""), false},
        {SECTION("fuser\0"), false},
        {SECTION("fuser\0hx.example\0"), true},
        {SECTION("hx.example\0fuser\0"), false},
        {SECTION("fuser\0fuser?\0hx.example\0"), false},
        {SECTION("fUser\0hx.example\0"), false},
        {SECTION("f\0hx.example\0"), false},
        {SECTION("fabcdefghijklmno\0hx.example\0"), true},
        {SECTION("fabcdefghijklmnop\0hx.example\0"), false},
        {SECTION("fuser*?\0hx.example\0"), false},
        {SECTION("fuser!*\0hx.example\0"), false},
        {SECTION("fuser?!\0hx.example\0"), true},
        {SECTION("ftoken\0hx.example\0"), false},
        {SECTION("fpassword?\0hx.example\0"), false},
        {SECTION("ftoken?*\0hx.example\0"), true},
        {SECTION("fa\0fb\0fc\0fd\0fe\0ff\0fg\0fh\0hx.example\0"), true},
        {SECTION("fa\0fb\0fc\0fd\0fe\0ff\0fg\0fh\0fi\0hx.example\0"), false},
        {SECTION("ha\0hb\0hc\0hd\0he\0hf\0hg\0hh\0"), true},
        {SECTION("ha\0hb\0hc\0hd\0he\0hf\0hg\0hh\0hi\0"), false},
        {SECTION("h{server}\0"), false},
        {SECTION("fserver\0h{server}\0"), true},
        {SECTION("fserver\0h{server\0"), false},
        {SECTION("fserver\0h{server}:80\0"), false},
        {SECTION("fserver*\0h{server}\0"), false},
        {SECTION("fserver!\0h{server}\0"), false},
        /* The auth header and the hosts that get it come together. */
        {SECTION("Hx.example\0"), false},
        {SECTION("fk*\0hx.example\0aX-Key: {k}\0"), false},
        {SECTION("fk*\0Hx.example\0aX-Key: {k}\0"), true},
        {SECTION("fk*\0Hx.example\0aX-Key: {k}\0aX-Key: {k}\0"), false},
        {SECTION("fk*\0Hx.example\0aX-Key:{k}\0"), false},
        {SECTION("fk*\0Hx.example\0aX Key: {k}\0"), false},
        {SECTION("fk*\0Hx.example\0a: {k}\0"), false},
        {SECTION("fk*\0Hx.example\0aX-Key: k\0"), false},
        {SECTION("fk*\0Hx.example\0aX-Key: {j}\0"), false},
        {SECTION("fk*\0Hx.example\0aX-Key: {k\0"), false},
        {SECTION("fk*\0Hx.example\0aX-Key: k}{k}\0"), false},
        {SECTION("fk*\0Hx.example\0aX-Key: {k}\r\n\0"), false},
        {SECTION("fk*\0Hx.example\0aHost: {k}\0"), false},
        {SECTION("fk*\0Hx.example\0aCookie: {k}\0"), false},
        {SECTION("fk*\0Hx.example\0aProxy-Authorization: {k}\0"), false},
        {SECTION("fu\0fk*\0Hx.example\0aAuthorization: Basic {u,k:basic}\0"), true},
        {SECTION("fu\0fk*\0Hx.example\0aAuthorization: Basic {u,k}\0"), false},
        {SECTION("fu\0fk*\0Hx.example\0aAuthorization: Basic {u,j:basic}\0"), false},
        {SECTION("fu\0fk*\0Hx.example\0aAuthorization: Basic {u,:basic}\0"), false},
        {SECTION("zx\0"), false},
    };
    for (size_t i = 0; i < sizeof all / sizeof *all; ++i) {
        size_t got = rules_section(all[i].s, all[i].size);
        if ((got != 0) != all[i].good)
            printf("section %zu: %s\n", i, all[i].s);
        CHECK_EQ(got, all[i].good ? all[i].size : 0);
    }
    /* Bytes after the end belong to someone else. */
    CHECK_EQ(rules_section("hx.example\0\0more", 17), 12);
    CHECK_EQ(rules_field(shop, "server", 6), 0);
    CHECK_EQ(rules_field(shop, "user", 4), RULES_OPTIONAL);
    CHECK_EQ(rules_field(shop, "token", 5), RULES_SECRET);
    CHECK_EQ(rules_field(shop, "serve", 5), -1);
    CHECK_EQ(rules_field(shop, "servers", 7), -1);
    CHECK_EQ(rules_field(shop, "", 0), -1);
    /* The longest names. */
    char host[RULES_HOSTS * 300] = "h";
    memset(host + 1, 'a', 63);
    host[64] = '.';
    memset(host + 65, 'b', 63);
    CHECK_EQ(rules_section(host, 130), 130);
    host[128] = 'b';
    CHECK_EQ(rules_section(host, 131), 0);
}

static void urls(void)
{
    bool tls;
    char host[SVC_HOST_MAX + 1];
    uint16_t port;
    const char *path;
    CHECK(svc_url_split("https://A.Example:8443/x?y#z", &tls, host, &port, &path));
    CHECK(tls && port == 8443 && !strcmp(host, "a.example") && !strcmp(path, "/x?y#z"));
    CHECK(svc_url_split("http://a?b", &tls, host, &port, &path) && !tls && port == 80);
    static const struct {
        const char *url;
        int where;
    } all[] = {
        {"https://api.example.com", RULES_HOST},
        {"https://api.example.com/", RULES_HOST},
        {"https://API.example.COM/a?b=c", RULES_HOST},
        {"HTTPS://api.example.com:443/", RULES_HOST},
        {"https://api.example.com?b", RULES_HOST},
        {"https://api.example.com:444/", RULES_NO},
        {"http://api.example.com/", RULES_NO},
        {"http://api.example.com:443/", RULES_NO},
        {"https://example.com/", RULES_NO},
        {"https://xapi.example.com/", RULES_NO},
        {"https://api.example.com.evil.example/", RULES_NO},
        {"https://api.example.com./", RULES_NO},
        {"https://api.example.com@evil.example/", RULES_NO},
        {"https://evil.example/@api.example.com", RULES_NO},
        {"https://api.example.com:443@evil.example/", RULES_NO},
        {"https://api.example.com\\@evil.example/", RULES_NO},
        {"https://api.example.com%2eevil.example/", RULES_NO},
        {"https://api.example.com/a b", RULES_NO},
        {"https://api.example.com/a\r\nX: y", RULES_NO},
        {"https://api.example.com/a\x7f", RULES_NO},
        {"https://api.example.com/\xc4\x85", RULES_NO},
        {"https:///", RULES_NO},
        {"https://", RULES_NO},
        {"", RULES_NO},
        {"//api.example.com/", RULES_NO},
        {"https://books.example.com:8443/", RULES_AUTH_HOST},
        {"https://books.example.com/", RULES_NO},
        {"https://nas.example.org:444/", RULES_AUTH_HOST},
        {"https://nas.example.org/", RULES_NO},
        {"https://{server}/", RULES_NO},
    };
    for (size_t i = 0; i < sizeof all / sizeof *all; ++i) {
        if (rules_url(shop, account, all[i].url) != all[i].where)
            printf("url %zu: %s\n", i, all[i].url);
        CHECK_EQ(rules_url(shop, account, all[i].url), all[i].where);
    }
    /* A host the owner has not set, set badly or saved as a secret. */
    const char *nas = "https://nas.example.org/";
    CHECK_EQ(rules_url(shop, "", nas), RULES_NO);
    CHECK_EQ(rules_url(shop, "server=\n", nas), RULES_NO);
    CHECK_EQ(rules_url(shop, "server=nas.example.org\n", nas), RULES_AUTH_HOST);
    CHECK_EQ(rules_url(shop, "server*=nas.example.org\n", nas), RULES_NO);
    CHECK_EQ(rules_url(shop, "server=https://nas.example.org\n", nas), RULES_NO);
    CHECK_EQ(rules_url(shop, "server=nas.example.org/\n", nas), RULES_NO);
    CHECK_EQ(rules_url(shop, "server=10.0.0.1\n", "https://10.0.0.1/"), RULES_NO);
}

static void redirects(void)
{
    const char *books = "https://books.example.com:8443/a", *api = "https://api.example.com/";
    CHECK_EQ(rules_redirect(shop, account, books, "https://BOOKS.example.com:8443/b"), RULES_AUTH_HOST);
    CHECK_EQ(rules_redirect(shop, account, books, api), RULES_HOST);
    /* Both get the header when asked first, but it does not travel. */
    CHECK_EQ(rules_redirect(shop, account, books, "https://nas.example.org:444/"), RULES_HOST);
    CHECK_EQ(rules_redirect(shop, account, api, books), RULES_HOST);
    CHECK_EQ(rules_redirect(shop, account, books, "https://books.example.com/"), RULES_NO);
    CHECK_EQ(rules_redirect(shop, account, books, "http://books.example.com:8443/"), RULES_NO);
    CHECK_EQ(rules_redirect(shop, account, books, "https://evil.example/"), RULES_NO);
    static const char ports[] = "fk*\0Hx.example\0Hx.example:8443\0aX-Key: {k}\0";
    CHECK_EQ(rules_redirect(ports, "", "https://x.example/", "https://x.example:8443/"), RULES_HOST);
    CHECK_EQ(rules_redirect(ports, "", "https://x.example/", "https://x.example:443/"),
             RULES_AUTH_HOST);
    static const char both[] = "fk*\0Hx.example\0Hy.example\0aX-Key: {k}\0";
    CHECK_EQ(rules_redirect(both, "", "https://x.example/", "https://y.example/"), RULES_HOST);
}

static bool value(const char *text, const char *name, const char *want, bool hidden)
{
    size_t n = 0;
    bool secret = false;
    const char *v = rules_value(text, name, strlen(name), &n, &secret);
    if (!want)
        return !v;
    return v && n == strlen(want) && !memcmp(v, want, n) && secret == hidden;
}

static void accounts(void)
{
    CHECK(value(account, "server", "nas.Example.org:444", false));
    CHECK(value(account, "token", "s3cret=x", true));
    CHECK(value(account, "serve", NULL, false));
    CHECK(value(account, "agreed", NULL, false));
    CHECK(value("a=1", "a", "1", false));
    CHECK(value("a=\nb=2\n", "a", NULL, false));
    CHECK(value("xa=1\n", "a", NULL, false));
    char longest[RULES_VALUE + 8] = "a=";
    memset(longest + 2, 'v', RULES_VALUE);
    CHECK(value(longest, "a", longest + 2, false));
    longest[RULES_VALUE + 2] = 'v';
    CHECK(value(longest, "a", NULL, false));

    char digest[RULES_DIGEST + 1], text[100];
    memset(digest, 'a', RULES_DIGEST);
    digest[RULES_DIGEST] = 0;
    snprintf(text, sizeof text, "agreed %s\nx=1\n", digest);
    CHECK(rules_agreed(text, digest));
    text[20] = 'b';
    CHECK(!rules_agreed(text, digest));
    snprintf(text, sizeof text, "x=1\nagreed %s\n", digest);
    CHECK(!rules_agreed(text, digest));
    CHECK(!rules_agreed("", digest));
    CHECK(!rules_agreed("agreed ", digest));
}

static bool auth(const char *section, const char *text, const char *want)
{
    char out[RULES_AUTH];
    int n = rules_auth(section, text, out, sizeof out);
    if (!want)
        return n < 0;
    if (n >= 0 && !*want)
        return !n;
    bool good = n == (int)strlen(want) && !strcmp(out, want) && rules_auth(section, text, NULL, 0) == n;
    if (!good)
        printf("auth %d %.*s, want %s\n", n, n > 0 ? n : 0, out, want);
    return good;
}

static void headers(void)
{
    CHECK(auth(shop, account, "Authorization: Bearer s3cret=x"));
    CHECK(auth(shop, "", ""));
    CHECK(auth("ha.example\0", account, NULL));
    static const char basic[] = "fu?\0fp?*\0Hx.example\0aAuthorization: Basic {u,p:basic}\0";
    /* RFC 7617 section 2, and every length of the last group. */
    CHECK(auth(basic, "u=Aladdin\np*=open sesame\n", "Authorization: Basic QWxhZGRpbjpvcGVuIHNlc2FtZQ=="));
    CHECK(auth(basic, "u=a\np*=b\n", "Authorization: Basic YTpi"));
    CHECK(auth(basic, "u=a\np*=bc\n", "Authorization: Basic YTpiYw=="));
    CHECK(auth(basic, "u=a\np*=bcd\n", "Authorization: Basic YTpiY2Q="));
    CHECK(auth(basic, "p*=b\n", "Authorization: Basic OmI="));
    CHECK(auth(basic, "u=a:b\np*=c\n", NULL));
    CHECK(auth(basic, "u=a\np*=b:c\n", "Authorization: Basic YTpiOmM="));
    CHECK(auth(basic, "", ""));
    static const char two[] = "fa\0fb\0Hx.example\0aX-Key: {a}-{b}\0";
    CHECK(auth(two, "a=1\nb=2\n", "X-Key: 1-2"));
    CHECK(auth(two, "a=1\rX: y\nb=2\n", NULL));
    /* It has to fit with its end. */
    char out[11];
    CHECK_EQ(rules_auth(two, "a=1\nb=2\n", out, 10), -1);
    CHECK_EQ(rules_auth(two, "a=1\nb=2\n", out, 11), 10);
    static const char four[] = "fa\0Hx.example\0aX-Key: {a}{a}{a}{a}\0";
    char text[RULES_VALUE + 8] = "a=";
    memset(text + 2, 'v', RULES_VALUE);
    CHECK(auth(four, text, NULL));
    CHECK(rules_has("A: b\r\nUser-Agent: c\r\n", "user-agent"));
    CHECK(!rules_has("A: user-agent: b\r\n", "user-agent"));
    CHECK(!rules_has("User-Agents: b\r\n", "user-agent"));
}

static int ask(const os_http_t *r)
{
    rules_sizes_t s;
    return rules_request(shop, account, r, &s);
}

static int with(const char *lines, uint32_t flags)
{
    return ask(&(os_http_t){.method = "GET", .url = "https://books.example.com:8443/",
                            .headers = lines, .limit = 1, .flags = flags});
}

static void requests(void)
{
    os_http_t good = {.method = "GET", .url = "https://api.example.com/", .limit = 100}, r = good;
    rules_sizes_t s;
    CHECK_EQ(rules_request(shop, account, &r, &s), 0);
    CHECK(s.url == 24 && s.lines == 0);
    CHECK_EQ(ask(NULL), OS_DENIED);
    const char *methods[] = {"GET", "HEAD", "POST", "PUT", "PATCH", "DELETE"};
    for (int i = 0; i < 6; ++i) {
        r = good;
        r.method = methods[i];
        CHECK_EQ(ask(&r), 0);
        r.body = "x";
        r.length = 1;
        CHECK_EQ(ask(&r), i < 2 ? OS_DENIED : 0);
        r.body = NULL;
        CHECK_EQ(ask(&r), OS_DENIED);
    }
    const char *wrong[] = {"", "get", "GETS", "OPTIONS", "CONNECT", "TRACE", "GET / HTTP/1.1\r\nX:", NULL};
    for (int i = 0; i < 8; ++i) {
        r = good;
        r.method = wrong[i];
        CHECK_EQ(ask(&r), OS_DENIED);
    }
    r = good;
    r.url = NULL;
    CHECK_EQ(ask(&r), OS_DENIED);
    r = good;
    for (uint32_t flag = 1; flag; flag <<= 1) { /* The account is for another host. */
        r.flags = flag;
        CHECK_EQ(ask(&r), flag == OS_HTTP_GZIP ? 0 : OS_DENIED);
    }
    r = good;
    r.limit = 0;
    CHECK_EQ(ask(&r), OS_TOO_LARGE);
    r.limit = OS_RESPONSE_MAX;
    CHECK_EQ(ask(&r), 0);
    r.limit = OS_RESPONSE_MAX + 1;
    CHECK_EQ(ask(&r), OS_TOO_LARGE);
    r = good;
    r.method = "POST";
    r.body = "x";
    r.length = OS_REQUEST_MAX - 24;
    CHECK_EQ(ask(&r), 0);
    r.length++;
    CHECK_EQ(ask(&r), OS_TOO_LARGE);
    r.length = SIZE_MAX;
    CHECK_EQ(ask(&r), OS_TOO_LARGE);
    char url[SVC_URL_MAX + 2] = "https://api.example.com/";
    memset(url + 24, 'x', SVC_URL_MAX - 24);
    r = good;
    r.url = url;
    CHECK_EQ(ask(&r), 0);
    url[SVC_URL_MAX] = 'x';
    CHECK_EQ(ask(&r), OS_TOO_LARGE);

    static const char *const fine[] = {"", "A: b\r\n", "A:b\r\nRange: bytes=0-9\r\n", "A:\r\n",
                                       "Accept: text/\xc4\x85\t;\r\n", "User-Agent: x\r\n",
                                       "Hosts: x\r\n", "Proxy: x\r\n"};
    for (size_t i = 0; i < sizeof fine / sizeof *fine; ++i)
        CHECK_EQ(with(fine[i], OS_HTTP_ACCOUNT), 0);
    static const char *const bad[] = {
        "A", "A: b", "A: b\n", "A: b\r", "A: b\r\n\r\n", "\r\n", " A: b\r\n", "A : b\r\n", ": b\r\n",
        "A: b\r\n c\r\n", "A: b\rc\r\n", "A: b\x01\r\n", "A: b\x7f\r\n", "A: b\r\nB\r\n",
        "Host: x\r\n", "hOST: x\r\n", "Authorization: x\r\n", "Proxy-Authorization: x\r\n",
        "Proxy-X: x\r\n", "Cookie: x\r\n", "Content-Length: 1\r\n", "Transfer-Encoding: x\r\n",
        "Connection: x\r\n", "Upgrade: x\r\n", "TE: x\r\n", "Expect: x\r\n", "Accept-Encoding: x\r\n",
        "Keep-Alive: x\r\n", "Trailer: x\r\n", "A: b\r\nCookie: x\r\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        if (with(bad[i], 0) != OS_DENIED)
            printf("header %zu\n", i);
        CHECK_EQ(with(bad[i], 0), OS_DENIED);
    }

    /* The account. */
    r = good;
    r.flags = OS_HTTP_ACCOUNT;
    CHECK_EQ(ask(&r), OS_DENIED); /* a declared host without the header */
    r.url = "https://books.example.com:8443/";
    CHECK_EQ(ask(&r), 0);
    CHECK_EQ(rules_request(shop, "server=x.example\n", &r, &s), OS_UNCONFIGURED);
    CHECK_EQ(rules_request(shop, "token*=x\n", &r, &s), OS_UNCONFIGURED);
    CHECK_EQ(rules_request(shop, "server=x.example\ntoken*=x\n", &r, &s), 0);
    r.url = "https://a.example/";
    CHECK_EQ(rules_request("ha.example\0", "", &r, &s), OS_UNCONFIGURED);
    static const char key[] = "fk*\0Hx.example\0aX-Key: {k}\0";
    r.url = "https://x.example/";
    r.headers = "x-kEY: mine\r\n";
    CHECK_EQ(rules_request(key, "k*=x\n", &r, &s), OS_DENIED);
    r.flags = 0;
    CHECK_EQ(rules_request(key, "k*=x\n", &r, &s), 0);

    /* The stack, the job and the larger of the answer and the account. */
    r = good;
    s = (rules_sizes_t){24, 0};
    CHECK_EQ(rules_room(&r, &s), 10240 + ((256 + 26 + 3200 + 15) & ~15));
    r.limit = 20480;
    CHECK_EQ(rules_room(&r, &s), 10240 + ((256 + 26 + 20480 + 15) & ~15));
}

/* ---- Random input ---- */

static uint32_t seed = 1;

static uint32_t rnd(uint32_t below)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed % below;
}

/* A copy of exactly size bytes, some of them changed, moved or cut. */
static char *broken(const char *from, size_t *size)
{
    static const char spice[] = "\0\0\0{}:,.*?!hHfa/@#%\r\n \tA0\x7f\xff";
    size_t n = *size;
    if (!rnd(4))
        n = rnd((uint32_t)n) + 1;
    char *p = malloc(n);
    memcpy(p, from, n);
    for (uint32_t k = rnd(5); k; --k)
        p[rnd((uint32_t)n)] = rnd(3) ? spice[rnd(sizeof spice)] : (char)rnd(256);
    if (!rnd(6)) {
        size_t a = rnd((uint32_t)n), b = rnd((uint32_t)n), m = n - (a > b ? a : b);
        memmove(p + a, p + b, m);
    }
    *size = n;
    return p;
}

static void fuzz(void)
{
    static const char lines[] = "Accept: a\r\nRange: bytes=0-1\r\nX-Key: 1\r\n";
    static const char url[] = "https://books.example.com:8443/path?q=1#f";
    unsigned sections_passed = 0, requests_passed = 0, sent = 0;
    for (int i = 0; i < 400000; ++i) {
        size_t n = sizeof shop, a = sizeof account, l = sizeof lines, u = sizeof url;
        char *section = broken(shop, &n), *text = broken(account, &a);
        char *head = broken(lines, &l), *link = broken(url, &u);
        text[a - 1] = head[l - 1] = link[u - 1] = 0;
        size_t size = rules_section(section, n);
        CHECK(size <= n);
        const char *use = size ? section : shop;
        sections_passed += size != 0;
        rules_sizes_t s;
        os_http_t r = {.method = "POST", .url = rnd(2) ? link : url, .headers = rnd(2) ? head : lines,
                       .body = "x", .length = 1, .limit = 1 + rnd(30000), .flags = rnd(2)};
        if (!rules_request(use, text, &r, &s)) {
            ++requests_passed;
            /* What passes has no way to end a line early. */
            CHECK(strcspn(r.url, "\r\n ") == strlen(r.url) && s.url == strlen(r.url));
            size_t h = strlen(r.headers);
            CHECK(!h || !strcmp(r.headers + h - 2, "\r\n"));
            CHECK(!strstr(r.headers, "\r\n\r\n"));
            char line[RULES_AUTH];
            int e = rules_auth(use, text, line, sizeof line);
            if (r.flags) {
                CHECK(e >= 0 && e < RULES_AUTH);
                sent += e > 0;
            }
            if (e > 0)
                CHECK(strlen(line) == (size_t)e && strcspn(line, "\r\n") == (size_t)e);
        }
        rules_redirect(use, text, link, url);
        rules_redirect(use, text, url, link);
        free(section);
        free(text);
        free(head);
        free(link);
        if (test_failures > 20)
            return;
    }
    /* The loop reaches the far side of the checks, not only refusals. */
    CHECK(sections_passed > 50000);
    CHECK(requests_passed > 20000);
    CHECK(sent > 5000);
}

/* Only names that the author of the app wrote, and nothing that the owner
 * fills in or that is sent with an account. */
static void fixed(void)
{
    CHECK(rules_fixed("hapi.example.com\0"));
    CHECK(rules_fixed("hapi.example.com:8443\0hcdn.example.com\0"));
    static const char *const no[] = {
        "\0", "h\0", "h{server}\0", "Hapi.example.com\0", "fuser\0", "aX-Key: 1\0",
        "hapi.example.com\0h{server}\0", "hapi.example.com\0Hcdn.example.com\0",
        "hapi.example.com\0aX-Key: 1\0", "fuser\0hapi.example.com\0", "hapi.example.com\0h\0",
        "hapi.example.com\0x\0",
    };
    for (unsigned i = 0; i < sizeof no / sizeof *no; ++i)
        CHECK(!rules_fixed(no[i]));
}

static void web(void)
{
    static const char section[] = "h*\0";
    CHECK_EQ(rules_section(section, sizeof section), sizeof section);
    CHECK(!rules_fixed(section));
    CHECK(!rules_section(SECTION("ha.example\0h*\0")));
    CHECK(!rules_section(SECTION("fserver\0h*\0")));
    CHECK(!rules_section(SECTION("H*\0aX-Test: value\0")));
    CHECK(!rules_section(SECTION("h*\0ha.example\0")));
    CHECK_EQ(rules_redirect(section, "", "https://a.org/", "https://b.org/test"), RULES_HOST);
    CHECK_EQ(rules_redirect(section, "", "https://a.org/", "http://b.org/"), RULES_NO);
    rules_sizes_t sizes;
    os_http_t r = {.method = "GET", .limit = 512, .url = "https://two.example/a?b"};
    CHECK_EQ(rules_request(section, "", &r, &sizes), 0);
    CHECK_EQ(rules_request("hone.example\0", "", &r, &sizes), OS_DENIED);
    r.method = "POST";
    CHECK_EQ(rules_request(section, "", &r, &sizes), OS_DENIED);
    r.method = "HEAD";
    CHECK_EQ(rules_request(section, "", &r, &sizes), 0);
    r.flags = OS_HTTP_ACCOUNT;
    CHECK_EQ(rules_request(section, "", &r, &sizes), OS_DENIED);
    r.flags = 0;
    r.headers = "Authorization: none\r\n";
    CHECK_EQ(rules_request(section, "", &r, &sizes), OS_DENIED);
    const char *bad[] = {"https://127.0.0.1/", "https://localhost/", "https://a..org/",
                         "https://a.org@b.org/", "https://x.org/a\\b", "http://one.example/"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        CHECK_EQ(rules_url(section, "", bad[i]), RULES_NO);
}

/* The second word, and that nothing of it is there without it. */
static void sends(void)
{
    static const char reads[] = "h*\0", section[] = "h*\0h+\0";
#define FORM "Content-Type: application/x-www-form-urlencoded\r\n"
    CHECK_EQ(rules_section(section, sizeof section), sizeof section);
    CHECK(rules_web(section) && rules_sends(section) && !rules_fixed(section));
    CHECK(rules_web(reads) && !rules_sends(reads));
    CHECK(!rules_section(SECTION("h+\0")) && !rules_section(SECTION("h+\0h*\0")));
    CHECK(!rules_section(SECTION("h*\0h+\0h+\0")) && !rules_section(SECTION("h*\0h+\0ha.example\0")));
    CHECK(!rules_section(SECTION("h*\0H+\0")) && !rules_section(SECTION("ha.example\0h+\0")));
    CHECK(!rules_section(SECTION("fserver\0h*\0h+\0")) && !rules_section(SECTION("h*+\0")));
    CHECK(!rules_web("h*\0h-\0") && !rules_web("ha.example\0h+\0") && !rules_web("\0"));
    /* Cut short it is not the smaller permission. */
    for (size_t n = 0; n < sizeof section; ++n)
        CHECK_EQ(rules_section(section, n), 0);

    rules_sizes_t s;
#define ASK(want, old, ...)                                                                     \
    do {                                                                                        \
        os_http_t q = {.url = "https://two.example/a?b", .limit = 512, __VA_ARGS__};            \
        CHECK_EQ(rules_request(section, "", &q, &s), want);                                     \
        CHECK_EQ(rules_request(reads, "", &q, &s), old);                                        \
    } while (0)
    ASK(0, 0, .method = "GET");
    ASK(0, 0, .method = "HEAD");
    ASK(0, OS_DENIED, .method = "GET", .flags = OS_HTTP_COOKIES);
    ASK(0, OS_DENIED, .method = "GET", .headers = "Cookie: a=b; c=d\r\n", .flags = OS_HTTP_COOKIES);
    ASK(0, OS_DENIED, .method = "POST", .headers = FORM, .body = "a=b", .length = 3);
    ASK(0, OS_DENIED, .method = "POST", .headers = FORM);
    ASK(0, OS_DENIED, .method = "POST", .headers = "cookie: a=b\r\nORIGIN: https://a.example:8443\r\n" FORM,
        .body = "a=b", .length = 3, .flags = OS_HTTP_COOKIES);
    /* An app with hosts of its own has neither. */
    os_http_t own = {.method = "GET", .url = "https://two.example/", .limit = 9};
    CHECK_EQ(rules_request("htwo.example\0", "", &own, &s), 0);
    own.flags = OS_HTTP_COOKIES;
    CHECK_EQ(rules_request("htwo.example\0", "", &own, &s), OS_DENIED);
    own.flags = OS_HTTP_COOKIES | OS_HTTP_GZIP;
    CHECK_EQ(rules_request("htwo.example\0", "", &own, &s), OS_DENIED);
    own.flags = 0;
    own.headers = "Cookie: a=b\r\n";
    CHECK_EQ(rules_request("htwo.example\0", "", &own, &s), OS_DENIED);
    /* Another method, another type or none, and every other header. */
    static const char *const methods[] = {"PUT", "PATCH", "DELETE"};
    for (size_t i = 0; i < sizeof methods / sizeof *methods; ++i)
        ASK(OS_DENIED, OS_DENIED, .method = methods[i], .headers = FORM, .body = "a", .length = 1);
    ASK(OS_DENIED, OS_DENIED, .method = "POST", .body = "a", .length = 1);
    static const char *const never[] = {
        FORM FORM, FORM "Cookie: a\r\nCookie: b\r\n", FORM "Referer: https://a.example/\r\n", FORM "X: y\r\n",
        "Content-Type: application/json\r\n", "Content-Type: multipart/form-data; boundary=x\r\n",
        FORM "User-Agent: Mozilla/5.0\r\n", FORM "Authorization: Basic x\r\n", FORM "Host: b.example\r\n",
        FORM "Content-Length: 1\r\n", FORM "Cookie: a\rb\r\n", FORM "Cookie: a\nb\r\n", FORM "Cookie: a\r\n\r\n",
        FORM "Cookie: a", FORM "Cookie: \r\n", FORM "Cookie:a\r\n", FORM "Cookie : a\r\n", FORM " Cookie: a\r\n",
        FORM "Origin: http://a.example\r\n", FORM "Origin: https://\r\n", FORM "Origin: https://a.example/x\r\n",
        FORM "Origin: https://127.0.0.1\r\n", FORM "Origin: null\r\n",
    };
    for (size_t i = 0; i < sizeof never / sizeof *never; ++i) {
        os_http_t q = {.method = "POST", .url = "https://two.example/", .limit = 9, .headers = never[i],
                       .body = "a=b", .length = 3};
        CHECK_EQ(rules_request(section, "", &q, &s), OS_DENIED);
        CHECK_EQ(rules_request(reads, "", &q, &s), OS_DENIED);
    }
    /* A page is asked for with a cookie and nothing else. */
    ASK(OS_DENIED, OS_DENIED, .method = "GET", .headers = FORM);
    ASK(OS_DENIED, OS_DENIED, .method = "GET", .headers = "Origin: https://a.example\r\n");
    ASK(OS_DENIED, OS_DENIED, .method = "GET", .body = "a", .length = 1);
    ASK(OS_DENIED, OS_DENIED, .method = "GET", .flags = OS_HTTP_ACCOUNT);
    ASK(OS_DENIED, OS_DENIED, .method = "GET", .flags = OS_HTTP_ACCOUNT | OS_HTTP_COOKIES);
    /* Compressed pages come with either permission, and with or without the cookies. */
    for (uint32_t flag = 1; flag; flag <<= 1) {
        bool gzip = flag == OS_HTTP_GZIP;
        ASK(gzip || flag == OS_HTTP_COOKIES ? 0 : OS_DENIED, gzip ? 0 : OS_DENIED, .method = "GET", .flags = flag);
    }
    ASK(0, OS_DENIED, .method = "GET", .headers = "Cookie: a=b\r\n", .flags = OS_HTTP_COOKIES | OS_HTTP_GZIP);
    ASK(0, OS_DENIED, .method = "POST", .headers = FORM, .body = "a=b", .length = 3,
        .flags = OS_HTTP_COOKIES | OS_HTTP_GZIP);
    ASK(OS_DENIED, OS_DENIED, .method = "GET", .flags = OS_HTTP_ACCOUNT | OS_HTTP_COOKIES | OS_HTTP_GZIP);
    os_http_t q = {.method = "POST", .url = "http://two.example/", .limit = 9, .headers = FORM};
    CHECK_EQ(rules_request(section, "", &q, &s), OS_DENIED);
    q.url = "https://127.0.0.1/";
    CHECK_EQ(rules_request(section, "", &q, &s), OS_DENIED);
}

int main(void)
{
    web();
    sends();
    sections();
    fixed();
    urls();
    redirects();
    accounts();
    headers();
    requests();
    fuzz();
    TEST_END();
}
