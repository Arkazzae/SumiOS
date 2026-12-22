#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The signed list of official packages, docs/versioning.md "The list of
 * official apps". Two copies live between the start choice and the
 * settings, outside every partition of the release. Each copy has a
 * header page, a page for the commit word, then the list. */
enum {
    OFFICIAL_MAX = 7680,      /* Bytes of a list. */
    OFFICIAL_SIGNATURE = 66,  /* Format, key number, r and s. */
    OFFICIAL_ID = 16,         /* An id and its zero, as in os_package_t. */
    OFFICIAL_VERSION = 16,
    OFFICIAL_AREA = 0xb000,
    OFFICIAL_COPY = 0x2000,   /* Two sectors. The fifth sector stays free. */
    OFFICIAL_COMMIT = 256,    /* Offset of the commit word in a copy. */
    OFFICIAL_LIST = 512,      /* Offset of the list in a copy. */
};
_Static_assert(OFFICIAL_LIST + OFFICIAL_MAX == OFFICIAL_COPY, "official list copy");
_Static_assert(OFFICIAL_AREA + 2 * OFFICIAL_COPY <= 0x10000, "official list area");

typedef enum { OFFICIAL_APP, OFFICIAL_PORTAL } official_kind_t;

typedef struct {
    official_kind_t kind;
    char id[OFFICIAL_ID], version[OFFICIAL_VERSION];
    uint32_t size;
    uint8_t sha256[32];
} official_entry_t;

/* Takes the bytes in any pieces, allocates nothing and stops at the first
 * byte the grammar does not allow. `entry` may be NULL. */
typedef struct {
    void (*entry)(void *context, const official_entry_t *entry);
    void *context;
    uint32_t at, sequence;
    uint64_t number;
    uint8_t field, length, key_n, previous_n;
    bool failed;
    char key[40], previous[40];
    official_entry_t e;
} official_parse_t;

void official_begin(official_parse_t *p, void (*entry)(void *, const official_entry_t *),
                    void *context);
bool official_feed(official_parse_t *p, const void *bytes, size_t n);
/* True for a whole list. Its number is then in p->sequence. */
bool official_end(official_parse_t *p);

typedef enum {
    OFFICIAL_OK,         /* Stored. */
    OFFICIAL_SAME,       /* The stored list already, nothing written. */
    OFFICIAL_MALFORMED,  /* Signed, but not a list of this format. */
    OFFICIAL_UNSIGNED,   /* No valid signature by a key in the system. */
    OFFICIAL_OLDER,      /* A lower number than the stored list. */
    OFFICIAL_CONFLICT,   /* The same number as the stored list, other bytes. */
    OFFICIAL_FLASH,      /* Writing failed. The previous list stays. */
    OFFICIAL_MISSING,    /* No list or signature on the card, or too large. */
} official_result_t;

/* Absolute flash addresses. Reads and writes are word aligned and at most
 * a page; an erase is one sector. The board confines them to the area. */
typedef struct {
    bool (*read)(uint32_t at, void *out, unsigned n);
    bool (*program)(uint32_t at, const void *bytes, unsigned n);
    bool (*erase)(uint32_t at);
} official_io_t;
extern const official_io_t s3_official_io;

/* Whether the stored list names a package of this SHA-256 and size. The
 * id from the list goes to `id`. False without a valid stored list. */
bool s3_official(const uint8_t sha256[32], uint32_t size, char id[OFFICIAL_ID]);
/* Whether the stored list names an app with this id, and with this size
 * unless it is 0. Only a quick refusal before a copy: launching still
 * needs s3_official. */
bool s3_official_named(const char *id, uint32_t size);
/* Gives `entry` every line of the stored list. What it saw counts only if
 * this is true: the list is checked while it is read. */
bool s3_official_each(void (*entry)(void *context, const official_entry_t *entry), void *context);
/* The number of the stored list, 0 without one. */
uint32_t s3_official_sequence(void);
/* Checks a list and its signature and keeps it if it is newer. */
official_result_t s3_official_offer(const uint8_t *list, size_t n, const uint8_t *signature,
                                    size_t size);
/* Reads the flash again on the next call, as after a restart. */
void s3_official_forget(void);

#ifdef S3_BOOT_APPS
#define OFFICIAL_CARD_LIST "/apps/sumios-apps.list"
#define OFFICIAL_CARD_SIGNATURE "/apps/sumios-apps.list.sig"
/* Offers the list on the card. It uses the private card stream, so call it
 * while nothing plays from the card. `work` holds OFFICIAL_CARD_WORK bytes. */
enum { OFFICIAL_CARD_WORK = OFFICIAL_MAX + 68 };
official_result_t s3_official_card(void *work, size_t capacity);
#endif
