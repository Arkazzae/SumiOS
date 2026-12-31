/* A bounded HTTP/1.1 endpoint: the web bundle and the API of the full
 * Portal, as far as this build has it. Over Wi-Fi others in the network can
 * read along, so what carries a secret answers "cable" there, see hidden and
 * typed. It shares the Portal's
 * parser, Host, Origin and session checks. Bytes come in through
 * http_input and leave through http_output, so nothing here knows what
 * carries them. Each connection carries one request. */
#include "internal.h"
#include "networks.h"
#include "../civil.h"
#include "../home.h"
#include "../lock.h"
#include "portal/request.h"
#include "portal/private.h"
#include "portal/web.h"
#include "../vault.h"
#include "../../../components/system/src/fat.h"
#include "../preferences.h"
#include "portal/settings.h"
#include "portal/store.h"
#include "shell/cities.h"
#include "s3_version.h"
#include "sumios/app.h"
#include "sumios/connect.h"
#include <stdio.h>
#include <strings.h>

enum {
    HEAD = 1536,          /* Room for the head of an answer in the buffer. */
    SMALL = SEND - HEAD,  /* A body that fits behind it. */
    ANSWER = 512,         /* Where settings.h puts its answer in the room. */
    LISTED = 6 * OS_NAME_MAX + 96, /* The longest entry of a listing, and its end. */
    ENTRIES = 16,         /* Read from the card in one step. */
    FILES = FILES_OPEN - 1, /* Connections with a file. One place stays for the rest. */
};

#include "../store_source.h"
#define COMMON "frame-ancestors 'none'; base-uri 'none'; form-action "
/* As the release's Portal over USB sends it. The Store shows pictures of the apps from their source. */
static const char DESKTOP[] =
    "default-src 'self'; img-src 'self' blob: data: "
#ifdef SVC_STORE_REF
    SVC_STORE_REPO
#else
    SVC_STORE_SOURCE "apps/"
#endif
    "; style-src 'self' 'unsafe-inline'; connect-src 'self' "
#ifdef SVC_STORE_REF
    SVC_STORE_REF " " SVC_STORE_REPO
#else
#ifdef S3_STORE_DEV
    SVC_STORE_SOURCE SVC_STORE_LIST " " SVC_STORE_SOURCE SVC_STORE_LIST ".sig "
#endif
    SVC_STORE_SOURCE "sumios.json " SVC_STORE_SOURCE "apps/showcase.json " SVC_STORE_SOURCE "store/"
#endif
    "; " COMMON "'self'";
/* Only the Terminal's worker compiles WebAssembly. */
static const char WORKER[] = "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; "
                             "connect-src 'self'; " COMMON "'none'";
static const char JSON[] = "application/json; charset=utf-8", HTML[] = "text/html; charset=utf-8";
static const char OK[] = "200 OK", BAD_REQUEST[] = "400 Bad Request", NOT_FOUND[] = "404 Not Found", CONFLICT[] = "409 Conflict";

static unsigned seconds(void)
{
    int64_t now = s3_wall_utc();
    return now > 0 ? now / 1000000 : 0;
}

/* --- Who has what --- */

static void let_go(s3_net_t *net, http_t *h)
{
    if (h->file)
        os_close(h->file); /* A temporary chain has no public directory entry. */
    h->file = NULL;
    if (net->holder == h) {
        vault_wipe(net->room, sizeof net->room); /* It may have had a password. */
        net->holder = NULL;
    }
}

static bool take_room(s3_net_t *net, http_t *h)
{
    if (net->holder)
        return net->holder == h;
    net->holder = h;
    h->until = net->now + HOLD;
    return true;
}

static bool may_open(const s3_net_t *net)
{
    unsigned open = net->send.file != NULL;
    for (unsigned i = 0; i < CLIENTS; ++i)
        open += net->clients[i].http.file != NULL;
    return open < FILES;
}

/* Bytes moved. Only the room is given for a fixed time. So is a connection
 * over Wi-Fi without a session, where any host could keep them all. */
static void moved(const s3_net_t *net, http_t *h)
{
    if (h->state != HTTP_HEAD && net->holder != h && (!net->wifi || h->session >= 0))
        h->until = net->now + QUIET;
}

/* A browser that is paired asked for something, or its bytes still move. What
 * an open page asks for by itself is marked, and says nothing of its owner. */
static void asked(s3_net_t *net, const http_t *h)
{
    if (net->wifi && h->session >= 0 && !h->alone)
        net->air.asked = net->now;
}

void http_begin(s3_net_t *net, http_t *h)
{
    memset(h, 0, sizeof *h);
    h->session = -1;
    h->began = net->now;
    h->until = net->now + HEADS;
}

void http_end(s3_net_t *net, http_t *h)
{
    let_go(net, h);
    memset(h, 0, sizeof *h);
}

bool http_done(const http_t *h)
{
    return !h->ready && !h->left;
}

bool http_over(const http_t *h)
{
    return h->state == HTTP_WATCH || (h->state == HTTP_REPLY && http_done(h) && h->used == h->expected);
}

/* --- Answers --- */

typedef struct {
    const char *status, *type;
    const char *policy; /* NULL for the desktop's. */
    const char *more;   /* Header lines, or NULL. */
    bool kept;          /* The browser may keep it and ask whether it changed. */
} answer_t;

/* The body is `size` bytes at buffer + HEAD, then h->left more from
 * h->from or the file. The head goes in front of it. */
static void reply(http_t *h, uint8_t *buffer, unsigned size, answer_t a)
{
    int n = snprintf((char *)buffer, HEAD,
        "HTTP/1.1 %s\r\nConnection: close\r\nCache-Control: %s\r\nX-Content-Type-Options: nosniff\r\n"
        "X-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\nContent-Security-Policy: %s\r\n%s",
        a.status, a.kept ? "no-cache" : "no-store", a.policy ? a.policy : DESKTOP, a.more ? a.more : "");
    if (n > 0 && n < HEAD)
        n += a.type ? snprintf((char *)buffer + n, HEAD - n, "Content-Type: %s\r\nContent-Length: %u\r\n\r\n",
                               a.type, (unsigned)(size + h->left))
                    : snprintf((char *)buffer + n, HEAD - n, "\r\n");
    h->state = HTTP_REPLY;
    h->ready = 0;
    if (n <= 0 || n >= HEAD || size > SMALL) {
        h->left = 0; /* Never half an answer. */
        return;
    }
    memmove(buffer + n, buffer + HEAD, size);
    h->ready = n + size;
}

static void json(http_t *h, uint8_t *buffer, const char *status, unsigned size, const char *more)
{
    h->left = 0;
    reply(h, buffer, size, (answer_t){.status = status, .type = JSON, .more = more});
}

static unsigned empty(uint8_t *buffer)
{
    memcpy(buffer + HEAD, "{}", 2);
    return 2;
}

static void error(s3_net_t *net, http_t *h, uint8_t *buffer, const char *status, const char *word)
{
    let_go(net, h);
    json(h, buffer, status, portal_json_error(buffer + HEAD, SMALL, word), NULL);
}

static void invalid(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    h->expected = UINT32_MAX; /* No telling where it ends. */
    error(net, h, buffer, BAD_REQUEST, "bad_request");
}

static void bad_path(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    error(net, h, buffer, BAD_REQUEST, "path");
}

static void missing(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    error(net, h, buffer, NOT_FOUND, "missing");
}

static void no_card(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    error(net, h, buffer, "503 Service Unavailable", "card");
}

static void storage_error(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    switch (os_error()) {
    case OS_NOT_FOUND: missing(net, h, buffer); return;
    case OS_EXISTS: error(net, h, buffer, CONFLICT, "exists"); return;
    case OS_FULL: error(net, h, buffer, "413 Payload Too Large", "full"); return;
    case OS_NO_CARD: break;
    default:
        if (s3_card_foreign())
            break;
        error(net, h, buffer, "500 Internal Server Error", "internal");
        return;
    }
    no_card(net, h, buffer);
}

/* Not over the air, where the network reads along. */
static void cable(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    error(net, h, buffer, "403 Forbidden", "cable");
}

/* --- The web --- */

static void not_found(http_t *h, uint8_t *buffer)
{
    static const char page[] = "<!doctype html><meta charset=\"utf-8\"><title>404</title><p>Not found.</p>\n";
    h->from = (const uint8_t *)page;
    h->left = sizeof page - 1;
    reply(h, buffer, 0, (answer_t){.status = NOT_FOUND, .type = HTML});
}

static void web(s3_net_t *net, http_t *h, uint8_t *buffer, const portal_route_t *r, const char *match)
{
    if (r->path_size > 3 && !memcmp(r->path, "/x/", 3)) /* No app brings a window yet. */
        return missing(net, h, buffer);
    const char *path = r->path_size == 1 ? "/index.html" : r->path;
    size_t size = r->path_size == 1 ? 11 : r->path_size;
    for (size_t i = 0; i < portal_web_count; ++i) {
        const portal_web_file_t *f = &portal_web_files[i];
        if (strlen(f->path) != size || memcmp(f->path, path, size))
            continue;
        bool worker = !strcmp(f->path, "/terminal-worker.js");
        /* A list of tags, or *, as If-None-Match allows. */
        bool same = match && (strstr(match, f->etag) || !strcmp(match, "*"));
        char more[80];
        snprintf(more, sizeof more, "ETag: %s\r\n%s", f->etag, same ? "" : "Content-Encoding: gzip\r\n");
        h->from = f->data;
        h->left = same ? 0 : f->size;
        return reply(h, buffer, 0, (answer_t){.status = same ? "304 Not Modified" : OK,
            .type = same ? NULL : f->type, .policy = worker ? WORKER : NULL, .more = more, .kept = true});
    }
    not_found(h, buffer);
}

/* --- Pairing and state --- */

static void pair(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    if (s3_locked()) { /* Only whoever knows the PIN lets somebody in. */
        error(net, h, buffer, "403 Forbidden", "locked");
        return;
    }
    char code[PORTAL_CODE_MAX + 1], token[PORTAL_TOKEN_HEX + 1], more[128];
    size_t size = 0;
    if (!portal_read_code(buffer, h->used, code, &size)) {
        if (!portal_json_is_object(buffer, h->used))
            return invalid(net, h, buffer);
        size = 0;
    }
    uint32_t wait = 0;
    portal_pair_t result = portal_auth_pair(&net->auth, net->wifi ? net->air.from : USB_PEER, code, size, net->now / 1000,
        seconds() / 86400, h->path, strlen(h->path), token, &wait);
    if (net->failed)
        return; /* No reply if the hardware random source failed. */
    if (net->wifi && result == PORTAL_WRONG_CODE)
        ++net->air.wrong;
    char *body = (char *)buffer + HEAD;
    if (result == PORTAL_LOCKED) {
        snprintf(more, sizeof more, "Retry-After: %u\r\n", (unsigned)wait);
        int n = snprintf(body, SMALL, "{\"error\":\"wait\",\"wait\":%u}", (unsigned)wait);
        json(h, buffer, "429 Too Many Requests", n, more);
    } else if (result == PORTAL_WRONG_CODE) {
        error(net, h, buffer, "401 Unauthorized", "code");
    } else {
        snprintf(more, sizeof more, "Set-Cookie: sumi=%s; HttpOnly; SameSite=Strict; Path=/\r\n", token);
        int n = snprintf(body, SMALL, "{\"token\":\"%s\"}", token);
        json(h, buffer, OK, n, more);
    }
}

static void hello(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    int n = snprintf((char *)buffer + HEAD, SMALL,
        "{\"name\":\"SumiOS\",\"version\":\"" S3_VERSION "\",\"language\":\"%.2s\",\"paired\":%s%s}",
        os_language(), h->session >= 0 ? "true" : "false", net->wifi ? ",\"usb\":false" : "");
    json(h, buffer, OK, n, NULL);
}

static void status(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    unsigned now = seconds();
    char way[6 * LINK_NAME_MAX + 64] = "\"usb\":true,\"wifi\":null";
    if (net->wifi)
        network_shown(way, sizeof way);
    int n = snprintf((char *)buffer + HEAD, SMALL,
        "{\"version\":\"" S3_VERSION "\",\"language\":\"%.2s\",\"time\":%u,\"zone\":%d,"
        "\"battery\":{\"percent\":%d,\"charging\":false},%s,\"app\":null,\"dev\":false}",
        os_language(), now, now ? os_zone_offset(now) : 0, net->battery, way);
    json(h, buffer, OK, n, NULL);
}

/* --- Settings --- */

enum {
    SHELL = 1 << PS_FACE | 1 << PS_ICON_STYLE | 1 << PS_CLOCK_24 | 1 << PS_ALWAYS_ON, /* The shell's own. */
    RADIO = 1 << PS_AUTOMATIC | 1 << PS_BLUETOOTH | 1 << PS_WIFI, /* Need a radio. */
    PATCH = 512, /* Bytes of a change, with every field. */
};

static uint32_t language_of(const s3_preferences_t *p)
{
    int i = portal_language(p->language);
    return i < 0 ? 0 : (uint32_t)i;
}

/* All the settings in one number: another one means that something changed
 * since the browser read them. The language has bit 0 and the last three. */
static uint32_t edition(const s3_preferences_t *p, const shell_settings_t *home)
{
    const uint32_t language = language_of(p);
    uint32_t n = (language & 1) | language >> 1 << 29 | (uint32_t)p->brightness << 1 | (uint32_t)p->off << 5 |
                 (uint32_t)p->volume << 8 | (uint32_t)p->city << 12;
    if (home)
        n |= 1u << 20 | (uint32_t)home->face << 21 | (uint32_t)home->icon_style << 25 |
             (uint32_t)home->clock_24 << 27 | (uint32_t)home->always_on << 28;
    return n;
}

/* Both records or none. preferences.c and home.c have the rules, but for the
 * one between the two: a screen that never turns off has no always-on clock. */
static bool change(const portal_settings_t *p, const s3_preferences_t *next, const shell_settings_t *home)
{
    const bool shell = p->fields & SHELL;
    const shell_settings_t before = home ? *home : (shell_settings_t){0};
    shell_settings_t after = before;
    if (p->fields & 1 << PS_FACE)
        after.face = p->value[PS_FACE];
    if (p->fields & 1 << PS_ICON_STYLE)
        after.icon_style = p->value[PS_ICON_STYLE];
    if (p->fields & 1 << PS_CLOCK_24)
        after.clock_24 = p->value[PS_CLOCK_24];
    if (p->fields & 1 << PS_ALWAYS_ON)
        after.always_on = p->value[PS_ALWAYS_ON];
    if ((p->fields & (1 << PS_SCREEN_OFF | 1 << PS_ALWAYS_ON)) && after.always_on && next->off == 4)
        return false;
    if (shell && !s3_home_change(&after))
        return false;
    if (s3_preferences_apply(*next))
        return true;
    if (shell)
        s3_home_change(&before);
    return false;
}

/* A GET, or a POST with its body in the room. */
static void settings(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    s3_preferences_t next = *s3_preferences();
    const shell_settings_t *home = s3_home_settings();
    const uint32_t lacks = home ? RADIO : RADIO | SHELL;
    if (h->posted) {
        portal_settings_t p;
        if (!portal_read_settings(net->room, h->used, &p) || (p.fields & lacks))
            return error(net, h, buffer, BAD_REQUEST, "bad_request");
        if (p.value[PS_VERSION] != edition(&next, home))
            return error(net, h, buffer, CONFLICT, "conflict");
        if (p.fields & 1 << PS_LANGUAGE)
            memcpy(next.language, portal_languages[p.value[PS_LANGUAGE]], 3);
        const struct { unsigned field; uint8_t *to; } numbers[] = {
            {PS_BRIGHTNESS, &next.brightness}, {PS_VOLUME, &next.volume},
            {PS_SCREEN_OFF, &next.off}, {PS_CITY, &next.city},
        };
        for (unsigned i = 0; i < sizeof numbers / sizeof *numbers; ++i)
            if (p.fields & 1 << numbers[i].field)
                *numbers[i].to = p.value[numbers[i].field];
        if (!change(&p, &next, home))
            return error(net, h, buffer, BAD_REQUEST, "bad_request");
        net->changed = true;
    }
    portal_settings_t p = {
        .value = {
            [PS_VERSION] = edition(&next, home), [PS_LANGUAGE] = language_of(&next),
            [PS_BRIGHTNESS] = next.brightness, [PS_VOLUME] = next.volume,
            [PS_SCREEN_OFF] = next.off, [PS_CITY] = next.city,
        },
        .lacks = lacks, .accounts = true, .networks = networks_there(),
    };
    if (home) {
        p.value[PS_FACE] = home->face;
        p.value[PS_ICON_STYLE] = home->icon_style;
        p.value[PS_CLOCK_24] = home->clock_24;
        p.value[PS_ALWAYS_ON] = home->always_on;
    }
    h->from = net->room;
    h->left = portal_settings_json(net->room, ROOM, &p, city_name);
    if (!h->left)
        return error(net, h, buffer, "500 Internal Server Error", "internal");
    reply(h, buffer, 0, (answer_t){.status = OK, .type = JSON});
}

/* --- Networks --- */

/* What became of a change, which leaves no password in the room. */
static void network_kept(s3_net_t *net, http_t *h, uint8_t *buffer, networks_t done)
{
    let_go(net, h);
    switch (done) {
    case NETWORKS_DONE: return json(h, buffer, OK, empty(buffer), NULL);
    case NETWORKS_INVALID: return error(net, h, buffer, BAD_REQUEST, "bad_request");
    case NETWORKS_BAD: return error(net, h, buffer, BAD_REQUEST, "network");
    case NETWORKS_MISSING: return missing(net, h, buffer);
    case NETWORKS_MANY: return error(net, h, buffer, CONFLICT, "full");
    case NETWORKS_UNSAVED: return error(net, h, buffer, "507 Insufficient Storage", "full");
    }
}

static void networks(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    h->from = net->room;
    h->left = networks_list(net->room, ROOM);
    if (!h->left)
        return error(net, h, buffer, "500 Internal Server Error", "internal");
    reply(h, buffer, 0, (answer_t){.status = OK, .type = JSON});
}

/* --- Files --- */

static void entry(portal_json_t *w, const os_entry_t *e)
{
    portal_json_object(w);
    portal_json_key(w, "name");
    portal_json_string(w, e->name);
    portal_json_key(w, "dir");
    portal_json_bool(w, e->folder);
    portal_json_key(w, "size");
    portal_json_int(w, e->folder ? 0 : e->size);
    portal_json_key(w, "time");
    portal_json_int(w, e->changed);
    portal_json_close(w);
}

static bool decimal(const char *s, uint32_t *out)
{
    if (!s || !*s)
        return false;
    uint32_t x = 0;
    for (; *s; ++s) {
        unsigned digit = *s - '0';
        if (digit > 9 || x > (UINT32_MAX - digit) / 10)
            return false;
        x = x * 10 + digit;
    }
    *out = x;
    return true;
}

/* A number in the query. False when it is there and is none. */
static bool number(const portal_route_t *r, const char *name, uint32_t *out, bool *given)
{
    char text[12];
    size_t size;
    portal_query_t q = portal_query(r->query, r->query_size, name, text, sizeof text, &size);
    *given = q == PORTAL_QUERY_OK;
    return q == PORTAL_QUERY_MISSING || (*given && decimal(text, out));
}

/* The computer's clock, `utc` in seconds and `ms`. It counts as one typed in
 * on the device: civil.c says when it is taken. Over Wi-Fi, where somebody
 * may have the cookie, it is only while the device has no clock. What the
 * way takes is not added, as it is milliseconds. */
static void take_time(s3_net_t *net, http_t *h, uint8_t *buffer, const portal_route_t *r)
{
    uint32_t utc, ms = 0;
    bool given, fine;
    if (!number(r, "utc", &utc, &given) || !given || !number(r, "ms", &ms, &fine) || ms > 999)
        return invalid(net, h, buffer);
    bool taken = !(net->wifi && seconds()) && s3_wall_offer((int64_t)utc * 1000000 + ms * 1000, S3_BUILT);
    net->changed |= taken;
    json(h, buffer, OK, snprintf((char *)buffer + HEAD, SMALL, "{\"taken\":%s,\"time\":%u}",
                                 taken ? "true" : "false", seconds()), NULL);
}

/* A name an upload of the release firmware writes to first: .portal-,
 * 12 hex digits, .part. One a power cut left there stays hidden, and
 * nothing else may take such a name. */
static bool temporary(const char *name)
{
    return !strncmp(name, ".portal-", 8) && strspn(name + 8, "0123456789abcdef") == 12 &&
           !strcmp(name + 20, ".part");
}

/* 1 for the folder of the vault and what is in it, -1 when the card does
 * not tell. It has a short name too, so its name on the card counts. */
static int vault(const char *path)
{
    char first[OS_NAME_MAX + 2];
    size_t n = 1 + strcspn(path + 1, "/");
    if (n == 1 || n >= sizeof first)
        return n > 1;
    memcpy(first, path, n);
    first[n] = 0;
    os_entry_t e;
    if (vault_folder(first + 1))
        return 1;
    return os_look(first, &e) ? vault_folder(e.name) : os_error() == OS_NOT_FOUND ? 0 : -1;
}

/* A path of the query that a browser may ask for. */
static bool path_of(s3_net_t *net, http_t *h, uint8_t *buffer, const portal_route_t *r, const char *name,
                    char out[PORTAL_PATH_MAX + 1])
{
    size_t n = 0;
    portal_query_t q = portal_query(r->query, r->query_size, name, out, PORTAL_PATH_MAX + 1, &n);
    if (q == PORTAL_QUERY_OK && portal_path_ok(out, n) && !chat_path(out) &&
        !portal_vpn_root(out + 1, n - 1) && file_storable(out))
        return true;
    if (q == PORTAL_QUERY_BAD)
        invalid(net, h, buffer);
    else
        bad_path(net, h, buffer);
    return false;
}

/* Over Wi-Fi no file of the vault is read either, not even as a copy, and
 * its folder is not listed, as the names tell which accounts there are. */
static bool hidden(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    int kept = net->wifi ? vault(h->path) : 0;
    if (kept < 0)
        storage_error(net, h, buffer);
    else if (kept)
        cable(net, h, buffer);
    return kept;
}

/* One that it may also change. The vault is only read, for a copy of it:
 * nothing but its app writes there. */
static bool may_change(s3_net_t *net, http_t *h, uint8_t *buffer, const char *path, bool makes)
{
    int kept = path[1] ? vault(path) : 0;
    if (!path[1] || (makes && temporary(strrchr(path, '/') + 1)))
        bad_path(net, h, buffer);
    else if (kept < 0)
        storage_error(net, h, buffer);
    else if (kept || portal_path_owned(path, strlen(path)))
        error(net, h, buffer, "403 Forbidden", "path");
    else
        return true;
    return false;
}

static void answer_entry(s3_net_t *net, http_t *h, uint8_t *buffer, const char *path)
{
    os_entry_t e;
    if (!os_look(path, &e))
        return storage_error(net, h, buffer);
    portal_json_t w;
    portal_json_start(&w, buffer + HEAD, SMALL);
    entry(&w, &e);
    json(h, buffer, OK, portal_json_end(&w), NULL);
}

static void begin_list(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    os_entry_t e;
    if (!os_look(h->path, &e))
        return storage_error(net, h, buffer);
    if (!e.folder)
        return bad_path(net, h, buffer);
    portal_json_t *w = &net->list;
    portal_json_start(w, net->room, ROOM);
    portal_json_object(w);
    portal_json_key(w, "path");
    portal_json_string(w, h->path);
    portal_json_key(w, "entries");
    portal_json_array(w);
    h->state = HTTP_LIST;
}

/* A few entries for each step, so that the screen and the cable go on.
 * The folder is open only meanwhile. What does not fit in the room is the
 * next request's, from the place in the folder where this one stopped. */
static void list(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    portal_json_t *w = &net->list;
    os_folder_t *folder = os_folder_open(h->path);
    if (!folder)
        return storage_error(net, h, buffer);
    file_resume(folder, h->place);
    bool more = true, full = false;
    os_entry_t e;
    for (unsigned i = 0; i < ENTRIES && more && !full; ++i) {
        full = ROOM - w->at < LISTED;
        if (full || !(more = os_folder_next(folder, &e)))
            break;
        h->place = file_place(folder);
        bool hidden = !h->path[1] && (chat_filename(e.name) || portal_vpn_root(e.name, strlen(e.name)));
        if (!hidden && !temporary(e.name))
            entry(w, &e);
    }
    bool failed = !more && os_error() != OS_OK;
    if (failed)
        storage_error(net, h, buffer);
    os_folder_close(folder);
    if (failed || (more && !full))
        return;
    uint32_t free = 0, total = 0;
    if (!volume_space(&free, &total)) {
        if (os_error() != OS_OK)
            return storage_error(net, h, buffer);
        net->counting = true;
        free = total = 0; /* The browser then shows none. */
    }
    portal_json_close(w);
    if (more) {
        portal_json_key(w, "next");
        portal_json_int(w, h->place);
    }
    portal_json_key(w, "free");
    portal_json_int(w, (int64_t)free * 1024);
    portal_json_key(w, "total");
    portal_json_int(w, (int64_t)total * 1024);
    portal_json_close(w);
    h->from = net->room;
    h->left = portal_json_end(w);
    if (!h->left)
        return error(net, h, buffer, "500 Internal Server Error", "internal");
    reply(h, buffer, 0, (answer_t){.status = OK, .type = JSON});
}

static const char *type_of(const char *path)
{
    static const char *const types[][2] = {
        {"txt", "text/plain; charset=utf-8"}, {"json", "application/json"}, {"bmp", "image/bmp"},
        {"png", "image/png"}, {"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"},
        {"mp3", "audio/mpeg"}, {"wav", "audio/wav"},
    };
    const char *dot = strrchr(path, '.');
    if (dot && !strchr(dot, '/'))
        for (size_t i = 0; i < sizeof types / sizeof *types; ++i)
            if (!strcasecmp(dot + 1, types[i][0]))
                return types[i][1];
    return "application/octet-stream";
}

/* bytes=a-b, bytes=a- or bytes=-n. Any other range is ignored, as RFC 9110
 * allows, and so are several: the answer is then the whole file. A number
 * over 32 bits is past the end of every file. */
static bool range_number(const char **s, uint32_t *out)
{
    const char *p = *s;
    uint32_t x = 0;
    for (; *p >= '0' && *p <= '9'; ++p) {
        unsigned digit = *p - '0';
        x = x > (UINT32_MAX - digit) / 10 ? UINT32_MAX : x * 10 + digit;
    }
    bool some = p != *s;
    *s = p;
    *out = x;
    return some;
}

static void read_range(http_t *h, const char *s)
{
    if (strncasecmp(s, "bytes=", 6))
        return;
    s += 6;
    bool first = range_number(&s, &h->since);
    if (*s++ != '-')
        return;
    bool last = range_number(&s, &h->place);
    s += strspn(s, " \t");
    if (*s || !(first || last) || (first && last && h->place < h->since))
        return;
    h->ranged = true;
    h->tail = !first;
    if (!last)
        h->place = UINT32_MAX;
}

/* The range within the file. False when none of it is there. */
static bool fit_range(http_t *h, uint32_t size)
{
    if (h->tail) {
        if (!h->place)
            return false;
        h->since = h->place < size ? size - h->place : 0;
        h->place = UINT32_MAX;
    }
    if (h->since >= size)
        return false;
    if (h->place >= size)
        h->place = size - 1;
    return true;
}

enum { ATTACHMENT = 3 * OS_NAME_MAX + 64 };

/* attachment; filename*=UTF-8''... as RFC 6266 has it, or nothing. */
static unsigned attachment(const http_t *h, char more[ATTACHMENT])
{
    more[0] = 0;
    if (!h->dated)
        return 0;
    int n = snprintf(more, ATTACHMENT, "Content-Disposition: attachment; filename*=UTF-8''");
    for (const char *p = strrchr(h->path, '/') + 1; *p; ++p) {
        bool plain = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
                     strchr("-._~", *p);
        n += snprintf(more + n, ATTACHMENT - n, plain ? "%c" : "%%%02X", (uint8_t)*p);
    }
    return n + snprintf(more + n, ATTACHMENT - n, "\r\n");
}

/* The answer from the first byte of the range on, once the card is there. */
static void seek(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    char more[ATTACHMENT + sizeof "Accept-Ranges: bytes\r\nContent-Range: bytes -/\r\n" + 30];
    int there = file_reach(h->file, h->since);
    if (there < 0)
        return storage_error(net, h, buffer);
    if (!there)
        return;
    unsigned n = attachment(h, more);
    snprintf(more + n, sizeof more - n, "Accept-Ranges: bytes\r\nContent-Range: bytes %u-%u/%u\r\n",
             (unsigned)h->since, (unsigned)h->place, (unsigned)h->left);
    h->left = h->place - h->since + 1;
    reply(h, buffer, 0, (answer_t){.status = "206 Partial Content", .type = type_of(h->path), .more = more});
}

static void get(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    char more[ATTACHMENT];
    attachment(h, more);
    os_entry_t e;
    if (!os_look(h->path, &e))
        return storage_error(net, h, buffer);
    if (e.folder)
        return bad_path(net, h, buffer);
    if (!(h->file = os_open(h->path, OS_READ))) {
        /* Something writes to it, or has every place for a file. */
        if (os_error() == OS_FULL || (os_error() == OS_FAILED && !s3_card_foreign()))
            return error(net, h, buffer, CONFLICT, "busy");
        return storage_error(net, h, buffer);
    }
    h->left = e.size;
    if (h->ranged && fit_range(h, e.size)) {
        h->state = HTTP_SEEK;
        return;
    }
    if (h->ranged) {
        let_go(net, h);
        snprintf(more, sizeof more, "Content-Range: bytes */%u\r\n", (unsigned)e.size);
        return json(h, buffer, "416 Range Not Satisfiable",
                    portal_json_error(buffer + HEAD, SMALL, "bad_request"), more);
    }
    reply(h, buffer, 0, (answer_t){.status = OK, .type = type_of(h->path), .more = more});
}

/* Whether an upload may take this name. Asked before its body and again
 * before it goes there, since the card belongs to the device as well. */
static bool may_replace(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    os_entry_t e;
    if (!os_look(h->path, &e)) {
        if (os_error() == OS_NOT_FOUND)
            return true;
        storage_error(net, h, buffer);
    } else if (e.folder) {
        error(net, h, buffer, CONFLICT, "exists");
    } else if (h->dated && e.changed > h->since) {
        let_go(net, h);
        int n = snprintf((char *)buffer + HEAD, SMALL, "{\"error\":\"changed\",\"time\":%u}", (unsigned)e.changed);
        json(h, buffer, CONFLICT, n, NULL);
    } else if (file_held(h->path)) {
        error(net, h, buffer, CONFLICT, "busy");
    } else {
        return true;
    }
    return false;
}

static void finish_upload(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    if (!may_replace(net, h, buffer))
        return;
    os_file_t *file = h->file;
    h->file = NULL;
    if (!s3_temp_replace(file, h->path))
        return storage_error(net, h, buffer);
    answer_entry(net, h, buffer, h->path);
}

static void put(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    /* The folder first: without it the whole file would come for nothing. */
    os_entry_t e;
    char *slash = strrchr(h->path, '/');
    *slash = 0;
    bool there = os_look(slash == h->path ? "/" : h->path, &e);
    *slash = '/';
    if (!there)
        return storage_error(net, h, buffer);
    if (!e.folder)
        return missing(net, h, buffer);
    if (!may_replace(net, h, buffer))
        return;
    uint32_t free, total;
    if (volume_space(&free, &total) && h->expected > (uint64_t)free * 1024)
        return error(net, h, buffer, "413 Payload Too Large", "full");
    if (!(h->file = s3_temp_open())) {
        if (os_error() == OS_FULL)
            return error(net, h, buffer, CONFLICT, "busy");
        return storage_error(net, h, buffer);
    }
    h->state = HTTP_BODY;
    if (!h->expected)
        finish_upload(net, h, buffer);
}

static void delete(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    os_entry_t e;
    if (!os_look(h->path, &e))
        return storage_error(net, h, buffer);
    if (file_held(h->path))
        return error(net, h, buffer, CONFLICT, "busy");
    if (!os_remove(h->path)) {
        if (e.folder && os_error() == OS_FAILED && !s3_card_foreign())
            return error(net, h, buffer, CONFLICT, "not_empty");
        return storage_error(net, h, buffer);
    }
    json(h, buffer, OK, empty(buffer), NULL);
}

/* Whether `to` lies inside the folder `from`, with letter case ignored as
 * the card does. */
static bool inside(const char *from, const char *to)
{
    size_t n = strlen(from);
    return strlen(to) > n && to[n] == '/' && !strncasecmp(from, to, n);
}

static void move(s3_net_t *net, http_t *h, uint8_t *buffer, const char *to)
{
    os_entry_t e;
    if (!os_look(h->path, &e))
        return storage_error(net, h, buffer);
    if (inside(h->path, to))
        return bad_path(net, h, buffer);
    if (file_held(h->path))
        return error(net, h, buffer, CONFLICT, "busy");
    if (strcmp(h->path, to) && !os_rename(h->path, to))
        return storage_error(net, h, buffer);
    answer_entry(net, h, buffer, to);
}

/* --- Accounts --- */

/* The answer of settings.h, or its error in the words of the full Portal. */
static void settled(s3_net_t *net, http_t *h, uint8_t *buffer, int n, bool is_json)
{
    if (n >= 0) {
        h->from = net->room + ANSWER;
        h->left = n;
        reply(h, buffer, 0, (answer_t){.status = OK, .type = is_json ? JSON : "application/octet-stream"});
        return;
    }
    if (n == SETTINGS_NO_CARD)
        return no_card(net, h, buffer);
    let_go(net, h);
    n = snprintf((char *)buffer + HEAD, SMALL, "{\"error\":\"service\",\"code\":%d}", n);
    json(h, buffer, CONFLICT, n, NULL);
}

/* Whether a request of settings.h brings what somebody typed. A new action
 * does, until this list has it. */
static bool typed(const uint8_t *body, unsigned size)
{
    static const char *const none[] = {
        "settings", "keys", "drop", "access", "fields", "withdraw", "forget", "tidy", "agree",
    };
    const char *action = memchr(body, '\n', size), *end = (const char *)body + size;
    if (!action)
        return true;
    ++action;
    const char *rest = memchr(action, '\n', end - action);
    size_t n = (rest ? rest : end) - action;
    unsigned i = 0;
    while (i < sizeof none / sizeof *none && (strlen(none[i]) != n || memcmp(none[i], action, n)))
        ++i;
    if (i == sizeof none / sizeof *none)
        return true;
    if (strcmp(none[i], "agree") || !rest)
        return false;
    /* The owner's word on the servers, with nothing behind the digest. */
    const char *lines = memchr(rest + 1, '\n', end - rest - 1);
    return lines && lines + 1 != end;
}

/* --- Apps and the Store --- */

/* While an app is open, nobody changes the apps, their accounts or what
 * they may contact. */
static void app_open(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    error(net, h, buffer, CONFLICT, "app");
}

static void busy(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    error(net, h, buffer, "503 Service Unavailable", "busy");
}

/* The app may stand where the package was to go, and nothing may take the
 * place of a package that is open. The browser hears the reason. */
void http_yield(s3_net_t *net)
{
    shop_stop(&net->send, "app");
    if (net->holder && net->holder->state == HTTP_SHOP)
        shop_cut(net->room);
}

bool http_writes(const s3_net_t *net)
{
    return (shop_sending(&net->send) && !net->send.file) ||
           (net->holder && net->holder->state == HTTP_SHOP);
}

/* An install ends with the browser that began it, or with an app. */
void http_tick(s3_net_t *net)
{
    shop_send_t *s = &net->send;
    if (net->app)
        http_yield(net);
    if (!shop_sending(s))
        return;
    bool there = false;
    for (unsigned i = 0; i < PORTAL_SESSIONS; ++i)
        there |= net->auth.sessions[i].on && !memcmp(net->auth.sessions[i].hash, s->session, sizeof s->session);
    if (!there)
        shop_stop(s, "stopped");
    else if (net->now - s->since >= SHOP_WAITS)
        shop_stop(s, "cut");
}

/* Asked before the body and again once it is there. */
static bool next_piece(const s3_net_t *net, const http_t *h)
{
    return shop_takes(&net->send, h->hash, h->path, h->place, h->since, h->expected);
}

/* A step of shop.h is over. The file, if there is one, is read a sector in
 * each step, and the time for the room begins again as no peer slows it. */
static void shopped(s3_net_t *net, http_t *h, uint8_t *buffer, shop_t done)
{
    if (done == SHOP_MORE) {
        h->state = HTTP_SHOP;
        h->until = net->now + HOLD;
        return;
    }
    if (h->file)
        os_close(h->file);
    h->file = NULL;
    if (done == SHOP_INVALID)
        return error(net, h, buffer, BAD_REQUEST, "bad_request");
    if (done == SHOP_CONFLICT)
        return error(net, h, buffer, CONFLICT, "conflict");
    if (done == SHOP_BUSY)
        return busy(net, h, buffer);
    if (done == SHOP_APP)
        return app_open(net, h, buffer);
    h->from = shop_text(net->room, &h->left);
    if (!h->left)
        return error(net, h, buffer, "500 Internal Server Error", "internal");
    reply(h, buffer, 0, (answer_t){.status = OK, .type = JSON});
}

static void shop_open(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    os_entry_t e;
    if (h->place && net->app)
        return app_open(net, h, buffer);
    if (h->place && shop_sending(&net->send))
        return busy(net, h, buffer); /* Both would write to the same free pages. */
    if (!os_look(h->path, &e))
        return storage_error(net, h, buffer);
    if (e.folder)
        return bad_path(net, h, buffer);
    if (!(h->file = os_open(h->path, OS_READ)))
        return storage_error(net, h, buffer);
    shopped(net, h, buffer, shop_file(net->room, h->file, e.size, h->place));
}

/* --- Requests --- */

/* What needs the room or a place for a file waits its turn. The peer keeps
 * the body meanwhile. */
static void start(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    bool stored = h->handler == PORTAL_STORE && h->posted; /* It needs both. */
    bool file = h->handler == PORTAL_FILE_GET || h->handler == PORTAL_FILE_PUT || stored;
    if ((file && !may_open(net)) || ((!file || stored) && !take_room(net, h))) {
        h->state = HTTP_WAIT;
        h->until = net->now + QUIET;
        if (net->now - h->began >= PATIENCE)
            busy(net, h, buffer);
        return;
    }
    switch (h->handler) {
    case PORTAL_FILES: return begin_list(net, h, buffer);
    case PORTAL_FILE_GET: return get(net, h, buffer);
    case PORTAL_FILE_PUT: return put(net, h, buffer);
    case PORTAL_STORE:
        if (stored)
            shop_open(net, h, buffer);
        else
            h->state = HTTP_BODY;
        return;
    case PORTAL_APPS:
        if (!h->posted)
            return shopped(net, h, buffer, shop_apps(net->room, h->place));
        settled(net, h, buffer, settings_apps(net->room, ROOM, ANSWER), true);
        return;
    case PORTAL_SETTINGS:
        if (h->posted)
            h->state = HTTP_BODY;
        else
            settings(net, h, buffer);
        return;
    case PORTAL_NETWORKS:
        if (h->posted)
            h->state = HTTP_BODY;
        else
            networks(net, h, buffer);
        return;
    default: /* PORTAL_SERVICE and PORTAL_STORE_PACKAGE */
        h->state = HTTP_BODY;
    }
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

static void request(s3_net_t *net, http_t *h, uint8_t *buffer)
{
    char *cursor = (char *)buffer, *method = line(&cursor);
    char *target = method ? strchr(method, ' ') : NULL;
    if (!target)
        return invalid(net, h, buffer);
    *target++ = 0;
    char *version = strchr(target, ' ');
    if (!version || strcmp(version, " HTTP/1.1"))
        return invalid(net, h, buffer);
    *version = 0;
    portal_method_t verb = portal_method(method);
    portal_route_t r = portal_route(verb, target, strlen(target));
    char *host = NULL, *origin = NULL, *auth = NULL, *cookie = NULL, *length = NULL, *match = NULL,
         *agent = NULL, *coding = NULL, *range = NULL, *condition = NULL,
         *upgrade = NULL, *key_given = NULL, *protocol = NULL;
    const struct { const char *name; char **value; } known[] = {
        {"Host", &host}, {"Origin", &origin}, {"Authorization", &auth}, {"Cookie", &cookie},
        {"Content-Length", &length}, {"If-None-Match", &match}, {"User-Agent", &agent},
        {"Transfer-Encoding", &coding}, {"Range", &range}, {"If-Range", &condition},
        {"Upgrade", &upgrade}, {"Sec-WebSocket-Key", &key_given}, {"Sec-WebSocket-Version", &protocol},
    };
    for (;;) {
        char *key = line(&cursor);
        if (!key)
            return invalid(net, h, buffer);
        if (!*key)
            break;
        char *value = strchr(key, ':');
        if (!value || key == value)
            return invalid(net, h, buffer);
        *value++ = 0;
        for (const char *k = key; *k; ++k)
            if (*k <= 32 || *k >= 127)
                return invalid(net, h, buffer);
        while (*value == ' ' || *value == '\t')
            ++value;
        for (size_t i = 0; i < sizeof known / sizeof *known; ++i) {
            if (!same(key, known[i].name))
                continue;
            if (*known[i].value)
                return invalid(net, h, buffer);
            *known[i].value = value;
        }
    }
    if (coding || (length && !decimal(length, &h->expected)))
        return invalid(net, h, buffer);
    if (!host || !portal_host_ok_named(host, strlen(host), net_address(net), portal_mdns_held(&net->dns)))
        return error(net, h, buffer, "421 Misdirected Request", "host");
    char token[PORTAL_TOKEN_HEX + 1];
    bool bearer = auth && portal_bearer(auth, strlen(auth), token);
    if (!portal_origin_ok(verb, r.websocket, origin, origin ? strlen(origin) : 0, host, strlen(host),
                          bearer || r.no_origin))
        return error(net, h, buffer, "403 Forbidden", "origin");
    if (r.handler == PORTAL_NOT_FOUND)
        return missing(net, h, buffer);
    if (r.handler == PORTAL_NO_METHOD) {
        if (target[0] == '/' && strncmp(target, "/api", 4))
            return not_found(h, buffer);
        return error(net, h, buffer, "405 Method Not Allowed", "bad_request");
    }
    h->until = net->now + QUIET;
    if (r.handler == PORTAL_STATIC)
        return web(net, h, buffer, &r, match);
    if (bearer || (cookie && portal_cookie(cookie, strlen(cookie), token)))
        h->session = portal_auth_find(&net->auth, token, PORTAL_TOKEN_HEX, seconds() / 86400);
    if (r.session && h->session < 0)
        return error(net, h, buffer, "401 Unauthorized", "auth");
    if (h->session >= 0)
        memcpy(h->hash, net->auth.sessions[h->session].hash, sizeof h->hash);

    /* Whatever is needed later leaves the buffer here. A body that nothing
     * asks for is dropped once the answer is there. */
    h->handler = r.handler;
    h->began = net->now;
    uint32_t timer = 0;
    bool marked;
    h->alone = number(&r, "auto", &timer, &marked) && timer == 1;
    switch (r.handler) {
    case PORTAL_HELLO: return hello(net, h, buffer);
    case PORTAL_STATUS: return status(net, h, buffer);
    case PORTAL_TIME: return take_time(net, h, buffer, &r);
    case PORTAL_PAIR: {
        if (h->expected > 256)
            return invalid(net, h, buffer);
        size_t n = agent ? strnlen(agent, sizeof h->path - 1) : 0;
        if (n)
            memcpy(h->path, agent, n);
        h->path[n] = 0;
        h->state = HTTP_BODY;
        if (!h->expected)
            invalid(net, h, buffer);
        return;
    }
    case PORTAL_LOGOUT: case PORTAL_LOGOUT_ALL:
        if (r.handler == PORTAL_LOGOUT_ALL)
            portal_auth_logout_all(&net->auth);
        else
            portal_auth_logout(&net->auth, h->session);
        h->session = -1;
        return json(h, buffer, OK, empty(buffer),
                    "Set-Cookie: sumi=; Max-Age=0; Path=/; HttpOnly; SameSite=Strict\r\n");
    case PORTAL_EXTENSIONS: /* No app brings a window yet. */
        return json(h, buffer, OK, snprintf((char *)buffer + HEAD, SMALL, "{\"extensions\":[],\"folders\":{}}"), NULL);
    case PORTAL_DEV:
        return json(h, buffer, OK, snprintf((char *)buffer + HEAD, SMALL, "{\"on\":false}"), NULL);
    case PORTAL_DEV_SYSTEM:
        return error(net, h, buffer, "403 Forbidden", "dev_off");
    case PORTAL_APPS: {
        uint32_t accounts = 0;
        bool given;
        if (verb == PORTAL_POST) /* Only the device opens apps while the Portal runs. */
            return error(net, h, buffer, CONFLICT, "portal");
        if (!number(&r, "accounts", &accounts, &given) || !number(&r, "offset", &h->place, &given))
            return invalid(net, h, buffer);
        h->posted = accounts == 1; /* The apps with an account, all at once. */
        return start(net, h, buffer);
    }
    case PORTAL_STORE: {
        size_t given = 0;
        char path[2];
        bool named;
        if (verb == PORTAL_GET)
            return json(h, buffer, OK, shop_status(buffer + HEAD, SMALL, &net->send, h->hash), NULL);
        h->path[0] = 0;
#ifdef S3_STORE_DEV
        if (r.query_size == 6 && !memcmp(r.query, "list=1", 6)) {
            _Static_assert(OFFICIAL_MAX + OFFICIAL_SIGNATURE <= ROOM && (int)OFFICIAL_SIGNATURE >= (int)SHOP_BODY,
                           "a signed list fits the room and is longer than any command");
            if (h->expected <= OFFICIAL_SIGNATURE || h->expected > OFFICIAL_MAX + OFFICIAL_SIGNATURE)
                return invalid(net, h, buffer);
            return start(net, h, buffer);
        }
        portal_query_t filter = portal_query(r.query, r.query_size, "version", h->path, OFFICIAL_VERSION, &given);
        if (filter != PORTAL_QUERY_MISSING && (filter != PORTAL_QUERY_OK || !given || strlen(h->path) != given))
            return invalid(net, h, buffer);
#endif
        h->posted = portal_query(r.query, r.query_size, "path", path, sizeof path, &given) != PORTAL_QUERY_MISSING;
        if (h->posted ? !number(&r, "token", &h->place, &named) || (named && !h->place)
                      : !h->expected || h->expected > SHOP_BODY)
            return invalid(net, h, buffer);
        if (h->posted && !path_of(net, h, buffer, &r, "path", h->path))
            return;
        return start(net, h, buffer);
    }
    case PORTAL_STORE_PACKAGE: {
        portal_store_request_t piece;
        if (!portal_store_piece(&piece, r.query, r.query_size, h->expected))
            return invalid(net, h, buffer);
        memcpy(h->path, piece.id, sizeof piece.id);
        h->place = piece.token;
        h->since = piece.offset;
        if (net->app)
            return app_open(net, h, buffer);
        if (!next_piece(net, h))
            return error(net, h, buffer, CONFLICT, "conflict");
        return start(net, h, buffer);
    }
    case PORTAL_SETTINGS:
        h->posted = verb == PORTAL_POST;
        if (h->posted && (!h->expected || h->expected > PATCH))
            return invalid(net, h, buffer);
        return start(net, h, buffer);
    case PORTAL_NETWORKS:
        if (!networks_there())
            return missing(net, h, buffer);
        if (verb == PORTAL_DELETE)
            return network_kept(net, h, buffer, networks_forget(&r));
        h->posted = verb == PORTAL_POST;
        if (h->posted && net->wifi)
            return cable(net, h, buffer);
        if (h->posted && (!h->expected || h->expected > NETWORKS_BODY))
            return invalid(net, h, buffer);
        return start(net, h, buffer);
    case PORTAL_SERVICE:
        if (!h->expected)
            return invalid(net, h, buffer);
        if (h->expected >= SETTINGS_BODY)
            return settled(net, h, buffer, OS_TOO_LARGE, false);
        if (net->app)
            return app_open(net, h, buffer);
        return start(net, h, buffer);
    case PORTAL_FILES: {
        bool given;
        if (!path_of(net, h, buffer, &r, "path", h->path) || hidden(net, h, buffer))
            return;
        if (!number(&r, "after", &h->place, &given))
            return invalid(net, h, buffer);
        return start(net, h, buffer);
    }
    case PORTAL_FILE_GET: {
        uint32_t download = 0;
        bool given;
        if (!path_of(net, h, buffer, &r, "path", h->path) || hidden(net, h, buffer))
            return;
        if (!number(&r, "download", &download, &given))
            return invalid(net, h, buffer);
        h->dated = download == 1; /* As a download, with its name. */
        if (range && !condition) /* No answer has a tag that a condition could name. */
            read_range(h, range);
        return start(net, h, buffer);
    }
    case PORTAL_FILE_PUT:
        if (!path_of(net, h, buffer, &r, "path", h->path) || !may_change(net, h, buffer, h->path, true))
            return;
        if (!length || !number(&r, "since", &h->since, &h->dated))
            return invalid(net, h, buffer);
        return start(net, h, buffer);
    case PORTAL_FILE_DELETE:
        if (path_of(net, h, buffer, &r, "path", h->path) && may_change(net, h, buffer, h->path, false))
            delete(net, h, buffer);
        return;
    case PORTAL_FOLDER:
        if (!path_of(net, h, buffer, &r, "path", h->path) || !may_change(net, h, buffer, h->path, true))
            return;
        if (!os_make_folder(h->path))
            return storage_error(net, h, buffer);
        return answer_entry(net, h, buffer, h->path);
    case PORTAL_MOVE: {
        char to[PORTAL_PATH_MAX + 1];
        if (path_of(net, h, buffer, &r, "from", h->path) && path_of(net, h, buffer, &r, "to", to) &&
            may_change(net, h, buffer, h->path, false) && may_change(net, h, buffer, to, true))
            move(net, h, buffer, to);
        return;
    }
    case PORTAL_SCREEN:
        if (!upgrade || !same(upgrade, "websocket") || !protocol || strcmp(protocol, "13") ||
            !key_given || strlen(key_given) != 24 || h->expected)
            return invalid(net, h, buffer);
        return watch_open(net, h, buffer, key_given);
    default:
        return missing(net, h, buffer);
    }
}

static bool current(const s3_net_t *net, const http_t *h)
{
    if (h->session < 0)
        return true;
    const portal_session_t *s = &net->auth.sessions[h->session];
    return s->on && !memcmp(s->hash, h->hash, sizeof h->hash);
}

static unsigned head(s3_net_t *net, http_t *h, const uint8_t *data, unsigned size, uint8_t *buffer)
{
    unsigned took = 0;
    while (took < size) {
        uint8_t c = data[took++];
        if (h->used >= SEND - 1 || (c < 32 && c != '\r' && c != '\n' && c != '\t') ||
            (c == '\n' && (!h->used || buffer[h->used - 1] != '\r'))) {
            invalid(net, h, buffer);
            break;
        }
        buffer[h->used++] = c;
        if (h->used >= 4 && !memcmp(buffer + h->used - 4, "\r\n\r\n", 4)) {
            buffer[h->used] = 0;
            h->used = 0;
            request(net, h, buffer);
            break;
        }
    }
    return took;
}

static unsigned body(s3_net_t *net, http_t *h, const uint8_t *data, unsigned size, uint8_t *buffer)
{
    if (size > h->expected - h->used) {
        invalid(net, h, buffer);
        return size;
    }
    if (h->handler == PORTAL_FILE_PUT) {
        if (size && !os_write(h->file, data, size)) {
            storage_error(net, h, buffer);
            return size;
        }
    } else {
        memcpy((h->handler == PORTAL_PAIR ? buffer : net->room) + h->used, data, size);
    }
    h->used += size;
    if (h->used < h->expected)
        return size;
    if (h->handler == PORTAL_FILE_PUT) {
        finish_upload(net, h, buffer);
    } else if (h->handler == PORTAL_PAIR) {
        pair(net, h, buffer);
    } else if (h->handler == PORTAL_SETTINGS) {
        settings(net, h, buffer);
    } else if (h->handler == PORTAL_NETWORKS) {
        network_kept(net, h, buffer, networks_keep(net->room, h->used));
    } else if (h->handler == PORTAL_STORE) {
#ifdef S3_STORE_DEV
        /* Only the bounded list request above admits more than SHOP_BODY. */
        if (h->used > SHOP_BODY) {
            if (net->app || shop_sending(&net->send)) {
                shopped(net, h, buffer, net->app ? SHOP_APP : SHOP_BUSY);
                return size;
            }
            const size_t n = h->used - OFFICIAL_SIGNATURE;
            official_result_t result = s3_official_offer(net->room, n, net->room + n, OFFICIAL_SIGNATURE);
            if (result == OFFICIAL_OK || result == OFFICIAL_SAME || result == OFFICIAL_OLDER)
                json(h, buffer, OK, empty(buffer), NULL);
            else
                invalid(net, h, buffer);
            return size;
        }
#endif
        const shop_by_t by = {h->hash, net->now, may_open(net), net->app, h->path};
        shopped(net, h, buffer, shop_command(net->room, h->used, &net->send, by));
    } else if (h->handler == PORTAL_STORE_PACKAGE) {
        shopped(net, h, buffer, net->app ? SHOP_APP : next_piece(net, h) ?
                shop_piece(net->room, h->used, &net->send, net->now, &h->file) : SHOP_CONFLICT);
    } else if (net->app) {
        app_open(net, h, buffer);
    } else if (net->wifi && typed(net->room, h->used)) {
        cable(net, h, buffer);
    } else {
        bool is_json;
        int n = settings_call(net->room, ROOM, h->used, ANSWER, &is_json);
        settled(net, h, buffer, n, is_json);
    }
    return size;
}

unsigned http_input(s3_net_t *net, http_t *h, const uint8_t *data, unsigned size, uint8_t *buffer)
{
    unsigned took = size; /* Bytes after the request are dropped, never parsed again. */
    if (h->state == HTTP_WATCH) {
        /* Its answers to our pings say that it is there. Watching is no use of
         * the Portal over Wi-Fi, which asked() counts. */
        if (!current(net, h) && !h->live.end)
            h->live.end = 1008;
        took = watch_input(net, h, data, size);
        if (took)
            h->until = net->now + QUIET;
        return took;
    }
    if (h->state != HTTP_HEAD && h->state != HTTP_REPLY && !current(net, h)) {
        h->session = -1;
        error(net, h, buffer, "401 Unauthorized", "auth");
    }
    switch (h->state) {
    case HTTP_HEAD: took = head(net, h, data, size, buffer); break;
    case HTTP_WAIT: took = 0; start(net, h, buffer); break;
    case HTTP_BODY: if (size) took = body(net, h, data, size, buffer); break;
    case HTTP_LIST: list(net, h, buffer); break;
    case HTTP_SEEK: seek(net, h, buffer); break;
    case HTTP_SHOP: shopped(net, h, buffer, shop_step(net->room, h->file)); break;
    default: return took;
    }
    if (took || h->state == HTTP_REPLY) {
        moved(net, h);
        asked(net, h);
    }
    return took;
}

int http_output(s3_net_t *net, http_t *h, uint8_t *out, unsigned room)
{
    if (!current(net, h))
        return -1;
    unsigned n = h->ready; /* Already there. */
    h->ready = 0;
    if (!n) {
        n = h->left < room ? h->left : room;
        if (h->file) {
            if (os_read(h->file, out, n) != n)
                return -1;
        } else {
            memcpy(out, h->from, n);
            h->from += n;
        }
        h->left -= n;
    }
    if (!h->left)
        let_go(net, h);
    moved(net, h);
    asked(net, h);
    return n;
}
