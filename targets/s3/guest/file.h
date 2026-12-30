#pragma once
/* Another firmware as it lies on a card: one file, read from the start in
 * pieces of any size. Two kinds are taken: an application alone, or a whole
 * flash image with a second stage at 0 and a partition table at 0x8000.
 *
 * The first reading writes nothing. It finds the application, checks its
 * checksum and SHA-256, and notes which data partitions the file fills. Then
 * guest_place says where everything goes, and install.h reads the file a
 * second time and writes it. */
#include "record.h"
#include "../boot/loader/sha256.h"
#include "../svc/md5.h"

enum {
    GUEST_PARTS = 12,           /* Data partitions of a guest. */
    GUEST_ENTRY = 32,           /* Bytes of one in the table. */
    GUEST_SETTINGS = 0x5000,    /* The least that ESP-IDF's nvs gets here. */
    GUEST_FILES = 0x10000,      /* And a file system, unless it asks for less. */
    GUEST_FILES_ALONE = 0x100000, /* An application alone asks for nothing: Arduino's default. */
};

typedef struct {
    uint32_t at, size;    /* In the file, by its table. */
    uint32_t held;        /* Bytes the file has of it. 0 when they are all erased. */
    uint32_t sum;         /* guest_crc of those. */
    uint32_t to, bytes;   /* In flash, from guest_place. */
    uint32_t flags;
    uint8_t subtype;
    char name[16];        /* As in the table: ended only when shorter. */
} guest_part_t;

typedef struct {
    uint32_t size, at;         /* Of the file, and what was read of it. */
    guest_error_t error;       /* The first one stays. */
    uint32_t app, app_end;     /* The application in the file, and where its room ends. */
    char app_name[16];
    guest_image_t image;       /* Whole after guest_file_end. */
    uint8_t digest[GUEST_DIGEST];
    unsigned parts;
    guest_part_t part[GUEST_PARTS];

    /* While it is read. */
    uint8_t step, sum, have;
    bool mapped, filled;
    unsigned rank, entries;
    uint32_t next;             /* The next header or step, in the image. */
    guest_error_t strict;
    s3_sha256_t hash;
    svc_md5_t md5;
    _Alignas(4) uint8_t head[GUEST_ENTRY];
} guest_file_t;

/* size of the whole file. */
void guest_file_begin(guest_file_t *f, uint32_t size);
/* The next bytes. False once there is an error: no need to read on. */
bool guest_file_feed(guest_file_t *f, const void *data, uint32_t n);
guest_error_t guest_file_end(guest_file_t *f);

/* Where the guest ends in flash at least, and with all that it asks for. */
uint32_t guest_least(const guest_file_t *f);
uint32_t guest_most(const guest_file_t *f);
/* Gives every partition its place below `end`, a multiple of 4 KB and at most
 * GUEST_END. File systems that the file leaves empty share what is left. */
guest_error_t guest_place(guest_file_t *f, uint32_t end);
/* Behind the last partition that guest_place gave a place. */
uint32_t guest_end(const guest_file_t *f);
/* The page at `at` of the guest's partition table, which has
 * GUEST_TABLE_BYTES. Its application is a `factory` one, the only one. */
void guest_table(const guest_file_t *f, uint32_t at, uint8_t page[GUEST_FLASH_PAGE]);
