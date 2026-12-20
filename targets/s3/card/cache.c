/* One provisioned page per package. A completed page becomes an ordinary
 * catalog entry. Never erase, overwrite an app or write to an unmarked disk. */
#include "cache.h"
#include "../flash.h"
#include <string.h>

static bool write_checked(uint32_t at, const uint8_t *bytes, unsigned n, uint8_t *check)
{
    return cache_program(at, bytes, n) && cache_read(at, check, n) && !memcmp(check, bytes, n);
}

bool cache_store(unsigned index, const image_t *image, const uint8_t *bytes)
{
    if (index >= S3_APP_COUNT || image->size < sizeof(os_package_t) ||
        image->size > OS_APP_PAGE - CACHE_TAG || (image->size & 3) ||
        !sha256_matches(bytes, image->size, image->digest))
        return false;
    uint32_t base = cache_address(index);
    _Alignas(4) uint8_t scratch[S3_PAGE];
    _Static_assert(CACHE_TAG == 8 + sizeof(image_t), "native cache tag");
    if (!cache_read(base + OS_APP_PAGE - CACHE_TAG, scratch, CACHE_TAG) ||
        memcmp(scratch, "S3CACHE1", 8) || memcmp(scratch + 8, image, sizeof *image))
        return false;

    /* Before the first write, check the entire slot. Only a blank page
     * or a prefix of exactly this same package can be resumed. */
    unsigned limit = OS_APP_PAGE - CACHE_TAG;
    for (unsigned at = 0; at < limit; at += S3_PAGE) {
        unsigned n = limit - at < S3_PAGE ? limit - at : S3_PAGE;
        if (!cache_read(base + at, scratch, n))
            return false;
        for (unsigned i = 0; i < n; ++i)
            if (scratch[i] != 0xff && (at + i >= image->size || scratch[i] != bytes[at + i]))
                return false;
    }
    for (unsigned at = 4; at < image->size;) {
        unsigned n = S3_PAGE - at % S3_PAGE;
        if (n > image->size - at)
            n = image->size - at;
        if (!cache_read(base + at, scratch, n) ||
            (memcmp(scratch, bytes + at, n) && !write_checked(base + at, bytes + at, n, scratch)))
            return false;
        at += n;
    }
    /* First word last. A partial body cannot claim a page at boot. */
    return cache_read(base, scratch, 4) &&
           (!memcmp(scratch, bytes, 4) || write_checked(base, bytes, 4, scratch));
}
