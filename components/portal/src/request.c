#include "portal/request.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *path;
    portal_method_t method;
    portal_handler_t handler;
    bool session, websocket;
} route_t;

static const route_t routes[] = {
    {"/api/hello", PORTAL_GET, PORTAL_HELLO, false, false},
    {"/api/pair", PORTAL_POST, PORTAL_PAIR, false, false},
    {"/api/logout", PORTAL_POST, PORTAL_LOGOUT, true, false},
    {"/api/logout-all", PORTAL_POST, PORTAL_LOGOUT_ALL, true, false},
    {"/api/status", PORTAL_GET, PORTAL_STATUS, true, false},
    {"/api/time", PORTAL_POST, PORTAL_TIME, true, false},
    {"/api/apps", PORTAL_GET, PORTAL_APPS, true, false},
    {"/api/apps", PORTAL_POST, PORTAL_APPS, true, false},
    {"/api/extensions", PORTAL_GET, PORTAL_EXTENSIONS, true, false},
    {"/api/settings", PORTAL_GET, PORTAL_SETTINGS, true, false},
    {"/api/settings", PORTAL_POST, PORTAL_SETTINGS, true, false},
    {"/api/service", PORTAL_POST, PORTAL_SERVICE, true, false},
    {"/api/networks", PORTAL_GET, PORTAL_NETWORKS, true, false},
    {"/api/networks", PORTAL_POST, PORTAL_NETWORKS, true, false},
    {"/api/networks", PORTAL_DELETE, PORTAL_NETWORKS, true, false},
    {"/api/store", PORTAL_GET, PORTAL_STORE, true, false},
    {"/api/store", PORTAL_POST, PORTAL_STORE, true, false},
    {"/api/store/package", PORTAL_PUT, PORTAL_STORE_PACKAGE, true, false},
    {"/api/files", PORTAL_GET, PORTAL_FILES, true, false},
    {"/api/file", PORTAL_GET, PORTAL_FILE_GET, true, false},
    {"/api/file", PORTAL_PUT, PORTAL_FILE_PUT, true, false},
    {"/api/file", PORTAL_DELETE, PORTAL_FILE_DELETE, true, false},
    {"/api/folder", PORTAL_POST, PORTAL_FOLDER, true, false},
    {"/api/move", PORTAL_POST, PORTAL_MOVE, true, false},
    {"/api/screen", PORTAL_GET, PORTAL_SCREEN, true, true},
    {"/api/dev", PORTAL_GET, PORTAL_DEV, true, false},
    {"/api/dev/system", PORTAL_POST, PORTAL_DEV_SYSTEM, true, false},
    {"/api/log", PORTAL_GET, PORTAL_LOG, true, true},
};

portal_method_t portal_method(const char *name)
{
    static const char *const names[] = {"GET", "POST", "PUT", "DELETE"};
    for (int i = 0; name && i < 4; i++)
        if (!strcmp(name, names[i]))
            return (portal_method_t)i;
    return PORTAL_OTHER_METHOD;
}

static bool same(const char *a, size_t size, const char *b)
{
    return strlen(b) == size && !memcmp(a, b, size);
}

portal_route_t portal_route(portal_method_t method, const char *target, size_t size)
{
    portal_route_t r = {.handler = PORTAL_NOT_FOUND, .session = true, .path = target, .query = ""};
    if (!target)
        size = 0;
    const char *mark = size ? memchr(target, '?', size) : NULL;
    r.path_size = mark ? (size_t)(mark - target) : size;
    if (mark) {
        r.query = mark + 1;
        r.query_size = size - r.path_size - 1;
    }
    if (!r.path_size || target[0] != '/')
        return r;

    bool api =
        (r.path_size >= 5 && !memcmp(target, "/api/", 5)) || same(target, r.path_size, "/api");
    if (!api) {
        r.handler = method == PORTAL_GET ? PORTAL_STATIC : PORTAL_NO_METHOD;
        r.session = false;
        return r;
    }
    for (size_t i = 0; i < sizeof routes / sizeof *routes; i++) {
        const route_t *e = &routes[i];
        if (!same(target, r.path_size, e->path))
            continue;
        r.handler = PORTAL_NO_METHOD;
        if (e->method == method) {
            r.handler = e->handler;
            r.session = e->session;
            r.websocket = e->websocket;
            r.no_origin = e->handler == PORTAL_PAIR;
            return r;
        }
    }
    return r;
}

static uint8_t lower(uint8_t c)
{
    return c >= 'A' && c <= 'Z' ? (uint8_t)(c + 32) : c;
}

static bool same_folded(const char *a, size_t size, const char *b)
{
    if (strlen(b) != size)
        return false;
    for (size_t i = 0; i < size; i++)
        if (lower((uint8_t)a[i]) != (uint8_t)b[i])
            return false;
    return true;
}

bool portal_host_ok_named(const char *host, size_t host_size, uint32_t address, const char *name)
{
    if (!host)
        return false;
    if (name && *name && same_folded(host, host_size, name))
        return true;
    /* The address as a.b.c.d is written once and compared byte for byte, so leading zeros, other
     * ports and any other spelling of it do not pass. */
    char ip[24];
    int n = snprintf(ip, sizeof ip, "%u.%u.%u.%u", (unsigned)(address >> 24),
                     (unsigned)(address >> 16 & 255), (unsigned)(address >> 8 & 255),
                     (unsigned)(address & 255));
    if (same(host, host_size, ip))
        return true;
    memcpy(ip + n, ":80", 4);
    return same(host, host_size, ip);
}

bool portal_host_ok(const char *host, size_t host_size, uint32_t address)
{
    return portal_host_ok_named(host, host_size, address, "sumi.local");
}

bool portal_origin_ok(portal_method_t method, bool websocket, const char *origin,
                      size_t origin_size, const char *host, size_t host_size, bool without)
{
    return portal_origin_for(false, method, websocket, origin, origin_size, host, host_size, without);
}

bool portal_origin_for(bool https, portal_method_t method, bool websocket, const char *origin,
                       size_t origin_size, const char *host, size_t host_size, bool without)
{
    if (method == PORTAL_GET && !websocket)
        return true;
    if (!origin)
        return without;
    size_t n = https ? 8 : 7;
    return host && origin_size >= n && origin_size - n == host_size &&
           !memcmp(origin, https ? "https://" : "http://", n) &&
           !memcmp(origin + n, host, host_size);
}

static bool take_token(const char *from, size_t size, char token[PORTAL_TOKEN_HEX + 1])
{
    if (size != PORTAL_TOKEN_HEX)
        return false;
    for (size_t i = 0; i < size; i++) {
        uint8_t c = (uint8_t)from[i];
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f'))
            return false;
    }
    memcpy(token, from, PORTAL_TOKEN_HEX);
    token[PORTAL_TOKEN_HEX] = 0;
    return true;
}

static bool blank(uint8_t c)
{
    return c == ' ' || c == '\t';
}

bool portal_bearer(const char *header, size_t size, char token[PORTAL_TOKEN_HEX + 1])
{
    if (!header || size < 7)
        return false;
    /* The scheme has any letter case, then at least one space. */
    if (!same_folded(header, 6, "bearer") || !blank((uint8_t)header[6]))
        return false;
    size_t at = 7, end = size;
    while (at < end && blank((uint8_t)header[at]))
        at++;
    while (end > at && blank((uint8_t)header[end - 1]))
        end--;
    return take_token(header + at, end - at, token);
}

bool portal_cookie(const char *header, size_t size, char token[PORTAL_TOKEN_HEX + 1])
{
    if (!header)
        return false;
    for (size_t at = 0; at < size;) {
        const char *semi = memchr(header + at, ';', size - at);
        size_t end = semi ? (size_t)(semi - header) : size;
        size_t a = at, b = end;
        while (a < b && blank((uint8_t)header[a]))
            a++;
        while (b > a && blank((uint8_t)header[b - 1]))
            b--;
        const char *eq = memchr(header + a, '=', b - a);
        if (eq) {
            size_t name_end = (size_t)(eq - header);
            while (name_end > a && blank((uint8_t)header[name_end - 1]))
                name_end--;
            if (same(header + a, name_end - a, "sumi")) {
                size_t v = (size_t)(eq - header) + 1;
                while (v < b && blank((uint8_t)header[v]))
                    v++;
                return take_token(header + v, b - v, token);
            }
        }
        at = end + 1;
    }
    return false;
}
