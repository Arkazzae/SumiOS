#pragma once
#include "../boot/loader/image.h"
#include "../boot/loader/sha256.h"

/* A and B have identical usable sizes. The first 128 KiB of system_b
 * hold the immutable RAM rescue. No general flash access through this API. */
enum {
    OTA_A = PRIMARY, OTA_B = RESCUE + IMAGE_LIMIT, OTA_LIMIT = RESCUE - PRIMARY - IMAGE_LIMIT,
    OTA_META_A = 0x9000, OTA_META_B = 0xa000, OTA_SECTOR = 4096, OTA_PAGE = 256,
    OTA_TRIED = 256, OTA_ACCEPTED = 512, OTA_MARK = 0x53434f4d,
    OTA_FACTORY = 0x33464143, OTA_TRIAL = 0x33545259, OTA_STABLE = 0x334f4b21
};
_Static_assert(OTA_A + OTA_LIMIT <= RESCUE && OTA_B + OTA_LIMIT == 0x520000, "native flash map");

/* The first 192 bytes are signed, including the board, the layout and
 * the format of the apps partition, but not the apps in it: they have
 * their own updates. The resident digest uses the loader's 8 little-endian words. */
typedef struct {
    char magic[16], board[16], version[32];
    uint32_t key, layout, size;
    image_t resident;
    uint8_t digest[32], apps[32], reserved[16], signature[64];
} ota_header_t;
_Static_assert(offsetof(ota_header_t, signature) == 192 && sizeof(ota_header_t) == OTA_PAGE,
               "native update header");

typedef struct {
    uint32_t state, slot;
    char version[32];
    uint8_t apps[32];
    image_t resident;
} ota_running_t;

/* A freshly populated handoff from the loader on every start. */
#ifdef __XTENSA__
#define OTA_RUNNING ((ota_running_t *)0x50000080)
#endif
typedef struct {
    bool (*read)(uint32_t at, void *dst, unsigned n);
    bool (*program)(uint32_t at, const void *src, unsigned n);
    bool (*erase)(uint32_t at);
} ota_io_t;

extern const ota_io_t s3_slot_io;

static inline uint32_t ota_meta(uint32_t slot)
{
    return slot == OTA_A ? OTA_META_A : OTA_META_B;
}

bool ota_newer(const char next[32], const char current[32]);
bool ota_authorize(const ota_header_t *header, const ota_running_t *running);
bool ota_mark(const ota_io_t *io, uint32_t address);
bool ota_confirm(const ota_io_t *io, ota_running_t *running);

typedef struct {
    ota_header_t header;
    s3_sha256_t hash, resident;
    uint32_t slot, count;
    const ota_io_t *io;
    const ota_running_t *running;
    const ota_header_t *approved;
    bool closed;
    _Alignas(4) uint8_t page[OTA_PAGE];
} ota_stream_t;

/* Leave io and approved NULL for a read-only check. The second pass
 * requires the identical approved header and writes only the inactive slot. */
void ota_begin(ota_stream_t *stream, const ota_running_t *running,
               const ota_io_t *io, const ota_header_t *approved);
bool ota_feed(ota_stream_t *stream, const void *data, size_t n);
bool ota_finish(ota_stream_t *stream);
