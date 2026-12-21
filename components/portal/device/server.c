/* The HTTP server of the portal: the checks of section 1, pairing and sessions (2), the status (3),
 * the WebSockets (5), dev mode while it is off (6) and the web front (7). The files of section 4
 * are in card.c.
 *
 * esp_http_server runs every request in one task, so the buffers here are used by one request at a
 * time. Every route goes through one handler per method, and portal_route decides, so the server's
 * own 404 and 405 never answer: they would lack the contract's body and headers. */
#include <stdio.h>
#include <string.h>

#include "device.h"
#include "esp_log.h"
#include "esp_https_server.h"
#include "sumios/connect.h"
#include "esp_timer.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "portal/json.h"
#include "portal/path.h"
#include "portal/request.h"
#include "portal/web.h"
#ifdef SUMIOS_USB_PORTAL
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "portal/transport.h"

static atomic_bool usb_listening;
#endif

enum {
    HOST_MAX = 64,
    AGENT_MAX = 256,
    ORIGIN_MAX = 80,
    JSON_MAX = 1024,   /* Bodies of JSON requests, as section 1 says. */
    KEY_MAX = 128,     /* A key event from the browser. */
    CLOSE_TRY_AGAIN = 1013,
    WAIT_S = 3, /* The longest wait for the next piece of a request, and for a small body. */
};

static const char TAG[] = "portal";

httpd_handle_t portal_server;

/* --- Answers --- */

/* Whether the answer sent says yes, so that a small body left unread is read rather than the
 * connection closed. */
static bool agreed;

/* A cookie sent again on the first answer of a day, as section 2 says. Empty when none. One
 * request at a time, so it can live here until the answer is sent. */
static char cookie[128];

#define REPOSITORY "https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/"
#define POLICY(connect) "default-src 'self'; img-src 'self' blob: data:; style-src 'self' " \
                        "'unsafe-inline'; connect-src 'self' " REPOSITORY "sumios.json" connect \
                        "; frame-ancestors 'none'; base-uri 'none'; form-action 'self'"
static const char CSP[] = POLICY("");
#ifdef SUMIOS_USB_PORTAL
static const char CSP_USB[] = POLICY(" " REPOSITORY "store/");
#endif
static const char JSON_TYPE[] = "application/json; charset=utf-8";
/* As EXTENSION_HEADERS in tools/portal/extension.mjs. */
static const char SANDBOX[] =
    "sandbox allow-scripts; default-src 'none'; script-src 'self'; style-src 'self'; "
    "img-src 'self' data:; font-src 'self'; connect-src 'none'; frame-ancestors 'self'; "
    "base-uri 'none'; form-action 'none'";

static void response_headers(httpd_req_t *req, const char *policy)
{
    httpd_resp_set_hdr(req, "Content-Security-Policy", policy);
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
    if (cookie[0]) {
        if (portal_block->https && !strstr(cookie, "; Secure"))
            strcat(cookie, "; Secure");
        httpd_resp_set_hdr(req, "Set-Cookie", cookie);
    }
}

void http_sandboxed(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Content-Security-Policy", SANDBOX);
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "X-Frame-Options", "SAMEORIGIN");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
}

void http_headers(httpd_req_t *req)
{
    const char *policy = CSP;
#ifdef SUMIOS_USB_PORTAL
    if (portal_over_usb())
        policy = CSP_USB;
#endif
    response_headers(req, policy);
}

esp_err_t http_json(httpd_req_t *req, const char *status, const char *json, size_t size)
{
    agreed = status[0] == '2';
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, JSON_TYPE);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    http_headers(req);
    return httpd_resp_send(req, json, (ssize_t)size);
}

esp_err_t http_error(httpd_req_t *req, const char *status, const char *word)
{
    char json[40];
    return http_json(req, status, json, portal_json_error(json, sizeof json, word));
}

static esp_err_t not_found(httpd_req_t *req)
{
    static const char page[] = "<!doctype html><meta charset=\"utf-8\"><title>404</title>"
                               "<p>Not found.</p>\n";
    httpd_resp_set_status(req, "404 Not Found");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    http_headers(req);
    return httpd_resp_send(req, req->method == HTTP_HEAD ? NULL : page,
                           req->method == HTTP_HEAD ? 0 : (ssize_t)sizeof page - 1);
}

/* --- Requests --- */

/* Bytes of the body read so far, for the request being answered. */
static size_t taken;

int http_recv(httpd_req_t *req, void *out, size_t size)
{
    int n = httpd_req_recv(req, out, size);
    if (n > 0)
        taken += (size_t)n;
    return n;
}

/* A header into `out` with a zero, and its length; -1 when it is missing or does not fit. */
static int header(httpd_req_t *req, const char *name, char *out, size_t size)
{
    size_t n = httpd_req_get_hdr_value_len(req, name);
    if (!n || n >= size || httpd_req_get_hdr_value_str(req, name, out, size) != ESP_OK)
        return -1;
    return (int)n;
}

static portal_method_t method_of(int m)
{
    return m == HTTP_GET      ? PORTAL_GET
           : m == HTTP_POST   ? PORTAL_POST
           : m == HTTP_PUT    ? PORTAL_PUT
           : m == HTTP_DELETE ? PORTAL_DELETE
                              : PORTAL_OTHER_METHOD;
}

/* The one place of the Host check: the address, or the mDNS name held now. */
bool http_host_ok(const char *host, size_t size)
{
#ifdef SUMIOS_USB_PORTAL
    if (portal_over_usb() && (!atomic_load(&usb_listening) || !portal_usb_ready()))
        return false;
#endif
    char name[PORTAL_HOST_MAX + 1];
    portal_host_name(name);
    if (portal_block->https) {
        if (size >= 4 && !memcmp(host + size - 4, ":443", 4))
            size -= 4;
        if (memchr(host, ':', size))
            return false;
    }
    return portal_host_ok_named(host, size, portal_address_now(), name);
}

/* What the checks made of a request. */
typedef struct {
    portal_route_t route;
    portal_method_t method;
    int session; /* -1 for none. */
    char token[PORTAL_TOKEN_HEX + 1];
} ask_t;

/* The checks of section 1 and the session. False when they answered already. With `upgrade` the
 * request opens a WebSocket. */
static bool check(httpd_req_t *req, ask_t *a, bool upgrade, esp_err_t *answered)
{
    char *value = portal_block->value;
    const size_t value_size = sizeof portal_block->value;
    char host[HOST_MAX], origin[ORIGIN_MAX];
    cookie[0] = 0;
    a->session = -1;
    int host_size = header(req, "Host", host, sizeof host);
    if (host_size < 0 || !http_host_ok(host, (size_t)host_size)) {
        *answered = http_error(req, "421 Misdirected Request", "host");
        return false;
    }
    a->method = method_of(req->method);
    a->route = portal_route(a->method, req->uri, strlen(req->uri));
    /* HEAD is GET without the body, for the files of the web only: the API answers it 405. */
    if (req->method == HTTP_HEAD) {
        portal_route_t get = portal_route(PORTAL_GET, req->uri, strlen(req->uri));
        if (get.handler == PORTAL_STATIC)
            a->route = get, a->method = PORTAL_GET;
    }
    bool bearer = header(req, "Authorization", value, value_size) >= 0 &&
                  portal_bearer(value, strlen(value), a->token);
    int origin_size = header(req, "Origin", origin, sizeof origin);
    bool origin_there = httpd_req_get_hdr_value_len(req, "Origin") > 0;
    if (origin_there && origin_size < 0)
        origin_size = 0, origin[0] = 0; /* Too long to be ours: compared as empty, so refused. */
    if (!portal_origin_for(portal_block->https, a->method, upgrade && a->route.websocket, origin_there ? origin : NULL,
                          (size_t)(origin_there ? origin_size : 0), host, (size_t)host_size,
                          bearer || a->route.no_origin)) {
        *answered = http_error(req, "403 Forbidden", "origin");
        return false;
    }
    if (a->route.handler == PORTAL_NOT_FOUND) {
        *answered = http_error(req, "404 Not Found", "missing");
        return false;
    }
    /* A socket's path asked without an upgrade is a known path with another method. */
    if (a->route.handler == PORTAL_NO_METHOD || (a->route.websocket && !upgrade)) {
        *answered = http_error(req, "405 Method Not Allowed", "bad_request");
        return false;
    }
    if (a->route.handler == PORTAL_STATIC || a->route.handler == PORTAL_PAIR)
        return true;
    bool cookie_token = false;
    if (!bearer)
        cookie_token = header(req, "Cookie", value, value_size) >= 0 &&
                       portal_cookie(value, strlen(value), a->token);
    if (bearer || cookie_token) {
        portal_auth_t *auth = &portal_block->auth;
        uint16_t day = portal_day(), before[PORTAL_SESSIONS];
        for (int i = 0; i < PORTAL_SESSIONS; i++)
            before[i] = auth->sessions[i].used;
        portal_hash_failed();
        a->session = portal_auth_find(auth, a->token, PORTAL_TOKEN_HEX, day);
        if (portal_hash_failed())
            a->session = -1;
        /* The first answer of a day to a cookie sends it again, so it lasts 90 days from its last
         * use. Without a clock (day 0) there are no days to count. */
        if (a->session >= 0 && cookie_token && day && before[a->session] != day)
            snprintf(cookie, sizeof cookie,
                     "sumi=%s; HttpOnly; SameSite=Strict; Path=/; Max-Age=7776000", a->token);
        portal_store();
    }
    if (a->route.session && a->session < 0) {
        *answered = http_error(req, "401 Unauthorized", "auth");
        return false;
    }
    return true;
}

/* --- Static files --- */

static esp_err_t web_file(httpd_req_t *req, const ask_t *a)
{
    char path[64];
    size_t n = a->route.path_size;
    const portal_web_file_t *f = NULL;
    if (n > 3 && !memcmp(a->route.path, "/x/", 3))
        return req->method == HTTP_GET || req->method == HTTP_HEAD
                   ? web_extension(req, a->route.path, n)
                   : not_found(req);
    if (n == 1)
        snprintf(path, sizeof path, "/index.html");
    else if (n < sizeof path)
        snprintf(path, sizeof path, "%.*s", (int)n, a->route.path);
    else
        path[0] = 0;
    for (size_t i = 0; i < portal_web_count && path[0]; i++)
        if (!strcmp(portal_web_files[i].path, path))
            f = &portal_web_files[i];
    if (!f || (req->method != HTTP_GET && req->method != HTTP_HEAD))
        return not_found(req);
    char match[80];
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "ETag", f->etag);
    /* Only the dedicated Terminal worker compiles WebAssembly. */
    if (!strcmp(path, "/terminal-worker.js"))
        response_headers(req, "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; "
                              "connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'");
    else
        http_headers(req);
    /* A list of tags, or *, as If-None-Match allows. */
    if (header(req, "If-None-Match", match, sizeof match) >= 0 &&
        (strstr(match, f->etag) || !strcmp(match, "*"))) {
        httpd_resp_set_status(req, "304 Not Modified");
        return httpd_resp_send(req, NULL, 0);
    }
    httpd_resp_set_type(req, f->type);
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    /* HEAD gets the headers only. The server then says Content-Length: 0. */
    return httpd_resp_send(req, req->method == HTTP_HEAD ? NULL : (const char *)f->data,
                           req->method == HTTP_HEAD ? 0 : (ssize_t)f->size);
}

/* --- Section 2 --- */

static esp_err_t hello(httpd_req_t *req, const ask_t *a)
{
    char json[128], language[3];
    portal_language(language);
    portal_json_t w;
    portal_json_start(&w, json, sizeof json);
    portal_json_object(&w);
    portal_json_key(&w, "name");
    portal_json_string(&w, "SumiOS");
    portal_json_key(&w, "version");
    portal_json_string(&w, portal_version());
    portal_json_key(&w, "language");
    portal_json_string(&w, language);
    portal_json_key(&w, "paired");
    portal_json_bool(&w, a->session >= 0);
    portal_json_close(&w);
    return http_json(req, "200 OK", json, portal_json_end(&w));
}

static uint32_t peer(httpd_req_t *req)
{
    struct sockaddr_in from;
    socklen_t size = sizeof from;
    if (getpeername(httpd_req_to_sockfd(req), (struct sockaddr *)&from, &size) ||
        from.sin_family != AF_INET)
        return 0;
    return ntohl(from.sin_addr.s_addr);
}

static esp_err_t wait_answer(httpd_req_t *req, uint32_t wait)
{
    char json[48];
    portal_json_t w;
    portal_json_start(&w, json, sizeof json);
    portal_json_object(&w);
    portal_json_key(&w, "error");
    portal_json_string(&w, "wait");
    portal_json_key(&w, "wait");
    portal_json_int(&w, wait);
    portal_json_close(&w);
    return http_json(req, "429 Too Many Requests", json, portal_json_end(&w));
}

/* The rest of a small body into the work buffer, all of it within about WAIT_S, so a client that
 * sends a byte at a time cannot hold the server's task. */
static bool read_rest(httpd_req_t *req, size_t limit)
{
    int64_t until = esp_timer_get_time() + WAIT_S * 1000000LL;
    while (taken < req->content_len) {
        if (req->content_len > limit || esp_timer_get_time() > until)
            return false;
        size_t at = taken;
        if (http_recv(req, (char *)portal_block->work + at, req->content_len - at) <= 0)
            return false;
    }
    return true;
}

/* The whole body of a JSON request into the work buffer, or -1. */
static int body(httpd_req_t *req)
{
    return read_rest(req, JSON_MAX) ? (int)req->content_len : -1;
}

static esp_err_t pair(httpd_req_t *req)
{
    portal_auth_t *auth = &portal_block->auth;
    uint32_t address = peer(req), now = portal_seconds(), wait = 0;
    /* A locked address is answered before its body is even read. */
    if ((wait = portal_auth_wait(auth, address, now)))
        return wait_answer(req, wait);
    int size = body(req);
    char code[PORTAL_CODE_MAX + 1] = "";
    size_t code_size = 0;
    if (size < 0)
        return http_error(req, "400 Bad Request", "bad_request");
    if (!portal_read_code(portal_block->work, (size_t)size, code, &code_size)) {
        if (!portal_json_is_object(portal_block->work, (size_t)size))
            return http_error(req, "400 Bad Request", "bad_request");
        code_size = 0; /* An object without a code of the right form: a wrong code. */
    }
    char agent[AGENT_MAX], token[PORTAL_TOKEN_HEX + 1];
    int agent_size = header(req, "User-Agent", agent, sizeof agent);
    portal_hash_failed();
    portal_pair_t r = portal_auth_pair(auth, address, code, code_size, now, portal_day(), agent,
                                       agent_size < 0 ? 0 : (size_t)agent_size, token, &wait);
    if (r == PORTAL_LOCKED)
        return wait_answer(req, wait);
    if (r == PORTAL_WRONG_CODE) {
        ESP_LOGW(TAG, "a wrong pairing code from %u.%u.%u.%u", (unsigned)(address >> 24),
                 (unsigned)(address >> 16 & 255), (unsigned)(address >> 8 & 255),
                 (unsigned)(address & 255));
        return http_error(req, "401 Unauthorized", "code");
    }
    /* A ninth pairing took the place of the session used longest ago: its sockets close. */
    int session = portal_auth_find(auth, token, PORTAL_TOKEN_HEX, portal_day());
    portal_store();
    portal_code_changed();
    /* A failed hash made a session no token opens. Without a session, -1 would close every
     * viewer. */
    if (portal_hash_failed() || session < 0)
        return http_error(req, "500 Internal Server Error", "internal");
    watch_close(session, 1008);
    ESP_LOGI(TAG, "%s paired", auth->sessions[session].name);
    snprintf(cookie, sizeof cookie, "sumi=%s; HttpOnly; SameSite=Strict; Path=/; Max-Age=7776000",
             token);
    char json[64];
    int n = snprintf(json, sizeof json, "{\"token\":\"%s\"}", token);
    return http_json(req, "200 OK", json, (size_t)n);
}

static esp_err_t logout(httpd_req_t *req, const ask_t *a, bool all)
{
    if (all)
        portal_auth_logout_all(&portal_block->auth);
    else
        portal_auth_logout(&portal_block->auth, a->session);
    portal_store();
    watch_close(all ? -1 : a->session, 1008);
    ESP_LOGI(TAG, "%s", all ? "every session ended" : "a session ended");
    snprintf(cookie, sizeof cookie, "sumi=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0");
    return http_json(req, "200 OK", "{}", 2);
}

/* --- Every request but the sockets --- */

static esp_err_t route(httpd_req_t *req);

/* A refusal that left part of a body unread closes the connection after it, as section 1 says.
 * Otherwise the server would read the rest only to throw it away, 32 bytes at a time, and a client
 * that sends it slowly would hold the server's task. A yes keeps the connection when the rest is a
 * small body, such as the {} of a logout, that comes in time. */
static esp_err_t answer(httpd_req_t *req)
{
    if (!portal_block)
        return ESP_FAIL;
    taken = 0;
    agreed = false;
    esp_err_t r = route(req);
    if (taken < req->content_len && !(r == ESP_OK && agreed && read_rest(req, JSON_MAX)))
        return ESP_FAIL;
    return r;
}

static esp_err_t route(httpd_req_t *req)
{
    ask_t a;
    esp_err_t answered = ESP_OK;
    if (!check(req, &a, false, &answered))
        return answered;
    const char *q = a.route.query;
    size_t qs = a.route.query_size;
    switch (a.route.handler) {
    case PORTAL_STATIC:
        return web_file(req, &a);
    case PORTAL_HELLO:
        return hello(req, &a);
    case PORTAL_PAIR:
        return pair(req);
    case PORTAL_LOGOUT:
        return logout(req, &a, false);
    case PORTAL_LOGOUT_ALL:
        return logout(req, &a, true);
    case PORTAL_STATUS: {
        char *json = (char *)portal_block->work;
        size_t n = portal_status_json(json, WORK_SIZE);
        return n ? http_json(req, "200 OK", json, n)
                 : http_error(req, "500 Internal Server Error", "internal");
    }
    case PORTAL_SERVICE: {
        bool secure = portal_block->https;
#ifdef SUMIOS_USB_PORTAL
        secure |= portal_over_usb();
#endif
        if (!secure || !portal_port.service) return http_error(req, "403 Forbidden", "https");
        char *data = (char *)portal_block->work;
        bool valid = !qs && read_rest(req, WORK_SIZE - 1) && req->content_len &&
                     !memchr(data, 0, req->content_len);
        if (!valid) {
            memset(data, 0, WORK_SIZE);
            return http_error(req, "400 Bad Request", "bad_request");
        }
        data[req->content_len] = 0;
        portal_service_t service = {.owner = portal_block->auth.sessions[a.session].hash,
                                    .body = data};
        int n = portal_port.service(&service);
        memset(data, 0, WORK_SIZE);
        esp_err_t sent;
        if (n == OS_PENDING)
            sent = http_json(req, "202 Accepted", service.ticket, strlen(service.ticket));
        else if (n < 0) {
            snprintf(data, 40, "{\"error\":\"service\",\"code\":%d}", n);
            sent = http_json(req, "409 Conflict", data, strlen(data));
        } else {
            agreed = true;
            http_headers(req);
            httpd_resp_set_hdr(req, "Cache-Control", "no-store");
            httpd_resp_set_type(req, "application/octet-stream");
            sent = httpd_resp_send(req, n ? service.reply : "", n);
        }
        if (service.release) service.release(service.memory);
        return sent;
    }
    case PORTAL_SETTINGS: {
        portal_settings_t request = {0};
        char *json = (char *)portal_block->work;
        if (a.method == PORTAL_POST) {
            int size = body(req);
            if (size < 0 || !portal_read_settings(json, (size_t)size, &request))
                return http_error(req, "400 Bad Request", "bad_request");
        }
        switch (portal_port.settings(&request)) {
        case PS_INVALID:
            return http_error(req, "400 Bad Request", "bad_request");
        case PS_CONFLICT:
            return http_error(req, "409 Conflict", "conflict");
        case PS_BUSY:
            return http_error(req, "503 Service Unavailable", "busy");
        case PS_OK:
            break;
        }
        size_t n = portal_settings_json(json, WORK_SIZE, &request, portal_port.city_name);
        return n ? http_json(req, "200 OK", json, n)
                 : http_error(req, "500 Internal Server Error", "internal");
    }
#ifdef SUMIOS_USB_PORTAL
    case PORTAL_STORE_PACKAGE:
#endif
    case PORTAL_APPS:
    case PORTAL_STORE_IDS:
    case PORTAL_STORE: {
        portal_store_request_t r = {.command = WEB_STORE_STATUS};
        char *json = (char *)portal_block->work;
        bool valid;
#ifdef SUMIOS_USB_PORTAL
        r.usb = portal_over_usb();
#endif
        if (a.route.handler == PORTAL_APPS && a.method == PORTAL_POST) {
            int size = !qs && req->content_len < sizeof r.id ? body(req) : -1;
            valid = size > 0 && portal_app_open(&r, json, (size_t)size);
        } else if (a.route.handler == PORTAL_APPS) {
            valid = !req->content_len && portal_store_offset(&r, q, qs);
            r.command = WEB_APP_LIST;
            r.buffer = json;
            r.capacity = WORK_SIZE;
        } else if (a.route.handler == PORTAL_STORE_IDS) {
            valid = !req->content_len && portal_store_offset(&r, q, qs);
#ifdef SUMIOS_USB_PORTAL
        } else if (a.route.handler == PORTAL_STORE_PACKAGE) {
            _Static_assert((int)PORTAL_STORE_PIECE_MAX <= (int)WORK_SIZE, "USB chunk fits");
            if (!r.usb)
                return http_error(req, "404 Not Found", "missing");
            valid = portal_store_piece(&r, q, qs, json, req->content_len) &&
                    read_rest(req, PORTAL_STORE_PIECE_MAX);
#endif
        } else if (a.method == PORTAL_POST) {
            int size = !qs && req->content_len <= PORTAL_STORE_BODY ? body(req) : -1;
            valid = size > 0 && portal_store_command(&r, json, (size_t)size);
        } else {
            valid = !qs && !req->content_len;
        }
        if (!valid)
            return http_error(req, "400 Bad Request", "bad_request");
#ifdef SUMIOS_USB_PORTAL
        if (r.usb && (portal_stopping() || !atomic_load(&usb_listening) || !portal_usb_ready()))
            return http_error(req, "409 Conflict", "conflict");
#endif
        memcpy(r.session, portal_block->auth.sessions[a.session].hash, sizeof r.session);
        switch (portal_port.shop(&r)) {
        case PS_INVALID:
            return http_error(req, "400 Bad Request", "bad_request");
        case PS_CONFLICT:
            return http_error(req, "409 Conflict", "conflict");
        case PS_BUSY:
            return http_error(req, "503 Service Unavailable", "busy");
        case PS_OK:
            break;
        }
        size_t n = r.command == WEB_APP_LIST ? r.written : portal_store_json(json, WORK_SIZE, &r);
        return n ? http_json(req, "200 OK", json, n)
                 : http_error(req, "500 Internal Server Error", "internal");
    }
    case PORTAL_FILES:
        return web_files(req, q, qs);
    case PORTAL_FILE_GET:
        return web_get(req, q, qs);
    case PORTAL_FILE_PUT:
        return web_put(req, q, qs);
    case PORTAL_FILE_DELETE:
        return web_delete(req, q, qs);
    case PORTAL_FOLDER:
        return web_folder(req, q, qs);
    case PORTAL_MOVE:
        return web_move(req, q, qs);
    case PORTAL_EXTENSIONS:
        return web_extensions(req);
    case PORTAL_DEV:
        return http_json(req, "200 OK", "{\"on\":false}", 12);
    case PORTAL_DEV_SYSTEM:
        /* Dev mode is not built yet, so it is always off. The body is not read. */
        return http_error(req, "403 Forbidden", "dev_off");
    default:
        return http_error(req, "405 Method Not Allowed", "bad_request");
    }
}

/* --- WebSockets --- */

/* The session of the socket being opened, from the check before the handshake to the one after it,
 * which come one after the other in the server's task. */
static int opening = -1;

static esp_err_t before_handshake(httpd_req_t *req)
{
    if (!portal_block)
        return ESP_FAIL;
    ask_t a;
    esp_err_t answered = ESP_OK;
    if (!check(req, &a, true, &answered))
        return ESP_FAIL; /* Answered; the server closes the socket. */
    opening = a.session;
    return ESP_OK;
}

static void refuse_socket(httpd_req_t *req, uint16_t code)
{
    uint8_t payload[2] = {(uint8_t)(code >> 8), (uint8_t)code};
    httpd_ws_frame_t frame = {.type = HTTPD_WS_TYPE_CLOSE, .payload = payload, .len = 2};
    httpd_ws_send_frame(req, &frame);
    httpd_sess_trigger_close(req->handle, httpd_req_to_sockfd(req));
}

static esp_err_t screen_opened(httpd_req_t *req)
{
    if (!watch_add(httpd_req_to_sockfd(req), opening))
        refuse_socket(req, CLOSE_TRY_AGAIN); /* Two watch already. */
    return ESP_OK;
}

/* The log needs dev mode, which comes in a later wave. */
static esp_err_t log_opened(httpd_req_t *req)
{
    refuse_socket(req, CLOSE_TRY_AGAIN);
    return ESP_OK;
}

static bool socket_open(httpd_req_t *req)
{
    return httpd_ws_get_fd_info(req->handle, httpd_req_to_sockfd(req)) ==
           HTTPD_WS_CLIENT_WEBSOCKET;
}

/* Key events from a browser that watches. Without an upgrade the path answers as any other. */
static esp_err_t screen_message(httpd_req_t *req)
{
    if (!socket_open(req))
        return answer(req);
    uint8_t text[KEY_MAX];
    httpd_ws_frame_t frame = {.payload = text};
    if (httpd_ws_recv_frame(req, &frame, 0) != ESP_OK)
        return ESP_FAIL;
    if (frame.len > sizeof text)
        return ESP_FAIL; /* No key event is that long: the socket closes. */
    if (httpd_ws_recv_frame(req, &frame, frame.len) != ESP_OK)
        return ESP_FAIL;
    uint16_t code;
    uint8_t held, kind;
    /* The system repeats only the keys of its own keyboard, so the browser's repeats are kept. */
    if (frame.type == HTTPD_WS_TYPE_TEXT && portal_read_key(text, frame.len, &code, &held, &kind))
        portal_port.key(code, held, kind);
    return ESP_OK;
}

static esp_err_t log_message(httpd_req_t *req)
{
    if (!socket_open(req))
        return answer(req);
    return ESP_FAIL;
}

/* --- The server --- */

/* The two sockets by name, everything else to answer(). */
static bool match(const char *reference, const char *uri, size_t size)
{
    return (reference[0] == '*' && !reference[1]) ||
           (strlen(reference) == size && !memcmp(reference, uri, size));
}

static void closed(httpd_handle_t server, int fd)
{
    (void)server;
    watch_remove(fd);
    close(fd);
}

#ifdef SUMIOS_USB_PORTAL
/* Runs before the server reads HTTP or upgrades a WebSocket. The listener itself
 * is bound to the USB netif, so another interface cannot claim the same subnet. */
static esp_err_t usb_open(httpd_handle_t server, int fd)
{
    (void)server;
    return atomic_load(&usb_listening) && portal_usb_accept(fd) ? ESP_OK : ESP_FAIL;
}
#endif

bool http_start(void)
{
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    /* Long names of the card live on the stack of the caller. */
    c.stack_size = 6144;
    c.task_priority = 3; /* Below the radio task, the stream of a list and sound. */
    c.core_id = 0;
    /* Two browsers that watch and two requests. Each socket costs lwIP memory while open. */
    c.max_open_sockets = 4;
    c.lru_purge_enable = true;
    c.max_uri_handlers = 9;
    /* The headers of section 7, the cache, the tag or the encoding, a cookie and a download. */
    c.max_resp_headers = 10;
    /* The longest wait for the next piece of a request, as section 1 says. */
    c.recv_wait_timeout = WAIT_S;
    c.send_wait_timeout = 5;
    c.uri_match_fn = match;
    c.close_fn = closed;
#ifdef SUMIOS_USB_PORTAL
    struct ifreq iface;
    if (portal_over_usb()) {
        if (!portal_usb_interface(&iface))
            return false;
        c.if_name = &iface; /* esp_http_server sets SO_BINDTODEVICE in httpd_start. */
        c.open_fn = usb_open;
    }
#endif
    esp_err_t started = ESP_FAIL;
    if (portal_block->https) {
        httpd_ssl_config_t ssl = HTTPD_SSL_CONFIG_DEFAULT();
        c.stack_size = 10240;
        c.max_open_sockets = 2;
        ssl.httpd = c;
        unsigned char *pem = portal_block->work;
        int n = portal_port.credential("portal.crt", (char *)pem, WORK_SIZE / 2);
        int k = portal_port.credential("portal.key", (char *)pem + WORK_SIZE / 2, WORK_SIZE / 2);
        if (n > 0 && k > 0) {
            ssl.servercert = pem;
            ssl.servercert_len = n + 1;
            ssl.prvtkey_pem = pem + WORK_SIZE / 2;
            ssl.prvtkey_len = k + 1;
            started = httpd_ssl_start(&portal_server, &ssl);
        }
        memset(pem, 0, WORK_SIZE);
    } else started = httpd_start(&portal_server, &c);
    if (started != ESP_OK) {
        portal_server = NULL;
        return false;
    }
    static const httpd_uri_t sockets[] = {
        {.uri = "/api/screen",
         .method = HTTP_GET,
         .handler = screen_message,
         .is_websocket = true,
         .ws_pre_handshake_cb = before_handshake,
         .ws_post_handshake_cb = screen_opened},
        {.uri = "/api/log",
         .method = HTTP_GET,
         .handler = log_message,
         .is_websocket = true,
         .ws_pre_handshake_cb = before_handshake,
         .ws_post_handshake_cb = log_opened},
    };
    static const int methods[] = {HTTP_GET,  HTTP_POST,    HTTP_PUT,  HTTP_DELETE,
                                  HTTP_HEAD, HTTP_OPTIONS, HTTP_PATCH};
    bool ok = true;
    for (size_t i = 0; i < sizeof sockets / sizeof *sockets; i++)
        ok &= httpd_register_uri_handler(portal_server, &sockets[i]) == ESP_OK;
    for (size_t i = 0; i < sizeof methods / sizeof *methods; i++)
        ok &= httpd_register_uri_handler(portal_server, &(httpd_uri_t){.uri = "*",
                                                                       .method = methods[i],
                                                                       .handler = answer}) ==
              ESP_OK;
#ifdef SUMIOS_USB_PORTAL
    if (portal_over_usb())
        atomic_store(&usb_listening, ok);
#endif
    if (!ok)
        http_stop();
    return ok;
}

void http_stop(void)
{
#ifdef SUMIOS_USB_PORTAL
    if (portal_over_usb()) {
        atomic_store(&usb_listening, false);
        /* A failed send to the HTTP control socket leaves a live server. Keep
         * its netif and buffers until the worker has really stopped. */
        while (portal_server && httpd_stop(portal_server) != ESP_OK)
            vTaskDelay(pdMS_TO_TICKS(250));
    } else
#endif
    if (portal_server) {
        if (portal_block->https) httpd_ssl_stop(portal_server);
        else httpd_stop(portal_server);
    }
    portal_server = NULL;
}
