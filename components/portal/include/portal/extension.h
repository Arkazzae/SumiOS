/* The window an app brings to the Portal: one file next to its package, made by
 * tools/apps/portal.py, which gives the layout. It holds up to 16 gzipped files, the window's page,
 * its scripts and its portal.json, in at most 64 KiB. The device reads only the header and the
 * table, then sends each file as it is, with Content-Encoding: gzip.
 *
 * The browser asks for a file as /x/<id>/<name>. The firmware carries the windows of its own
 * services; any other comes from /apps/<id>.portal on the card. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "portal/settings.h"
#include "portal/store.h"

enum {
    PORTAL_EXTENSION_HEAD = 48,
    PORTAL_EXTENSION_ROW = 32,
    PORTAL_EXTENSION_FILES = 16,
    PORTAL_EXTENSION_MAX = 64 * 1024,
    /* Enough of the start of any extension to find every file in it. */
    PORTAL_EXTENSION_TABLE = PORTAL_EXTENSION_HEAD + PORTAL_EXTENSION_ROW * PORTAL_EXTENSION_FILES,
    PORTAL_EXTENSION_ID = 16,   /* An app id and its zero. */
    PORTAL_EXTENSION_NAME = 24, /* A file name and its zero. */
    PORTAL_EXTENSION_CARD_PATH = 6 + PORTAL_EXTENSION_ID + 7, /* "/apps/<id>.portal" and its zero. */
};

/* A window the firmware carries, as tools/portal/pack.py writes it into the web table: its files
 * apart, so that the parts windows share, such as sumi.js, are in the firmware once. */
typedef struct {
    const char *name;
    const uint8_t *data;
    uint32_t size;
} portal_extension_file_t;

typedef struct {
    const char *id;
    const portal_extension_file_t *files;
    uint32_t count;
} portal_extension_t;

/* "/x/<id>/<name>" of `size` bytes: true with the id and the file name, both as the format allows
 * them. */
bool portal_extension_path(const char *path, size_t size, char id[PORTAL_EXTENSION_ID],
                           char name[PORTAL_EXTENSION_NAME]);

/* Where `name` lies in an extension of `size` bytes made for the app `id`. `head` holds its first
 * `n` bytes: the whole file, or at least PORTAL_EXTENSION_TABLE of a longer one. False when the
 * header or the table is not exactly as tools/apps/portal.py writes them, or no such file is in it. */
bool portal_extension_find(const uint8_t *head, size_t n, uint32_t size, const char *id,
                           const char *name, uint32_t *offset, uint32_t *length);

/* The file `name` of a carried window, or NULL when the window has none. */
const portal_extension_file_t *portal_extension_carried(const portal_extension_t *window,
                                                        const char *name);

/* The Content-Type of a file name the format allows. */
const char *portal_extension_type(const char *name);

/* Whether a name in /apps on the card is "<id>.portal": true with the id. */
bool portal_extension_card_name(const char *name, char id[PORTAL_EXTENSION_ID]);

/* "/apps/<id>.portal" for an id the format allows, and false for any other. It is the only card
 * path the unpaired /x/ ever opens. */
bool portal_extension_card_path(const char *id, char path[PORTAL_EXTENSION_CARD_PATH]);

/* Whether a window on the card may take `id`: never the id of one of the Portal's own windows or
 * service clients, of a word its service API takes in the place of an id, or of a window the
 * firmware carries. So a stray file never reaches a system service's calls under a borrowed id. */
bool portal_extension_card_id(const char *id, const portal_extension_t *carried, size_t count);

/* Where a window came from, as the device found out itself. */
typedef enum {
    PORTAL_EXTENSION_BUILTIN,  /* Carried by the firmware. */
    PORTAL_EXTENSION_OFFICIAL, /* On the card, its size and SHA-256 on the signed official list. */
    PORTAL_EXTENSION_FOREIGN,  /* On the card and nothing more is known. */
} portal_extension_origin_t;

/* The folder on the card whose files the window may ask the Portal to move, or NULL. This is the
 * whole rule: only the id ftp, only /ftp, and never a foreign window, on any build. The Portal's
 * page asks the person and makes the calls; the window learns no path and no name on the card. */
const char *portal_extension_folder(const char *id, portal_extension_origin_t origin);

/* Whether an app with `id` is installed, in flash or as a package on the card: it pages through the
 * ids the system lists, with `shop` as portal_port_t gives it. `r` comes filled in as the caller
 * sends store requests. PS_OK when it is, PS_CONFLICT when it is not, else what `shop` said. */
portal_result_t portal_extension_installed(portal_result_t (*shop)(portal_store_request_t *),
                                           portal_store_request_t *r, const char *id);
