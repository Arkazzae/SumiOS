#pragma once
/* The guest in flash: written, taken away, and put right after a power cut.
 *
 * Every step leaves flash in a state that the next start understands
 * (guest_tidy). SumiOS runs from slot A and none of its parts are touched, so
 * it starts after a cut at any point. The guest is there only once its record
 * is, which is written last. */
#include "file.h"
#include "../update/ota.h"

/* The board's flash as in update/ota.h, at absolute addresses: reads and
 * programs of up to 256 bytes inside a page, by words, erases of a sector.
 * Allowed are the table, the record, B's record and all of the guest's room. */

typedef enum {
    GUEST_UNKNOWN, /* Flash could not be read. */
    GUEST_NONE,
    GUEST_HERE,
    GUEST_GOING, /* Its removal was cut short: guest_remove goes on. */
} guest_state_t;

/* Reads the record. The guest is only there with its own partition table: a
 * SumiOS installed anew over USB leaves the record alone. */
guest_state_t guest_look(const ota_io_t *io, guest_record_t *record);

/* At the start of the system: ends a removal or an install that was cut
 * short. False when flash did not hold. */
bool guest_tidy(const ota_io_t *io);

/* Takes the guest away and restores the partition table. The library gets its
 * pages back, all of them free. System B stays gone until the next update. */
bool guest_remove(const ota_io_t *io);

typedef struct {
    const guest_file_t *file;
    const ota_io_t *io;
    char name[GUEST_NAME];
    uint32_t at;               /* In the file. */
    uint32_t sector, blank;    /* The next one to erase, and in which partition. */
    uint32_t sum;
    s3_sha256_t hash;
    bool closed;
    _Alignas(4) uint8_t page[GUEST_FLASH_PAGE];
} guest_install_t;

/* `file` was read once without an error and guest_place gave it its places.
 * The library has given up guest_pages of them (s3_apps_yield) and no guest
 * is there. From here on there is no system B. name is what the owner sees,
 * cut to its room. False when flash does not hold, here and below. */
bool guest_install_begin(guest_install_t *in, const guest_file_t *file, const ota_io_t *io, const char *name);
/* The same bytes again, in pieces of any size. */
bool guest_install_feed(guest_install_t *in, const void *data, uint32_t n);
/* After the last byte: one sector of what the guest expects erased. 1 when
 * there is more to do, 0 when all is done, and -1. guest_install_left counts
 * what is to do. */
int guest_install_erase(guest_install_t *in);
uint32_t guest_install_left(const guest_install_t *in);
/* Checks that it was the same file, and publishes the guest. */
bool guest_install_end(guest_install_t *in);
