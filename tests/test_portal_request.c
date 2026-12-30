/* What the portal makes of a request before it acts: routes, the Host and Origin checks, tokens in
 * headers, paths on the card and the parameters that carry them. */
#include <string.h>

#include "portal/path.h"
#include "portal/request.h"
#include "test.h"

static const uint32_t ip = 192u << 24 | 168u << 16 | 1u << 8 | 23u;

/* --- Routes --- */

static void routes(void)
{
    static const struct {
        const char *method, *target;
        portal_handler_t handler;
        bool session, websocket;
    } cases[] = {
        {"GET", "/", PORTAL_STATIC, false, false},
        {"GET", "/app.js", PORTAL_STATIC, false, false},
        {"GET", "/icons/notes.svg?v=2", PORTAL_STATIC, false, false},
        {"POST", "/", PORTAL_NO_METHOD, false, false},
        {"GET", "/api/hello", PORTAL_HELLO, false, false},
        {"POST", "/api/pair", PORTAL_PAIR, false, false},
        {"POST", "/api/logout", PORTAL_LOGOUT, true, false},
        {"POST", "/api/logout-all", PORTAL_LOGOUT_ALL, true, false},
        {"GET", "/api/status", PORTAL_STATUS, true, false},
        {"POST", "/api/time", PORTAL_TIME, true, false},
        {"GET", "/api/settings", PORTAL_SETTINGS, true, false},
        {"POST", "/api/settings", PORTAL_SETTINGS, true, false},
        {"POST", "/api/service", PORTAL_SERVICE, true, false},
        {"GET", "/api/service", PORTAL_NO_METHOD, true, false},
        {"GET", "/api/networks", PORTAL_NETWORKS, true, false},
        {"POST", "/api/networks", PORTAL_NETWORKS, true, false},
        {"DELETE", "/api/networks?id=486f6d65", PORTAL_NETWORKS, true, false},
        {"PUT", "/api/networks", PORTAL_NO_METHOD, true, false},
        {"GET", "/api/store", PORTAL_STORE, true, false},
        {"POST", "/api/store", PORTAL_STORE, true, false},
        {"PUT", "/api/store/package?id=snake&token=1&offset=0", PORTAL_STORE_PACKAGE, true, false},
        {"GET", "/api/apps?offset=5", PORTAL_APPS, true, false},
        {"POST", "/api/apps", PORTAL_APPS, true, false},
        {"GET", "/api/extensions", PORTAL_EXTENSIONS, true, false},
        {"POST", "/api/extensions", PORTAL_NO_METHOD, true, false},
        {"GET", "/x/github/index.html", PORTAL_STATIC, false, false},
        {"DELETE", "/api/store", PORTAL_NO_METHOD, true, false},
        {"POST", "/api/store/package", PORTAL_NO_METHOD, true, false},
        {"GET", "/api/files?path=/notes", PORTAL_FILES, true, false},
        {"GET", "/api/file?path=/a.txt&download=1", PORTAL_FILE_GET, true, false},
        {"PUT", "/api/file?path=/a.txt&since=5", PORTAL_FILE_PUT, true, false},
        {"DELETE", "/api/file?path=/a.txt", PORTAL_FILE_DELETE, true, false},
        {"POST", "/api/folder?path=/x", PORTAL_FOLDER, true, false},
        {"POST", "/api/move?from=/a&to=/b", PORTAL_MOVE, true, false},
        {"GET", "/api/screen", PORTAL_SCREEN, true, true},
        {"GET", "/api/dev", PORTAL_DEV, true, false},
        {"POST", "/api/dev/system", PORTAL_DEV_SYSTEM, true, false},
        {"GET", "/api/log", PORTAL_LOG, true, true},
        /* Known paths with other methods, and paths under /api that are not there. */
        {"GET", "/api/pair", PORTAL_NO_METHOD, true, false},
        {"POST", "/api/hello", PORTAL_NO_METHOD, true, false},
        {"POST", "/api/file?path=/a", PORTAL_NO_METHOD, true, false},
        {"PATCH", "/api/file", PORTAL_NO_METHOD, true, false},
        {"GET", "/api/files/", PORTAL_NOT_FOUND, true, false},
        {"GET", "/api/hello/", PORTAL_NOT_FOUND, true, false},
        {"GET", "/api", PORTAL_NOT_FOUND, true, false},
        {"GET", "/api/", PORTAL_NOT_FOUND, true, false},
        {"GET", "/api/nothing", PORTAL_NOT_FOUND, true, false},
        {"GET", "/api/%68ello", PORTAL_NOT_FOUND, true, false},
        {"GET", "", PORTAL_NOT_FOUND, true, false},
        {"GET", "?x", PORTAL_NOT_FOUND, true, false},
        {"GET", "api/hello", PORTAL_NOT_FOUND, true, false},
        {"GET", "*", PORTAL_NOT_FOUND, true, false},
        {"GET", "http://sumi.local/api/hello", PORTAL_NOT_FOUND, true, false},
        /* Letter case counts in paths, so this is a file of the bundle, which has none such. */
        {"GET", "/API/hello", PORTAL_STATIC, false, false},
        {"GET", "/apix", PORTAL_STATIC, false, false},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        portal_route_t r = portal_route(portal_method(cases[i].method), cases[i].target,
                                        strlen(cases[i].target));
        if (r.handler != cases[i].handler)
            printf("%s %s gives %d\n", cases[i].method, cases[i].target, r.handler);
        CHECK_EQ(r.handler, cases[i].handler);
        CHECK_EQ(r.session, cases[i].session);
        CHECK_EQ(r.websocket, cases[i].websocket);
    }

    static const char target[] = "/api/move?from=/a%20b&to=/c";
    portal_route_t r = portal_route(PORTAL_POST, target, strlen(target));
    CHECK_EQ(r.path_size, 9);
    CHECK(!memcmp(r.path, "/api/move", 9));
    CHECK_EQ(r.query_size, strlen("from=/a%20b&to=/c"));
    CHECK(!memcmp(r.query, "from=/a%20b&to=/c", r.query_size));
    r = portal_route(PORTAL_GET, "/api/status", 11);
    CHECK_EQ(r.query_size, 0);
    r = portal_route(PORTAL_GET, "/api/status?", 12);
    CHECK_EQ(r.handler, PORTAL_STATUS);
    CHECK_EQ(r.query_size, 0);
    r = portal_route(PORTAL_GET, NULL, 5);
    CHECK_EQ(r.handler, PORTAL_NOT_FOUND);

    CHECK_EQ(portal_method("GET"), PORTAL_GET);
    CHECK_EQ(portal_method("DELETE"), PORTAL_DELETE);
    CHECK_EQ(portal_method("get"), PORTAL_OTHER_METHOD);
    CHECK_EQ(portal_method("HEAD"), PORTAL_OTHER_METHOD);
    CHECK_EQ(portal_method(NULL), PORTAL_OTHER_METHOD);
}

/* --- Host and Origin --- */

static bool host(const char *h)
{
    return portal_host_ok(h, h ? strlen(h) : 0, ip);
}

static void hosts(void)
{
    CHECK(host("192.168.1.23"));
    CHECK(host("192.168.1.23:80"));
    CHECK(host("sumi.local"));
    CHECK(host("SUMI.Local"));
    CHECK(!host(NULL));
    CHECK(!host(""));
    CHECK(!host("192.168.1.24"));
    CHECK(!host("192.168.1.2"));
    CHECK(!host("192.168.1.230"));
    CHECK(!host("192.168.001.23"));
    CHECK(!host("192.168.1.23:8080"));
    CHECK(!host("192.168.1.23:"));
    CHECK(!host("192.168.1.23:80:80"));
    CHECK(!host("192.168.1.23."));
    CHECK(!host(" 192.168.1.23"));
    CHECK(!host("3232235799"));
    CHECK(!host("evil.example"));
    CHECK(!host("sumi.local.evil.example"));
    CHECK(!host("sumi.local."));
    CHECK(!host("sumi.local:81"));
    CHECK(!host("xsumi.local"));
    CHECK(!portal_host_ok("192.168.1.23\0", 13, ip));
    CHECK(portal_host_ok("sumi.local:80x", 10, ip));
    CHECK(portal_host_ok("0.0.0.0", 7, 0));
    CHECK(portal_host_ok("255.255.255.255:80", 18, 0xffffffffu));
}

static bool named(const char *h, const char *name)
{
    return portal_host_ok_named(h, h ? strlen(h) : 0, ip, name);
}

/* After another device took sumi.local, only the name this one holds passes. */
static void named_hosts(void)
{
    CHECK(named("sumi-2.local", "sumi-2.local"));
    CHECK(named("SUMI-2.LOCAL", "sumi-2.local"));
    CHECK(named("Sumi-2.Local", "sumi-2.local"));
    CHECK(named("192.168.1.23", "sumi-2.local"));
    CHECK(named("192.168.1.23:80", "sumi-2.local"));
    CHECK(!named("sumi.local", "sumi-2.local"));
    CHECK(!named("sumi-3.local", "sumi-2.local"));
    CHECK(!named("sumi-2.local:80", "sumi-2.local"));
    CHECK(!named("sumi-2.local.", "sumi-2.local"));
    CHECK(!named("sumi-2.loca", "sumi-2.local"));
    CHECK(!named("xsumi-2.local", "sumi-2.local"));
    CHECK(!named("", "sumi-2.local"));
    CHECK(!named(NULL, "sumi-2.local"));
    CHECK(!named("192.168.1.24", "sumi-2.local"));
    CHECK(named("sumi.local", "sumi.local"));
    /* No name held: the address alone. */
    CHECK(!named("sumi.local", NULL));
    CHECK(!named("sumi.local", ""));
    CHECK(!named("", ""));
    CHECK(named("192.168.1.23", NULL));
    CHECK(named("192.168.1.23:80", ""));
    CHECK(!portal_host_ok_named("sumi-2.local\0", 13, ip, "sumi-2.local"));
}

static bool origin(const char *method, bool websocket, const char *o, const char *h, bool bearer)
{
    return portal_origin_ok(portal_method(method), websocket, o, o ? strlen(o) : 0, h,
                            h ? strlen(h) : 0, bearer);
}

static void origins(void)
{
    static const char *const writes[] = {"POST", "PUT", "DELETE", "PATCH"};
    for (int i = 0; i < 4; i++) {
        const char *m = writes[i];
        /* The same origin, with and without a token. */
        CHECK(origin(m, false, "http://192.168.1.23", "192.168.1.23", false));
        CHECK(origin(m, false, "http://192.168.1.23", "192.168.1.23", true));
        CHECK(origin(m, false, "http://sumi.local", "sumi.local", false));
        CHECK(origin(m, false, "http://192.168.1.23:80", "192.168.1.23:80", false));
        /* Another one, with or without a token. */
        CHECK(!origin(m, false, "http://evil.example", "192.168.1.23", false));
        CHECK(!origin(m, false, "http://evil.example", "192.168.1.23", true));
        CHECK(!origin(m, false, "null", "192.168.1.23", true));
        CHECK(!origin(m, false, "", "192.168.1.23", true));
        CHECK(!origin(m, false, "https://192.168.1.23", "192.168.1.23", false));
        CHECK(!origin(m, false, "http://192.168.1.23/", "192.168.1.23", false));
        CHECK(!origin(m, false, "http://192.168.1.2", "192.168.1.23", false));
        CHECK(!origin(m, false, "http://192.168.1.234", "192.168.1.23", false));
        CHECK(!origin(m, false, "HTTP://192.168.1.23", "192.168.1.23", false));
        CHECK(!origin(m, false, "http://sumi.local", "192.168.1.23", false));
        /* Exactly http:// and the Host, so the port has to agree too. */
        CHECK(!origin(m, false, "http://192.168.1.23", "192.168.1.23:80", false));
        CHECK(!origin(m, false, "http://192.168.1.23:80", "192.168.1.23", false));
        /* None: only with a bearer token. */
        CHECK(!origin(m, false, NULL, "192.168.1.23", false));
        CHECK(origin(m, false, NULL, "192.168.1.23", true));
        CHECK(!origin(m, false, "http://192.168.1.23", NULL, true));
    }
    /* A WebSocket upgrade is a GET that is checked like a write. */
    CHECK(portal_origin_for(true, PORTAL_POST, false, "https://sumi.local", 18, "sumi.local", 10, false));
    CHECK(!portal_origin_for(true, PORTAL_POST, false, "http://sumi.local", 17, "sumi.local", 10, false));
    CHECK(!portal_origin_for(true, PORTAL_GET, true, "https://else.local", 18, "sumi.local", 10, false));
    CHECK(origin("GET", true, "http://192.168.1.23", "192.168.1.23", false));
    CHECK(!origin("GET", true, "http://evil.example", "192.168.1.23", false));
    CHECK(!origin("GET", true, NULL, "192.168.1.23", false));
    CHECK(origin("GET", true, NULL, "192.168.1.23", true));
    /* Pairing may come without an Origin, every other route may not. */
    portal_route_t pair = portal_route(PORTAL_POST, "/api/pair", 9);
    CHECK(pair.no_origin);
    CHECK(origin("POST", false, NULL, "192.168.1.23", pair.no_origin));
    CHECK(!origin("POST", false, "http://evil.example", "192.168.1.23", pair.no_origin));
    static const char *const others[] = {"/api/logout", "/api/logout-all", "/api/folder",
                                         "/api/move", "/api/dev/system"};
    for (int i = 0; i < 5; i++)
        CHECK(!portal_route(PORTAL_POST, others[i], strlen(others[i])).no_origin);
    CHECK(!portal_route(PORTAL_PUT, "/api/file", 9).no_origin);
    CHECK(!portal_route(PORTAL_GET, "/api/screen", 11).no_origin);
    /* Any other GET passes whatever it says. */
    CHECK(origin("GET", false, "http://evil.example", "192.168.1.23", false));
    CHECK(origin("GET", false, NULL, "192.168.1.23", false));
}

/* --- Tokens in headers --- */

#define TOKEN "0123456789abcdef0123456789abcdef"

static bool bearer(const char *h, char token[33])
{
    return portal_bearer(h, strlen(h), token);
}

static bool cookie(const char *h, char token[33])
{
    return portal_cookie(h, strlen(h), token);
}

static void tokens(void)
{
    char t[33];
    CHECK(bearer("Bearer " TOKEN, t) && !strcmp(t, TOKEN));
    CHECK(bearer("bearer " TOKEN, t) && !strcmp(t, TOKEN));
    CHECK(bearer("BEARER   " TOKEN "  ", t) && !strcmp(t, TOKEN));
    CHECK(bearer("Bearer\t" TOKEN, t));
    CHECK(!bearer("Bearer" TOKEN, t));
    CHECK(!bearer("Basic " TOKEN, t));
    CHECK(!bearer("Bearer ", t));
    CHECK(!bearer("Bearer " TOKEN "0", t));
    CHECK(!bearer("Bearer " TOKEN " x", t));
    CHECK(!bearer("Bearer 0123456789ABCDEF0123456789abcdef", t));
    CHECK(!bearer("Bearer 0123456789abcdeg0123456789abcdef", t));
    CHECK(!bearer("", t));
    CHECK(!portal_bearer(NULL, 40, t));
    CHECK(!portal_bearer("Bearer " TOKEN, 38, t));
    CHECK(!portal_bearer("Bearer " TOKEN "\0", 40, t));

    CHECK(cookie("sumi=" TOKEN, t) && !strcmp(t, TOKEN));
    CHECK(cookie("theme=dark; sumi=" TOKEN "; lang=pl", t) && !strcmp(t, TOKEN));
    CHECK(cookie("theme=dark;sumi=" TOKEN, t));
    CHECK(cookie(" sumi = " TOKEN " ", t));
    CHECK(cookie("xsumi=nope; sumi=" TOKEN, t));
    CHECK(!cookie("xsumi=" TOKEN, t));
    CHECK(!cookie("sumix=" TOKEN, t));
    CHECK(!cookie("Sumi=" TOKEN, t));
    CHECK(!cookie("sumi", t));
    CHECK(!cookie("sumi=", t));
    CHECK(!cookie("sumi=\"" TOKEN "\"", t));
    CHECK(!cookie("theme=sumi=" TOKEN, t));
    CHECK(!cookie("", t));
    CHECK(!cookie(";;;", t));
    /* The first sumi counts, even when a later one would pass. */
    CHECK(!cookie("sumi=bad; sumi=" TOKEN, t));
    CHECK(cookie("sumi=" TOKEN "; sumi=bad", t));
    CHECK(!portal_cookie(NULL, 10, t));
}

/* --- Paths --- */

static bool path(const char *p)
{
    return portal_path_ok(p, strlen(p));
}

static void paths(void)
{
    CHECK(path("/"));
    CHECK(path("/notes"));
    CHECK(path("/notes/weekend.txt"));
    CHECK(path("/a b/.hidden/x..y/..."));
    CHECK(path("/Łódź nocą.bmp"));
    CHECK(path("/\xf0\x9f\x98\x80"));
    CHECK(path("/a:b*?"));

    CHECK(!path(""));
    CHECK(!portal_path_ok(NULL, 3));
    CHECK(!path("notes"));
    CHECK(!path("//"));
    CHECK(!path("/notes/"));
    CHECK(!path("/notes//a"));
    CHECK(!path("//notes"));
    CHECK(!path("/."));
    CHECK(!path("/./a"));
    CHECK(!path("/a/."));
    CHECK(!path("/.."));
    CHECK(!path("/a/../b"));
    CHECK(!path("/a/.."));
    CHECK(!path("/a\\b"));
    CHECK(!path("\\a"));
    CHECK(!portal_path_ok("/a\0b", 4));
    CHECK(!path("/a\x01"));
    CHECK(!path("/a\x1f"));
    CHECK(!path("/a\nb"));
    CHECK(!path("/a\x7f"));
    CHECK(!path("/a\xc2\x80"));
    CHECK(!path("/a\xc2\x9f"));
    CHECK(path("/a\xc2\xa0"));
    /* Not UTF-8: a lone continuation, a cut sequence, overlong forms, surrogates, past U+10FFFF. */
    CHECK(!path("/a\x80"));
    CHECK(!path("/a\xc3"));
    CHECK(!path("/\xe2\x82"));
    CHECK(!path("/\xc0\xaf"));
    CHECK(!path("/\xc1\x81"));
    CHECK(!path("/\xe0\x80\xaf"));
    CHECK(!path("/\xed\xa0\x80"));
    CHECK(!path("/\xf4\x90\x80\x80"));
    CHECK(!path("/\xf8\x88\x80\x80\x80"));
    CHECK(!path("/\xff"));

    /* 255 bytes pass, 256 do not. */
    char longest[300];
    longest[0] = '/';
    memset(longest + 1, 'a', sizeof longest - 1);
    CHECK(portal_path_ok(longest, 255));
    CHECK(!portal_path_ok(longest, 256));
    for (int i = 50; i < 255; i += 50)
        longest[i] = '/';
    CHECK(portal_path_ok(longest, 255));
    CHECK(!portal_path_ok(longest, 251)); /* Ends with '/'. */
}

static bool owned(const char *p)
{
    CHECK(path(p));
    return portal_path_owned(p, strlen(p));
}

static void owned_paths(void)
{
    CHECK(owned("/"));
    CHECK(owned("/vPn. . /wg0.conf"));
    CHECK(portal_vpn_root("VPN", 3));
    CHECK(portal_vpn_root("vpn~1234. ", 10));
    CHECK(portal_vpn_root("VpN~1/client.ovpn", 17));
    CHECK(!portal_vpn_root("vpn-data", 8));
    CHECK(!portal_vpn_root("vpn~a", 5));
    CHECK(!owned("/notes/vpn"));
    CHECK(owned("/sumios-test"));
    CHECK(owned("/sumios-test/good/sumios-1.0.0.update"));
    CHECK(owned("/sumios-0.1.0-alpha.3.update"));
    CHECK(owned("/SUMIOS-TEST/x"));
    CHECK(owned("/SuMiOs-0.1.0.update"));
    CHECK(owned("/sumios"));
    CHECK(owned("/sumios. "));
    CHECK(owned("/sumios-test. . "));
    /* Short names reach the same folders. */
    CHECK(owned("/SUMIOS~1"));
    CHECK(owned("/SUMIOS~1/x.txt"));
    CHECK(owned("/sumios~2.upd"));
    CHECK(owned("/ABC~9"));

    CHECK(!owned("/notes"));
    CHECK(!owned("/notes/sumios-test"));
    CHECK(!owned("/drawings/sumios-0.1.0.update"));
    CHECK(!owned("/sumio"));
    CHECK(!owned("/sumi"));
    CHECK(!owned("/ sumios-test"));
    CHECK(!owned("/my sumios"));
    CHECK(!owned("/a~b"));
    CHECK(!owned("/a~"));
    CHECK(!owned("/notes/A~1"));
}

/* --- Query strings --- */

static portal_query_t query(const char *q, const char *name, char *out, size_t size)
{
    size_t n = 99;
    portal_query_t r = portal_query(q, strlen(q), name, out, size, &n);
    if (r == PORTAL_QUERY_OK)
        CHECK_EQ(n, strlen(out));
    return r;
}

static void queries(void)
{
    char out[PORTAL_PATH_MAX + 1];
    const size_t size = sizeof out;
    CHECK_EQ(query("path=/notes", "path", out, size), PORTAL_QUERY_OK);
    CHECK(!strcmp(out, "/notes"));
    CHECK_EQ(query("path=/a%20b&download=1", "download", out, size), PORTAL_QUERY_OK);
    CHECK(!strcmp(out, "1"));
    CHECK_EQ(query("path=/a%20b&download=1", "path", out, size), PORTAL_QUERY_OK);
    CHECK(!strcmp(out, "/a b"));
    CHECK_EQ(query("from=%2Fa%2fb&to=%C5%81%C3%B3d%C5%BA", "to", out, size), PORTAL_QUERY_OK);
    CHECK(!strcmp(out, "Łódź"));
    CHECK_EQ(query("from=%2Fa%2fb&to=x", "from", out, size), PORTAL_QUERY_OK);
    CHECK(!strcmp(out, "/a/b"));
    CHECK_EQ(query("path=/a+b%2Bc", "path", out, size), PORTAL_QUERY_OK);
    CHECK(!strcmp(out, "/a b+c"));
    CHECK_EQ(query("path=", "path", out, size), PORTAL_QUERY_OK);
    CHECK(!strcmp(out, ""));
    CHECK_EQ(query("download&path=/x", "download", out, size), PORTAL_QUERY_OK);
    CHECK(!strcmp(out, ""));
    CHECK_EQ(query("p=1&path=/x=y", "path", out, size), PORTAL_QUERY_OK);
    CHECK(!strcmp(out, "/x=y"));
    CHECK_EQ(query("&&path=/x&", "path", out, size), PORTAL_QUERY_OK);
    CHECK(!strcmp(out, "/x"));

    CHECK_EQ(query("", "path", out, size), PORTAL_QUERY_MISSING);
    CHECK_EQ(query("pathx=/a&xpath=/b&Path=/c", "path", out, size), PORTAL_QUERY_MISSING);
    CHECK_EQ(query("p%61th=/a", "path", out, size), PORTAL_QUERY_MISSING);
    CHECK_EQ(portal_query(NULL, 5, "path", out, size, &(size_t){0}), PORTAL_QUERY_MISSING);

    /* %00, broken escapes and two of one name. */
    CHECK_EQ(query("path=/a%00b", "path", out, size), PORTAL_QUERY_BAD);
    CHECK_EQ(query("path=/a%", "path", out, size), PORTAL_QUERY_BAD);
    CHECK_EQ(query("path=/a%4", "path", out, size), PORTAL_QUERY_BAD);
    CHECK_EQ(query("path=/a%4&x=1", "path", out, size), PORTAL_QUERY_BAD);
    CHECK_EQ(query("path=/a%G1", "path", out, size), PORTAL_QUERY_BAD);
    CHECK_EQ(query("path=/a%1G", "path", out, size), PORTAL_QUERY_BAD);
    CHECK_EQ(query("path=/a%%41", "path", out, size), PORTAL_QUERY_BAD);
    CHECK_EQ(query("path=/a&path=/b", "path", out, size), PORTAL_QUERY_BAD);
    CHECK_EQ(query("path&path=/b", "path", out, size), PORTAL_QUERY_BAD);
    CHECK_EQ(portal_query("path=/a\0b", 9, "path", out, size, &(size_t){0}), PORTAL_QUERY_BAD);
    /* Only the asked-for parameter is decoded. */
    CHECK_EQ(query("x=%zz&path=/a", "path", out, size), PORTAL_QUERY_OK);

    /* Too long for the buffer, counted after decoding, with room for the zero. */
    char q[1200] = "path=/";
    memset(q + 6, 'a', 254);
    q[260] = 0;
    CHECK_EQ(query(q, "path", out, size), PORTAL_QUERY_OK);
    CHECK_EQ(strlen(out), 255);
    CHECK(portal_path_ok(out, 255));
    strcat(q, "a");
    CHECK_EQ(query(q, "path", out, size), PORTAL_QUERY_BAD);
    strcpy(q, "path=/");
    for (int i = 0; i < 254; i++)
        strcat(q, "%61");
    CHECK_EQ(query(q, "path", out, size), PORTAL_QUERY_OK);
    CHECK_EQ(strlen(out), 255);
    strcat(q, "%61");
    CHECK_EQ(query(q, "path", out, size), PORTAL_QUERY_BAD);
    CHECK_EQ(query("path=", "path", out, 0), PORTAL_QUERY_BAD);
    CHECK_EQ(query("path=", "path", out, 1), PORTAL_QUERY_OK);
    CHECK_EQ(query("path=a", "path", out, 1), PORTAL_QUERY_BAD);

    /* What is decoded still has to be a path. */
    CHECK_EQ(query("path=/a%2F..%2Fb", "path", out, size), PORTAL_QUERY_OK);
    CHECK(!path(out));
    CHECK_EQ(query("path=/a%0Ab", "path", out, size), PORTAL_QUERY_OK);
    CHECK(!path(out));
    CHECK_EQ(query("path=/a%5Cb", "path", out, size), PORTAL_QUERY_OK);
    CHECK(!path(out));
    CHECK_EQ(query("path=/a%FF", "path", out, size), PORTAL_QUERY_OK);
    CHECK(!path(out));
}

int main(void)
{
    routes();
    hosts();
    named_hosts();
    origins();
    tokens();
    paths();
    owned_paths();
    queries();
    TEST_END();
}
