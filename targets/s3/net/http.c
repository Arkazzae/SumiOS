/* A bounded HTTP/1.1 endpoint on the cable. Share the Portal's parser,
 * Host, Origin and session checks. Each connection carries one request. */
#include "internal.h"
#include "../civil.h"
#include "portal/json.h"
#include "portal/request.h"
#include "portal/private.h"
#include "../svc/settings.h"
#include "../vault.h"
#include "s3_page.h"
#include "sumios/connect.h"
#include <stdio.h>
#include <strings.h>

static unsigned seconds(void)
{
    int64_t now = s3_wall_utc();
    return now > 0 ? now / 1000000 : 0;
}

void http_cancel(http_t *h)
{
    if (h->file)
        os_close(h->file); /* A temporary chain has no public directory entry. */
    h->file = NULL;
    /* Part of an account that will not be saved. */
    if (h->state == SERVICE)
        vault_wipe(h->bytes, h->used);
}

static void reply(http_t *h, const char *status, const char *type, unsigned size, const char *extra)
{
    int len = snprintf((char *)h->bytes, HEADER,
        "HTTP/1.1 %s\r\nConnection: close\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
        "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
        "Referrer-Policy: no-referrer\r\nX-Frame-Options: DENY\r\n%s\r\n",
        status, type, size + (unsigned)h->file_left, extra);
    h->state = REPLY;
    h->at = HEADER;
    h->left = 0;
    if (len <= 0 || len >= HEADER || size > BODY)
        return;
    h->at -= len;
    memmove(h->bytes + h->at, h->bytes, len);
    h->left = len + size;
}

static void json(http_t *h, const char *status, unsigned size, const char *extra)
{
    reply(h, status, "application/json", size, extra);
}

static void error(http_t *h, const char *status, const char *word)
{
    http_cancel(h);
    h->file_left = 0;
    json(h, status, portal_json_error(h->bytes + HEADER, BODY, word), "");
}

static void invalid(http_t *h)
{
    error(h, "400 Bad Request", "bad_request");
}

static void storage_error(http_t *h)
{
    switch (os_error()) {
    case OS_NO_CARD: error(h, "503 Unavailable", "card"); break;
    case OS_NOT_FOUND: error(h, "404 Not Found", "missing"); break;
    case OS_EXISTS: error(h, "409 Conflict", "exists"); break;
    case OS_FULL: error(h, "507 Insufficient Storage", "full"); break;
    default: error(h, "500 Internal Server Error", "io"); break;
    }
}

static void pair(s3_net_t *net, http_t *h)
{
    char code[PORTAL_CODE_MAX + 1], token[PORTAL_TOKEN_HEX + 1], extra[128];
    size_t size = 0;
    if (!portal_read_code(h->bytes, h->used, code, &size)) {
        if (!portal_json_is_object(h->bytes, h->used)) {
            invalid(h);
            return;
        }
        size = 0;
    }
    uint32_t wait = 0;
    portal_pair_t result = portal_auth_pair(&net->auth, USB_PEER, code, size, net->now / 1000,
        seconds() / 86400, h->agent, strlen(h->agent), token, &wait);
    if (net->failed)
        return; /* No reply if the hardware random source failed. */
    if (result == PORTAL_LOCKED) {
        snprintf(extra, sizeof extra, "Retry-After: %u\r\n", (unsigned)wait);
        json(h, "429 Too Many Requests", portal_json_error(h->bytes + HEADER, BODY, "wait"), extra);
    } else if (result == PORTAL_WRONG_CODE) {
        error(h, "401 Unauthorized", "code");
    } else {
        snprintf(extra, sizeof extra, "Set-Cookie: sumi=%s; HttpOnly; SameSite=Strict; Path=/\r\n", token);
        int n = snprintf((char *)h->bytes + HEADER, BODY, "{\"token\":\"%s\"}", token);
        json(h, "200 OK", n, extra);
    }
}

static void entry(portal_json_t *w, const os_entry_t *e)
{
    portal_json_object(w);
    portal_json_key(w, "name");
    portal_json_string(w, e->name);
    portal_json_key(w, "dir");
    portal_json_bool(w, e->folder);
    portal_json_key(w, "size");
    portal_json_int(w, e->size);
    portal_json_key(w, "time");
    portal_json_int(w, e->changed);
    portal_json_close(w);
}

static bool decimal(const char *s, unsigned *out)
{
    if (!s || !*s)
        return false;
    unsigned x = 0;
    for (; *s; ++s) {
        unsigned digit = *s - '0';
        if (digit > 9 || x > (UINT32_MAX - digit) / 10)
            return false;
        x = x * 10 + digit;
    }
    *out = x;
    return true;
}

static void list(http_t *h, const portal_route_t *r)
{
    char page[12];
    unsigned skip = 0;
    size_t size;
    portal_query_t q = portal_query(r->query, r->query_size, "after", page, sizeof page, &size);
    if (q == PORTAL_QUERY_BAD || (q == PORTAL_QUERY_OK && !decimal(page, &skip))) {
        invalid(h);
        return;
    }
    os_folder_t *folder = os_folder_open(h->path);
    if (!folder) {
        storage_error(h);
        return;
    }
    portal_json_t w;
    portal_json_start(&w, h->bytes + HEADER, BODY);
    portal_json_object(&w);
    portal_json_key(&w, "entries");
    portal_json_array(&w);
    unsigned count = 0, pos = 0;
    os_entry_t e;
    bool more = false;
    while (os_folder_next(folder, &e)) {
        if (pos++ < skip)
            continue;
        if (h->path[1] == 0 && (chat_filename(e.name) || portal_vpn_root(e.name, strlen(e.name))))
            continue;
        if (count == 20) {
            more = true;
            break;
        }
        entry(&w, &e);
        ++count;
    }
    os_error_t result = os_error();
    os_folder_close(folder);
    if (result != OS_OK) {
        error(h, "500 Internal Server Error", "io");
        return;
    }
    portal_json_close(&w);
    if (more) {
        portal_json_key(&w, "next");
        portal_json_int(&w, pos - 1);
    }
    portal_json_close(&w);
    size_t n = portal_json_end(&w);
    if (!n)
        error(h, "507 Insufficient Storage", "full");
    else
        json(h, "200 OK", n, "");
}

_Static_assert(SETTINGS_ROOM <= HEADER + BODY, "the Portal's forms work in one connection");

/* The answer of settings.h, or its error in the words of the full Portal. */
static void settled(http_t *h, int n, bool is_json)
{
    if (n >= 0) {
        reply(h, "200 OK", is_json ? "application/json" : "application/octet-stream", n, "");
        return;
    }
    portal_json_t w;
    portal_json_start(&w, h->bytes + HEADER, BODY);
    portal_json_object(&w);
    portal_json_key(&w, "error");
    portal_json_string(&w, "service");
    portal_json_key(&w, "code");
    portal_json_int(&w, n);
    portal_json_close(&w);
    json(h, "409 Conflict", portal_json_end(&w), "");
}

/* The accounts are on the card, and without one a form would look empty. */
static bool card(http_t *h)
{
    os_entry_t e;
    if (os_look("/", &e) || os_error() != OS_NO_CARD)
        return true;
    storage_error(h);
    return false;
}

static void files(http_t *h, const portal_route_t *r, bool length)
{
    size_t n = 0;
    if (portal_query(r->query, r->query_size, "path", h->path, sizeof h->path, &n) != PORTAL_QUERY_OK ||
        !portal_path_ok(h->path, n) || chat_path(h->path) || portal_vpn_root(h->path + 1, n - 1)) {
        error(h, "400 Bad Request", "path");
        return;
    }
    if (r->handler == PORTAL_FILES) {
        list(h, r);
        return;
    }
    os_entry_t e;
    if (r->handler == PORTAL_FILE_GET) {
        if (!os_look(h->path, &e)) {
            storage_error(h);
        } else if (e.folder) {
            error(h, "400 Bad Request", "path");
        } else if (!(h->file = os_open(h->path, OS_READ))) {
            storage_error(h);
        } else {
            h->file_left = e.size;
            reply(h, "200 OK", "application/octet-stream", 0, "Content-Disposition: attachment\r\n");
        }
        return;
    }
    if (!length) {
        error(h, "411 Length Required", "bad_request");
    } else if (portal_path_owned(h->path, n)) {
        error(h, "403 Forbidden", "path");
    } else if (os_look(h->path, &e)) {
        error(h, "409 Conflict", "exists");
    } else if (os_error() != OS_NOT_FOUND || !(h->file = s3_temp_open())) {
        storage_error(h);
    } else {
        h->state = UPLOAD;
        h->used = 0;
    }
}

static void finish_upload(http_t *h)
{
    bool ok = s3_temp_finish(h->file, h->path);
    h->file = NULL;
    if (!ok) {
        storage_error(h);
        return;
    }
    os_entry_t e;
    if (!os_look(h->path, &e) || e.size != h->expected) {
        error(h, "500 Internal Server Error", "io");
        return;
    }
    portal_json_t w;
    portal_json_start(&w, h->bytes + HEADER, BODY);
    entry(&w, &e);
    json(h, "200 OK", portal_json_end(&w), "");
}

/* Only parse complete CRLF lines. No transfer coding, folding, duplicate
 * credentials, or conflicting lengths on this connection. */
static char *line(char **cursor)
{
    char *start = *cursor;
    char *end = strchr(start, '\r');
    if (!end || end[1] != '\n')
        return NULL;
    *end = 0;
    *cursor = end + 2;
    return start;
}

static bool same(const char *s, const char *name)
{
    return !strncasecmp(s, name, strlen(name) + 1);
}

static void headers(s3_net_t *net, http_t *h)
{
    char *cursor = (char *)h->bytes, *method = line(&cursor);
    char *target = method ? strchr(method, ' ') : NULL;
    if (!target)
        return invalid(h);
    *target++ = 0;
    char *version = strchr(target, ' ');
    if (!version || strcmp(version, " HTTP/1.1"))
        return invalid(h);
    *version = 0;
    portal_method_t verb = portal_method(method);
    portal_route_t r = portal_route(verb, target, strlen(target));
    char *host = NULL, *origin = NULL, *auth = NULL, *cookie = NULL, *length = NULL;
    for (;;) {
        char *key = line(&cursor);
        if (!key)
            return invalid(h);
        if (!*key)
            break;
        char *value = strchr(key, ':');
        if (!value || key == value)
            return invalid(h);
        *value++ = 0;
        for (const char *k = key; *k; ++k)
            if (*k <= 32 || *k >= 127)
                return invalid(h);
        while (*value == ' ' || *value == '\t')
            ++value;
        char **slot = NULL;
        if (same(key, "Host")) slot = &host;
        else if (same(key, "Origin")) slot = &origin;
        else if (same(key, "Authorization")) slot = &auth;
        else if (same(key, "Cookie")) slot = &cookie;
        else if (same(key, "Content-Length")) slot = &length;
        else if (same(key, "Transfer-Encoding") || same(key, "Expect"))
            return invalid(h);
        else if (same(key, "User-Agent")) {
            size_t len = strnlen(value, sizeof h->agent - 1);
            memcpy(h->agent, value, len);
            h->agent[len] = 0;
        }
        if (slot) {
            if (*slot)
                return invalid(h);
            *slot = value;
        }
    }
    if (length && !decimal(length, &h->expected))
        return invalid(h);
    if (!host || !portal_host_ok_named(host, strlen(host), USB_ADDRESS, portal_mdns_held(&net->dns)))
        return error(h, "403 Forbidden", "host");
    char token[PORTAL_TOKEN_HEX + 1];
    bool bearer = auth && portal_bearer(auth, strlen(auth), token);
    if (!portal_origin_ok(verb, r.websocket, origin, origin ? strlen(origin) : 0, host, strlen(host),
                          bearer || r.no_origin))
        return error(h, "403 Forbidden", "origin");
    h->session = -1;
    if (bearer || (cookie && portal_cookie(cookie, strlen(cookie), token)))
        h->session = portal_auth_find(&net->auth, token, PORTAL_TOKEN_HEX, seconds() / 86400);
    if (r.session && h->session < 0)
        return error(h, "401 Unauthorized", "auth");
    if (h->session >= 0)
        memcpy(h->hash, net->auth.sessions[h->session].hash, sizeof h->hash);
    if (h->expected && r.handler != PORTAL_PAIR && r.handler != PORTAL_FILE_PUT &&
        r.handler != PORTAL_SERVICE)
        return invalid(h);

    char *body = (char *)h->bytes + HEADER;
    switch (r.handler) {
    case PORTAL_STATIC:
        if (strcmp(target, "/"))
            return error(h, "404 Not Found", "missing");
        h->page = page_html;
        h->file_left = sizeof page_html - 1;
        return reply(h, "200 OK", "text/html; charset=utf-8", 0,
            "Content-Security-Policy: default-src 'none'; script-src 'sha256-" PAGE_DIGEST
            "'; connect-src 'self'; style-src 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'\r\n");
    case PORTAL_HELLO: case PORTAL_STATUS: {
        int n = snprintf(body, BODY, "{\"name\":\"SumiOS\",\"language\":\"%.2s\","
            "\"version\":\"" PAGE_VERSION "\",\"paired\":%s,\"usb\":true,\"dev\":false,"
            "\"time\":%u,\"battery\":{\"percent\":%d}}",
            os_language(), h->session >= 0 ? "true" : "false", seconds(), net->battery);
        return json(h, "200 OK", n, "");
    }
    case PORTAL_PAIR:
        if (h->expected > 256)
            return invalid(h);
        h->state = PAIR;
        h->used = 0;
        return;
    case PORTAL_APPS:
        if (verb != PORTAL_GET) /* Opening an app is not here. */
            return error(h, "404 Not Found", "missing");
        if (card(h))
            settled(h, settings_apps(h->bytes, sizeof h->bytes, HEADER), true);
        return;
    case PORTAL_SERVICE:
        if (!h->expected)
            return invalid(h);
        if (h->expected >= SETTINGS_BODY)
            return settled(h, OS_TOO_LARGE, false);
        if (card(h)) {
            h->state = SERVICE;
            h->used = 0;
        }
        return;
    case PORTAL_LOGOUT: case PORTAL_LOGOUT_ALL:
        if (r.handler == PORTAL_LOGOUT_ALL)
            portal_auth_logout_all(&net->auth);
        else
            portal_auth_logout(&net->auth, h->session);
        h->session = -1;
        memcpy(body, "{}", 2);
        return json(h, "200 OK", 2, "Set-Cookie: sumi=; Max-Age=0; Path=/; HttpOnly; SameSite=Strict\r\n");
    case PORTAL_FILES: case PORTAL_FILE_GET: case PORTAL_FILE_PUT:
        return files(h, &r, length != NULL);
    default:
        return error(h, "404 Not Found", "missing");
    }
}

static bool current(s3_net_t *net, http_t *h)
{
    if (h->session < 0)
        return true;
    portal_session_t *s = &net->auth.sessions[h->session];
    return s->on && !memcmp(s->hash, h->hash, sizeof h->hash);
}

void http_input(s3_net_t *net, http_t *h, const uint8_t *data, unsigned size)
{
    if (h->state == HEADERS && !h->used)
        h->session = -1;
    while (size && h->state == HEADERS) {
        uint8_t c = *data++;
        --size;
        if (h->used >= REQUEST || (c < 32 && c != '\r' && c != '\n' && c != '\t') ||
            (c == '\n' && (!h->used || h->bytes[h->used - 1] != '\r')))
            return invalid(h);
        h->bytes[h->used++] = c;
        if (h->used >= 4 && !memcmp(h->bytes + h->used - 4, "\r\n\r\n", 4)) {
            h->bytes[h->used] = 0;
            headers(net, h);
        }
    }
    if (h->state == PAIR || h->state == UPLOAD || h->state == SERVICE) {
        if (size > h->expected - h->used)
            return invalid(h);
        if (h->state != PAIR && !current(net, h)) {
            h->session = -1;
            return error(h, "401 Unauthorized", "auth");
        }
        if (h->state == UPLOAD) {
            if (size && !os_write(h->file, data, size))
                return storage_error(h);
        } else {
            memcpy(h->bytes + h->used, data, size);
        }
        h->used += size;
        if (h->used == h->expected) {
            if (h->state == UPLOAD) {
                finish_upload(h);
            } else if (h->state == SERVICE) {
                bool is_json;
                int n = settings_call(h->bytes, sizeof h->bytes, h->used, HEADER, &is_json);
                settled(h, n, is_json);
            } else
                pair(net, h);
        }
    }
}

int http_output(s3_net_t *net, http_t *h, uint8_t *out, unsigned room)
{
    if (!current(net, h))
        return -1;
    unsigned n = h->left < room ? h->left : room;
    memcpy(out, h->bytes + h->at, n);
    h->left -= n;
    h->at += n;
    unsigned take = h->file_left < room - n ? h->file_left : room - n;
    if (take && h->page) {
        memcpy(out + n, h->page, take);
        h->page += take;
    } else if (take && os_read(h->file, out + n, take) != take) {
        return -1;
    }
    h->file_left -= take;
    if (!h->file_left)
        http_cancel(h);
    return n + take;
}
