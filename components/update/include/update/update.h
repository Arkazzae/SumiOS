/* System updates without the device: the signed description, the update file on the card, what to
 * offer, and writing an image to the free slot. docs/versioning.md has the formats.
 *
 * The order never changes: the signature over the exact bytes of system.json first, then what they
 * say, then the image against its size and SHA-256 as it lies in flash. The device gives the
 * cryptography and the flash through update_io_t, so all of it is tested on a computer. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    UPDATE_FORMAT = 1,       /* Of system.json, its signature and the update file. */
    UPDATE_TEXT_MAX = 2048,  /* Bytes of system.json. */
    UPDATE_SIGNATURE = 66,   /* Format, key and 64 bytes of r and s. */
    UPDATE_HEADER = 24,      /* Of the update file: magic, format, three lengths. */
    UPDATE_VERSION_MAX = 31, /* Bytes, as the image's own description has room for. */
    UPDATE_BOARD_MAX = 31,
    UPDATE_URL_MAX = 255,
    UPDATE_NOTES = 4,
    UPDATE_NOTE_MAX = 79,
    UPDATE_SECTOR = 4096, /* What flash erases at a time. */
    UPDATE_HEAD = 0x50,   /* Bytes at the start of an image that say what it is. */
    UPDATE_KEYS = 8,      /* Numbers a key can have. */
};

typedef enum {
    UPDATE_OK,
    UPDATE_NO_KEYS, /* This build trusts no key, so it cannot check anything. */
    UPDATE_UNKNOWN_FORMAT,
    UPDATE_UNKNOWN_KEY,
    UPDATE_BAD_SIGNATURE,
    UPDATE_BAD_DESCRIPTION, /* Signed, but not what this system can read. */
    UPDATE_WRONG_BOARD,
    UPDATE_TOO_LARGE, /* For the slot. */
    UPDATE_DAMAGED,   /* The image is not the one described. */
    UPDATE_CUT,       /* It ended early. */
    UPDATE_FLASH,     /* Flash could not be erased, written or read. */
    UPDATE_STOPPED,
    UPDATE_EXPIRED, /* A list from the network past its time, or one that has none. */
    UPDATE_NO_TIME, /* No clock to tell whether a list from the network is past its time. */
} update_error_t;

/* system.json, read and checked. Strings end with a zero. */
typedef struct {
    char version[UPDATE_VERSION_MAX + 1];
    char board[UPDATE_BOARD_MAX + 1];
    uint32_t api_min, api_max;
    uint32_t size;
    uint8_t sha256[32];
    char url[UPDATE_URL_MAX + 1];
    uint8_t notes;
    char note[UPDATE_NOTES][UPDATE_NOTE_MAX + 1];
    uint32_t
        expires; /* UTC seconds, 0 when it does not say. Only lists from the network have to. */
} update_description_t;

/* What only the device can do. Offsets in the slot count from its start. */
typedef struct {
    void *context;
    uint32_t keys; /* Bit k: the device trusts a key with number k. */
    /* ECDSA P-256 with key `key` over `digest`: r, then s, big-endian. */
    bool (*verify)(void *context, int key, const uint8_t digest[32], const uint8_t rs[64]);
    void (*hash_start)(void *context);
    void (*hash_add)(void *context, const void *data, size_t size);
    void (*hash_end)(void *context, uint8_t digest[32]);
    uint32_t slot; /* Bytes in the free slot, whole sectors. */
    bool (*erase)(void *context, uint32_t at, uint32_t size);
    bool (*write)(void *context, uint32_t at, const void *data, size_t size);
    bool (*read)(void *context, uint32_t at, void *data, size_t size);
} update_io_t;

/* Whether `text` is a version as releases have them: 1.4.2, or 0.1.0-alpha.3 with alpha, beta or
 * rc. Each number has at most five digits. */
bool update_version(const char *text);

/* The lengths in the header of an update file. They are not checked against each other yet. */
update_error_t update_header(const uint8_t head[UPDATE_HEADER], uint32_t *text, uint32_t *signature,
                             uint32_t *image);

/* Checks the signature of system.json, then reads it into `out`: format, a version, the board
 * `board`, a size that fits the slot, a SHA-256, an https:// address and up to four notes. Keys it
 * does not know are left alone, so a later format can add some. */
update_error_t update_trust(const update_io_t *io, const char *board, const void *text, size_t size,
                            const uint8_t *signature, size_t signature_size,
                            update_description_t *out);

/* Whether a list from the network can still be believed, so that nobody can serve an old one for
 * ever and keep a device from its updates. `built` is when this system was built, which no list
 * that expired before it can pass, whatever the clock says. `now` is a time from the network in
 * UTC seconds, 0 without one. Files on the card have no clock to go by and do not need this. */
update_error_t update_fresh(const update_description_t *d, uint32_t built, uint32_t now);

/* The time to give update_fresh: the clock, in UTC seconds, once it was set from the network at
 * `synced` (0 never, also before a restart) and is not behind that nor behind `built`. A clock
 * that is, such as one that started again from zero, says nothing: 0. */
uint32_t update_now(int64_t clock, int64_t synced, uint32_t built);

typedef enum {
    UPDATE_NONE,   /* Nothing to show. */
    UPDATE_NEWER,  /* Offered. */
    UPDATE_FAILED, /* Newer, but it did not start before. Only when asked for. */
} update_offer_t;

/* What to make of a version that was checked. `order` is catalog_compare of it with the running
 * one. An older or the same one is never offered. From the network a test version is offered only
 * while `test` is on; from the card any newer one is. `failed` is the version that did not start,
 * or "". */
update_offer_t update_offer(const update_description_t *d, int order, bool card, bool test,
                            const char *failed);

/* Writes an image to the free slot as it arrives, in pieces of any size. Each sector is erased just
 * before its first byte is written, and nothing outside the image is touched. */
typedef struct {
    const update_io_t *io;
    const update_description_t *d;
    uint32_t at; /* Bytes written. */
    uint8_t head[UPDATE_HEAD];
} update_writer_t;

void update_write_start(update_writer_t *w, const update_io_t *io, const update_description_t *d);

/* Also used by a read-only check before a file is offered for installation. */
bool update_image_header(const uint8_t head[UPDATE_HEAD], const update_description_t *description);

/* UPDATE_OK, or why the image cannot be the one described: more bytes than its size, not an image
 * of this system, another version inside, or flash that failed. */
update_error_t update_write(update_writer_t *w, const void *data, size_t size);

/* After the last piece: reads the image back from flash through `buffer` and compares its SHA-256.
 * `go_on` hears how many bytes are checked, between pieces, and stops it with false. */
update_error_t update_check(update_writer_t *w, void *buffer, size_t size,
                            bool (*go_on)(void *context, uint32_t checked), void *context);

/* An update file from the card, as its bytes arrive: the header, system.json and its signature,
 * which are checked with update_trust, then the image through an update_writer_t. */
typedef enum {
    UPDATE_FILE_HEADER,
    UPDATE_FILE_TEXT,
    UPDATE_FILE_SIGNATURE,
    UPDATE_FILE_IMAGE, /* `d` is checked. */
    UPDATE_FILE_FAILED,
} update_stage_t;

typedef struct {
    const update_io_t *io;
    const char *board;
    bool install; /* Without it the file stops at its image, to be offered first. */
    uint8_t stage;
    update_error_t error;
    uint32_t got, sizes[3]; /* Of the part being read; and the text, signature and image. */
    uint8_t header[UPDATE_HEADER];
    uint8_t signature[UPDATE_SIGNATURE];
    char text[UPDATE_TEXT_MAX];
    update_description_t d;
    update_writer_t w;
} update_file_t;

void update_file_start(update_file_t *f, const update_io_t *io, const char *board, bool install);

/* Takes what it can of the next piece and returns how much. It takes less when it fails, and when
 * it reaches the image without `install`: set it then to go on with the rest of the piece. */
size_t update_file_feed(update_file_t *f, const void *data, size_t size);

/* After the last piece: update_check over the image. */
update_error_t update_file_check(update_file_t *f, void *buffer, size_t size,
                                 bool (*go_on)(void *context, uint32_t checked), void *context);
