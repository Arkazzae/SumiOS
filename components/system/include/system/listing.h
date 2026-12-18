/* What a source offers, read from its sumios.json as it downloads, and one of its apps written to
 * flash as it downloads. docs/apps.md has the format.
 *
 * Nothing here knows the device, so it is tested on a computer. The device gives the hash. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "shell/link.h"
#include "system/catalog.h"
#include "update/json.h"

enum { LISTING_FORMAT = 1, LISTING_BYTES_MAX = 4 * 1024 * 1024 };

/* Reads the index into `apps`. For each app it keeps the first version, newest first, whose
 * interface this system runs, or else the first one. An app or a version that is broken or too
 * long for its field is left out. Count valid offers across the whole file, but decode
 * icons and keep offers only for one window or a single requested id. */
typedef struct {
    json_t json;
    link_app_t *apps;
    uint8_t count, max;
    uint32_t skip, total, bytes;
    const char *wanted; /* A single id instead of a page, or NULL. */
    bool active, valid_id, has_name, matches, duplicate;
    const char *language;
    uint16_t api; /* The newest interface this system runs. The oldest is 1. */
    bool format;  /* The index said its format, and it is this one. */
    bool named;   /* The app has its name in `language`. */
    bool localized; /* The index provided a summary in that language. */
    bool seen;    /* The app has a version already, */
    bool chosen;  /* and it is one this system runs. */
    bool app_ok, icon_ok;
    /* The version being read: what it has said, and nothing was wrong. */
    uint8_t fields;
    bool good;
    char version[16];
    uint32_t api_of, size;
    uint8_t sha256[32];
    char file[LINK_APP_FILE_MAX + 1];
} listing_reader_t;

void listing_start(listing_reader_t *r, link_app_t *apps, int max, const char *language,
                   unsigned api);

/* Skip this many valid offers, then keep up to max. total includes both sides of the page. */
void listing_page(listing_reader_t *r, link_app_t *apps, int max, uint32_t skip,
                  const char *language, unsigned api);

/* Keep at most one offer. The caller keeps id alive through listing_end.
 * Repeated valid offers of the requested id make the selection ambiguous and fail. */
void listing_select(listing_reader_t *r, link_app_t *app, const char *id,
                    const char *language, unsigned api);

/* As download_piece_t: false once the reader has stopped. */
bool listing_feed(void *reader, const uint8_t *bytes, size_t size);

/* After the last piece: the number of apps, or -1 when it was not one whole index of this
 * format. */
int listing_end(listing_reader_t *r);

/* Sets `have` and the state of each app from what is installed, for a system that runs the
 * interfaces 1 to `api`. */
void listing_compare(link_app_t *apps, int count, const catalog_t *c, unsigned api);

/* One app being downloaded into free pages, its hash taken as it comes. */
typedef struct {
    catalog_t *catalog;
    catalog_writer_t writer;
    uint32_t page;
    const char *why; /* Why a piece was not written, or NULL. */
    void (*hash)(void *context, const void *bytes, size_t size);
    void *context;
} listing_install_t;

/* Finds room for `app`, keeping `hash` and `context`. False when there is none, with the pages it
 * needs and the most there are in a row. */
bool listing_install_start(listing_install_t *in, catalog_t *c, const link_app_t *app,
                           uint32_t *need, uint32_t *most);

/* As download_piece_t: hashes and writes the next bytes. False when they cannot be written. */
bool listing_install_piece(void *install, const uint8_t *bytes, size_t size);

/* Once every byte is there: with the SHA-256 of all of them, writes the first word if it is the one
 * the index names, and the package is whole. Until then nothing was installed. NULL if the app is
 * there, otherwise why not. catalog_keep finishes it. */
const char *listing_install_end(listing_install_t *in, const link_app_t *app,
                                const uint8_t digest[32]);
