#include "nor.h"
#include <string.h>
#ifndef __XTENSA__
#include <assert.h>
#endif

_Alignas(4) uint8_t disk[S3_VOLUME];
nor_io_t nor;

void reset_io(void)
{
    nor = (nor_io_t){0};
}

static bool require(bool ok)
{
#ifndef __XTENSA__
    assert(ok);
#endif
    nor.invalid |= !ok;
    return ok;
}

static bool bounds(unsigned at, const void *p, unsigned n)
{
    return p && n && at < S3_VOLUME && n <= S3_VOLUME - at &&
           !((at | n | (uintptr_t)p) & 3);
}

bool s3_flash_read(unsigned at, void *p, unsigned n)
{
    if (!require(bounds(at, p, n)) || ++nor.reads == nor.fail_read)
        return false;
    memcpy(p, disk + at, n);
    return true;
}

/* Model a power cut before, during or after the physical change. */
static unsigned changed(unsigned n)
{
    if (nor.programs + nor.erases != nor.fail_change)
        return n;
    return nor.partial == 0 ? 0 : nor.partial == 1 ? n / 2 : n;
}

bool s3_flash_program(unsigned at, const void *p, unsigned n)
{
    if (!require(bounds(at, p, n) && n <= S3_PAGE - at % S3_PAGE &&
                 (at >= S3_SECTOR || (!at && n == 16))))
        return false;
    ++nor.programs;
    const uint8_t *bytes = p;
    unsigned end = changed(n);
    for (unsigned i = 0; i < end; ++i) {
        if (!require((disk[at + i] & bytes[i]) == bytes[i]))
            return false;
        disk[at + i] &= bytes[i];
    }
    if (nor.misprogram)
        disk[at] ^= 1;
    return nor.programs + nor.erases != nor.fail_change;
}

bool s3_flash_erase(unsigned at)
{
    if (!require(at >= S3_SECTOR && at < S3_VOLUME && !(at % S3_SECTOR)))
        return false;
    ++nor.erases;
    memset(disk + at, 0xff, changed(S3_SECTOR));
    return nor.programs + nor.erases != nor.fail_change;
}
