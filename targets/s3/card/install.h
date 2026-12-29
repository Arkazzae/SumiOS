/* Installing and removing an app, for the Portal's Store (net/shop.h) and the
 * one on the device (svc/app_store.h). What an app may be is not decided here:
 * the caller has a line of the signed list, and only those bytes get in.
 *
 * With a card the package goes to /apps under the Store's own name, and is
 * then copied to flash. Without one it goes to flash alone. Until the last
 * byte is there and the SHA-256 is right, its bytes are in a file without a
 * name or in free pages where nothing takes them for an app. So wherever it
 * ends, the version before is still whole.
 *
 * Every call works in s3_install_room_t, which holds nothing between them
 * except where it says so. Nothing here waits: the caller goes piece by
 * piece and may stop after any. */
#pragma once
#include "apps.h"
#include "files.h"
#include <stddef.h>

typedef enum {
    S3_INSTALL_OK,
    S3_INSTALL_NO_ROOM,   /* Flash has no free pages in a row for it. */
    S3_INSTALL_CARD_FULL,
    S3_INSTALL_DAMAGED,   /* Not the package that was to come. */
    S3_INSTALL_TOO_NEW,   /* This system does not run it. */
    S3_INSTALL_TOO_OLD,
    S3_INSTALL_UNKNOWN,   /* Not an official package. */
    S3_INSTALL_CARD_ERROR,
    S3_INSTALL_WRITE,     /* Flash did not take it. */
} s3_install_why_t;

typedef struct {
    _Alignas(16) uint8_t library[S3_APPS_STATE];
    os_entry_t entry;
    s3_apps_add_t add;   /* Of a copy, with the two below. */
    uint32_t size, done;
    char name[32];       /* For s3_installed_t. */
    union {
        os_package_t head;
        uint8_t bytes[CATALOG_SECTOR];
    };
} s3_install_room_t;

/* The package in flash with this id, or NULL. */
const os_package_t *s3_install_flash(const char *id);

/* What is there of an app. */
typedef struct {
    const os_package_t *flash; /* Or NULL. */
    library_cover_file_t file; /* On the card, with no name when there is none. */
    const char *name;          /* In flash or in the room, or NULL. */
    char version[16];          /* These three of the one that opens. */
    uint32_t api, size;
    bool error, foreign; /* The card did not answer, or the file is not the Store's. */
    bool outside; /* Flash has a build from outside that the owner allowed. The
                   * official version takes its place, whatever the versions say. */
} s3_installed_t;

/* Reads its file again, so it is right also after the card has changed.
 * False when there is nothing of the app. */
bool s3_install_find(s3_install_room_t *r, const char *id, s3_installed_t *it);
/* No card is in, and it may have something of the app: the file, or an
 * account that would stay behind. */
bool s3_install_absent(const char *id, const s3_installed_t *it);
/* The account first, then the card, then flash. After a power cut the app is
 * still there and can be removed again, never an account without it. */
s3_install_why_t s3_install_remove(const char *id, const s3_installed_t *it);

/* A package that comes in pieces. All of it is kept between them, and so is
 * the file on the card that they go to: the caller's `file`, NULL for flash.
 * Closing it is all it takes to stop, as it has no name yet. */
typedef struct {
    union {
        s3_apps_add_t add; /* The SHA-256 so far, and the place in flash. */
        uint32_t old;      /* The card needs no place. This is the checksum of the
                            * file it replaces, or 0. */
    };
    uint8_t sha256[32]; /* These three and the size as the signed list has them. */
    char version[16], id[16];
    uint32_t size, done;
} s3_install_t;
_Static_assert(offsetof(s3_apps_add_t, hash) >= sizeof(uint32_t), "the SHA-256 beside the checksum");

/* Begins with a line of the signed list, on the card or in flash. */
s3_install_why_t s3_install_begin(s3_install_room_t *r, s3_install_t *in, os_file_t **file,
                                  const official_entry_t *e, const s3_installed_t *it, bool card);
/* The next `n` bytes, from the start of `bytes` in the room. The first ones
 * have the whole header. After a failure no more may come. */
s3_install_why_t s3_install_piece(s3_install_room_t *r, s3_install_t *in, os_file_t *file, uint32_t n);
/* After the last byte. The app is there now, and `path` is its file on the
 * card, or empty. `file` is NULL when it was closed or got its name. */
s3_install_why_t s3_install_end(s3_install_room_t *r, s3_install_t *in, os_file_t **file,
                                char path[LIBRARY_NAME_MAX + 7]);

/* Reads the start of a package of `size` bytes, with its header, names and
 * icon, into the room. */
bool s3_install_head(s3_install_room_t *r, os_file_t *file, uint32_t size);
/* Then a copy in flash can begin. It keeps the room until its last step, when
 * `done` is `size`. */
s3_install_why_t s3_install_copy(s3_install_room_t *r, uint32_t size);
s3_install_why_t s3_install_step(s3_install_room_t *r, os_file_t *file);
/* Reads the next bytes only, up to a sector, and returns how many. 0 when the
 * file failed. The first are there already. */
uint32_t s3_install_read(s3_install_room_t *r, os_file_t *file);
