/* What the parts of the portal on the device share: the block of memory it takes while it is on,
 * the server, the card and the live screen. The pure parts in src/ know nothing of these. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_http_server.h"
#include "ff.h"
#include "portal/auth.h"
#include "portal/device.h"
#include "radio/radio.h"

enum {
    /* Bodies of requests, folder listings and pieces of files go through here, one request at a
     * time, since the server has one task. */
    WORK_SIZE = 6 * 1024,
    /* Encoded groups of the live screen on their way to the browsers. A whole system screen in
     * runs fits many times; a picture of an app in raw pixels comes over a few pictures. */
    RING_SIZE = 16 * 1024,
    VIEWERS = 2,
};

/* Everything the portal takes while it is on, in one block that is given back when it stops. It is
 * taken from the Settings screen, where no app is open, so it cannot split the memory of one. The
 * card reads into the file and folder here, so the block is in memory that DMA can reach. */
typedef struct {
    bool https;
    portal_auth_t auth;
    wifi_facts_t wifi; /* 1.4 KB, too much for a stack. */
    uint8_t blob[PORTAL_BLOB_SIZE];
    FIL file;
    FF_DIR dir;
    char value[1024];    /* A Cookie or Authorization header, as long as a request header may be. */
    char header[3 * 256 + 40]; /* Content-Disposition of a download, with the name escaped. */
    __attribute__((aligned(4))) uint8_t work[WORK_SIZE];
    __attribute__((aligned(4))) uint8_t ring[RING_SIZE];
} block_t;

extern block_t *portal_block;
extern portal_port_t portal_port;
extern httpd_handle_t portal_server;

/* --- portal.c --- */

/* The mDNS name the portal holds now, lowercase, or empty. */
void portal_host_name(char out[PORTAL_HOST_MAX + 1]);
/* The address the device has now, as a << 24 | ... | d. */
uint32_t portal_address_now(void);
/* The language of the screens, "pl" or "en", and the version of the system. */
void portal_language(char out[3]);
const char *portal_version(void);
/* The sessions changed: keeps them in NVS. */
void portal_store(void);
/* Days since 1970 in UTC, 0 while the clock is not set; seconds of a clock that only goes on. */
uint16_t portal_day(void);
uint32_t portal_seconds(void);
/* UTC seconds, 0 while the clock is not set. */
int64_t portal_utc(void);
/* Locks the facts the screen tells and the sessions, which several tasks use. */
void portal_lock(void);
void portal_unlock(void);
/* The status of section 3, written into `out`. Returns its length, 0 if it did not fit. */
size_t portal_status_json(char *out, size_t size);

/* A pairing drew a new code: the screen shows it. */
void portal_code_changed(void);
/* Whether a hash failed since the last call, which clears it. A failed hash matches no session. */
bool portal_hash_failed(void);
/* Wakes the portal's task without waiting, from any task. */
void portal_poke(void);

/* --- server.c --- */

bool http_start(void);
void http_stop(void);
/* The Host check of section 1, in one place. */
bool http_host_ok(const char *host, size_t size);
/* Sends a JSON answer of `status`, such as "200 OK", with the headers every API answer has. */
esp_err_t http_json(httpd_req_t *req, const char *status, const char *json, size_t size);
esp_err_t http_error(httpd_req_t *req, const char *status, const char *word);
/* The common headers of section 7, on any answer. */
void http_headers(httpd_req_t *req);
/* The headers of a file of an app's window instead: a sandbox with no origin of its own and no
 * network, framed only by the Portal's own page. */
void http_sandboxed(httpd_req_t *req);
/* A piece of the body, as httpd_req_recv, counted so that an answer knows whether all was read.
 * A wait longer than the server's timeout is a failure: no client holds the server's task. */
int http_recv(httpd_req_t *req, void *out, size_t size);

/* --- card.c: section 4. Each answers the request. --- */

esp_err_t web_files(httpd_req_t *req, const char *query, size_t size);
esp_err_t web_get(httpd_req_t *req, const char *query, size_t size);
esp_err_t web_put(httpd_req_t *req, const char *query, size_t size);
esp_err_t web_delete(httpd_req_t *req, const char *query, size_t size);
esp_err_t web_folder(httpd_req_t *req, const char *query, size_t size);
esp_err_t web_move(httpd_req_t *req, const char *query, size_t size);
/* A file of an app's window, /x/<id>/<name>, from the firmware or from /apps/<id>.portal. */
esp_err_t web_extension(httpd_req_t *req, const char *path, size_t size);
/* The ids of the windows there are, as {"extensions":[...]}. */
esp_err_t web_extensions(httpd_req_t *req);

/* --- live.c: section 5. --- */

void watch_start(void);
void watch_stop(void);
/* A browser that opened the socket of the screen. False when two watch already. */
bool watch_add(int fd, int session);
void watch_remove(int fd);
/* Closes the sockets of a session, or of all with -1, with a close code: 1008 after a logout.
 * In the server's task. */
void watch_close(int session, uint16_t code);
/* From the portal's task before the server stops: every browser that watches gets 1001. */
void watch_going(void);
/* Called by the portal's task when the screen task told it something. */
void watch_tick(void);
/* Milliseconds until watch_tick wants to run again, or -1 for no hurry. */
int watch_due(void);
