/* Native glue for the release direct services: the fixed pool behind
 * their calloc, malloc and free, and decode_cover as the release has it.
 * Mail's block for a message is a lease on the lent app page instead.
 * The job layer (connect.c) supplies interrupted() and network_ready(),
 * the card supplies profile_load() and profile_store(), and the player
 * supplies music_command(). None of those is native yet. */
#include "glue.h"
#include "room.h"
#include "../../../components/system/src/album_jpeg.h"
#include "../../../components/system/src/direct/direct.h"
#include "update/json.h"

/* direct_run holds its accounts file and parsed profiles for the whole
 * request. */
struct accounts {
    char ini[CONFIG_BYTES];
    profile_t p[PROFILES];
};

/* api.c's state with the two 512-byte strings a Subsonic, Docker or
 * GitHub list asks for: a JSON reader, one row of 535 characters, the
 * cover id and artist (211), a few counters and pointers. The bound is
 * checked by the tests, which fail on any pool miss. A GitHub issue asks
 * for two 4 KiB strings and does not fit. */
enum {
    API_STATE = sizeof(json_t) + 800 + 8 * sizeof(void *),
    API_BLOCK = API_STATE + 2 * 512,
    ACCOUNTS_BLOCK = sizeof(struct accounts),
    COVER_BLOCK = 16384, /* nami() takes one JPEG of at most 16 KiB */
    BLOCKS = 3,
};

static uint8_t api[API_BLOCK] __attribute__((aligned(8)));
static uint8_t accounts[ACCOUNTS_BLOCK] __attribute__((aligned(8)));
static uint8_t cover[COVER_BLOCK] __attribute__((aligned(8)));
/* Smallest first, so a request takes the tightest block that is free. */
static uint8_t *const blocks[BLOCKS] = {api, accounts, cover};
static const size_t sizes[BLOCKS] = {API_BLOCK, ACCOUNTS_BLOCK, COVER_BLOCK};
static bool taken[BLOCKS];
static unsigned failures;

/* Under AddressSanitizer on the host, the part of a block past the request
 * is poisoned, so an overrun is caught although the block is larger. */
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define POOL_CHECKED 1
#endif
#endif
#ifdef __SANITIZE_ADDRESS__
#define POOL_CHECKED 1
#endif
#ifdef POOL_CHECKED
#include <sanitizer/asan_interface.h>
#define FIT(p, whole, used) (ASAN_POISON_MEMORY_REGION(p, whole), ASAN_UNPOISON_MEMORY_REGION(p, used))
#define OPEN(p, whole) ASAN_UNPOISON_MEMORY_REGION(p, whole)
#else
#define FIT(p, whole, used) ((void)0)
#define OPEN(p, whole) ((void)0)
#endif

_Static_assert(API_BLOCK <= ACCOUNTS_BLOCK && ACCOUNTS_BLOCK <= COVER_BLOCK, "blocks in order");

void *svc_direct_malloc(size_t size)
{
    for (unsigned i = 0; i < BLOCKS; ++i) {
        if (!taken[i] && size <= sizes[i]) {
            taken[i] = true;
            FIT(blocks[i], sizes[i], size);
            return blocks[i];
        }
    }
    ++failures;
    return NULL;
}

void *svc_direct_calloc(size_t count, size_t size)
{
    if (size && count > SIZE_MAX / size) {
        ++failures;
        return NULL;
    }
    uint8_t *p = svc_direct_malloc(count * size);
    if (p)
        memset(p, 0, count * size);
    return p;
}

void svc_direct_free(void *p)
{
    for (unsigned i = 0; i < BLOCKS; ++i)
        if (p == blocks[i]) {
            taken[i] = false;
            OPEN(blocks[i], sizes[i]);
        }
}

/* The room rounds a lease up to 16 bytes. Under AddressSanitizer the
 * rounding is poisoned too, so an overrun past Mail's block is caught. */
#define LEASE(size) (((size) + 15) & ~(size_t)15)
static void *lent_block;
static size_t lent_whole;

void *svc_lent_malloc(size_t size)
{
    void *p = svc_room_borrow(size);
    if (p) {
        FIT(p, LEASE(size), size);
        lent_block = p;
        lent_whole = LEASE(size);
    }
    return p;
}

void svc_lent_free(void *p)
{
    if (p && p == lent_block) {
        OPEN(p, lent_whole);
        lent_block = NULL;
    }
    svc_room_return(p);
}

unsigned svc_direct_used(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < BLOCKS; ++i)
        n += taken[i];
    return n;
}

unsigned svc_direct_failures(void)
{
    return failures;
}

/* As in the release: the album decoder fills OS_ALBUM_SIZE squared, then
 * the picture is stretched to 96 by 96 in place, backwards. */
bool decode_cover(const uint8_t *bytes, size_t n, void *pixels)
{
    uint16_t *p = pixels;
    if (!album_jpeg(bytes, n, p))
        return false;
    for (int y = 95; y >= 0; y--)
        for (int x = 95; x >= 0; x--)
            p[y * 96 + x] = p[(y * OS_ALBUM_SIZE / 96) * OS_ALBUM_SIZE + x * OS_ALBUM_SIZE / 96];
    return true;
}

/* direct.c dispatches to every direct service. Mail and FTP are the
 * release mail.c and ftp.c, with svc/card.c for FTP's files, in the
 * images that link them. SSH is not on the native layer yet: until its
 * port links, it fails. */
__attribute__((weak)) int mail_request(direct_t *d)
{
    (void)d;
    return OS_FAILED_REQUEST;
}

__attribute__((weak)) int ftp_request(direct_t *d)
{
    (void)d;
    return OS_FAILED_REQUEST;
}

__attribute__((weak)) int ssh_request(direct_t *d)
{
    (void)d;
    return OS_FAILED_REQUEST;
}
