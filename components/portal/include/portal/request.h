/* What the portal makes of a request before it does anything: which handler takes it, whether it
 * needs a session, and the two checks of section 1 of the HTTP contract. Headers come in as the
 * server gives them, as bytes with a length; a missing header is NULL.
 *
 * The order on the device: portal_host_ok, then portal_origin_ok, then the route, then the session
 * of the token from portal_bearer or portal_cookie. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "portal/auth.h"

typedef enum {
    PORTAL_GET,
    PORTAL_POST,
    PORTAL_PUT,
    PORTAL_DELETE,
    PORTAL_OTHER_METHOD,
} portal_method_t;

typedef enum {
    PORTAL_STATIC, /* A file of the web bundle, by the path. */
    PORTAL_HELLO,
    PORTAL_PAIR,
    PORTAL_LOGOUT,
    PORTAL_LOGOUT_ALL,
    PORTAL_STATUS,
    PORTAL_TIME, /* The computer's clock. */
    PORTAL_APPS,
    PORTAL_SETTINGS,
    PORTAL_SERVICE,
    PORTAL_NETWORKS, /* The known ones of Wi-Fi. */
    PORTAL_STORE,
    PORTAL_STORE_PACKAGE, /* A piece of a package. */
    PORTAL_FILES,
    PORTAL_FILE_GET,
    PORTAL_FILE_PUT,
    PORTAL_FILE_DELETE,
    PORTAL_FOLDER,
    PORTAL_MOVE,
    PORTAL_SCREEN, /* WebSocket. */
    PORTAL_DEV,
    PORTAL_DEV_SYSTEM,
    PORTAL_LOG, /* WebSocket. */
    PORTAL_EXTENSIONS, /* The ids of the windows apps bring, see portal/extension.h. */
    PORTAL_NOT_FOUND,  /* Under /api, or not a path at all. Never a static file. */
    PORTAL_NO_METHOD,  /* A path that is there, with another method. */
} portal_handler_t;

typedef struct {
    portal_handler_t handler;
    bool session;   /* Only with a session. */
    bool websocket; /* Its GET is an upgrade, which needs the Origin check as well. */
    /* May come without an Origin even without a bearer token: only pairing, where the code from
     * the screen is the proof, so that the command line can pair as a browser does. */
    bool no_origin;
    /* The request target before any '?', and what follows it, without the '?'. Both point into the
     * target; the query is empty when there is none. */
    const char *path, *query;
    size_t path_size, query_size;
} portal_route_t;

portal_method_t portal_method(const char *name);

/* Which handler takes a request target such as /api/files?path=/notes. */
portal_route_t portal_route(portal_method_t method, const char *target, size_t size);

/* The Host header names this device: its IPv4 address `address` (a.b.c.d as a << 24 | ...), with or
 * without :80, or sumi.local in any letter case. */
bool portal_host_ok(const char *host, size_t host_size, uint32_t address);

/* The same with the mDNS name the device holds now, such as sumi-2.local after another device took
 * sumi.local. `name` is lowercase; the Host may have any letter case but no port. A NULL or empty
 * name lets only the address pass, as while no name is held. */
bool portal_host_ok_named(const char *host, size_t host_size, uint32_t address, const char *name);

/* Whether a request may come from where it says. POST, PUT, DELETE and WebSocket upgrades need an
 * Origin of exactly http:// and the Host, or no Origin at all when `without` is true: pass a
 * bearer token's presence or the route's no_origin. */
bool portal_origin_ok(portal_method_t method, bool websocket, const char *origin,
                      size_t origin_size, const char *host, size_t host_size, bool without);

/* Same check using the active listener's scheme. */
bool portal_origin_for(bool https, portal_method_t method, bool websocket, const char *origin,
                       size_t origin_size, const char *host, size_t host_size, bool without);

/* The token of `Authorization: Bearer <token>`, as 32 lowercase hex digits and a zero. False for
 * any other header, or one whose token has another form. */
bool portal_bearer(const char *header, size_t size, char token[PORTAL_TOKEN_HEX + 1]);

/* The token of the cookie called sumi in a Cookie header, as for portal_bearer. The first one
 * counts. */
bool portal_cookie(const char *header, size_t size, char token[PORTAL_TOKEN_HEX + 1]);
