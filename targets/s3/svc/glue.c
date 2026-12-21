/* Native glue for the release direct services: their calloc, malloc and
 * free as leases on the page the open app lends to the room, and
 * decode_cover as the release has it. The job layer (jobs.c) supplies
 * interrupted() and network_ready(), accounts.c supplies profile_load()
 * and profile_store(), and the player supplies music_command(). */
#include "glue.h"
#include "room.h"
#include "../../../components/system/src/album_jpeg.h"
#include "../../../components/system/src/direct/direct.h"

/* Blocks out at once. direct_run's accounts (4,896), api.c's reader
 * (1,404) with two 512-byte strings, Nami's cover (up to 16 KiB) and
 * Mail's message block (4,353 or 13,569) are the most a job holds. */
enum { BLOCKS = 4 };

static struct {
    void *at;
    size_t whole;
} out[BLOCKS];
static unsigned failures;

/* The room rounds a lease up to 16 bytes. Under AddressSanitizer on the
 * host the rounding is poisoned, so an overrun is caught. */
#define LEASE(size) (((size) + 15) & ~(size_t)15)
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

/* On the job's fiber. NULL with nothing lent, during a recall or when no
 * piece is large enough: the service then fails the request. */
void *svc_direct_malloc(size_t size)
{
    for (unsigned i = 0; i < BLOCKS; ++i) {
        if (out[i].at)
            continue;
        void *p = svc_room_borrow(size);
        if (!p)
            break;
        FIT(p, LEASE(size), size);
        out[i].at = p;
        out[i].whole = LEASE(size);
        return p;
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
    if (!p)
        return;
    for (unsigned i = 0; i < BLOCKS; ++i)
        if (out[i].at == p) {
            OPEN(p, out[i].whole);
            out[i].at = NULL;
        }
    svc_room_return(p);
}

/* mail.c compiles with these names; its block is a lease like the rest. */
void *svc_lent_malloc(size_t size)
{
    return svc_direct_malloc(size);
}

void svc_lent_free(void *p)
{
    svc_direct_free(p);
}

unsigned svc_direct_used(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < BLOCKS; ++i)
        n += out[i].at != NULL;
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
 * release mail.c and ftp.c, with svc/card.c for FTP's files. SSH is not
 * on the native layer yet: until its port links, it fails. */
__attribute__((weak)) int ssh_request(direct_t *d)
{
    (void)d;
    return OS_FAILED_REQUEST;
}

/* Nami's play, pause and state go to the stream player (play.c), which
 * is not native yet. Until it links, the request fails and nothing plays. */
__attribute__((weak)) int music_command(const char *action, const os_track_t *tracks, int count,
                                        int first, direct_t *d)
{
    (void)action;
    (void)tracks;
    (void)count;
    (void)first;
    (void)d;
    return OS_FAILED_REQUEST;
}
