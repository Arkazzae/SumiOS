/* CPU0 in IRAM, CPU1 stopped, interrupts masked. Both the caller's data
 * and the stack must be in internal RAM. No application callbacks here. */
#include "flash.h"

enum { BASE = 0x10000 };
extern int rom_read(uint32_t address, uint32_t *data, int32_t size);
extern int rom_write(uint32_t address, const uint32_t *data, int32_t size);
extern int rom_erase_sector(uint32_t sector);
extern uint32_t disable_i(void), disable_d(void);
extern void enable_i(uint32_t autoload), enable_d(uint32_t autoload);

static bool transfer_allowed(unsigned offset, const void *data, unsigned size)
{
    /* Only the data and stack window from ram.ld is accessible here. */
    uintptr_t address = (uintptr_t)data;
    return size && offset < S3_VOLUME && size <= S3_VOLUME - offset &&
           address >= 0x3fca0000 && address <= 0x3fce7000 - size &&
           !((offset | size | address) & 3);
}

static void restore(uint32_t i, uint32_t d)
{
    enable_i(i);
    enable_d(d);
    __asm__ volatile ("memw; isync" ::: "memory");
}

bool s3_flash_read(unsigned offset, void *data, unsigned size)
{
    if (!transfer_allowed(offset, data, size))
        return false;
    uint32_t i = disable_i(), d = disable_d();
    int result = rom_read(BASE + offset, data, size);
    restore(i, d);
    return result == 0;
}

bool s3_flash_program(unsigned offset, const void *data, unsigned size)
{
    if (!transfer_allowed(offset, data, size) || size > S3_PAGE - offset % S3_PAGE ||
        (offset < S3_SECTOR && (offset || size != 16)))
        return false;
    uint32_t i = disable_i(), d = disable_d();
    int result = rom_write(BASE + offset, data, size);
    restore(i, d);
    return result == 0;
}

bool s3_flash_erase(unsigned offset)
{
    if (offset < S3_SECTOR || offset >= S3_VOLUME || offset % S3_SECTOR)
        return false;
    uint32_t i = disable_i(), d = disable_d();
    int result = rom_erase_sector((BASE + offset) / S3_SECTOR);
    restore(i, d);
    return result == 0;
}

#include "update/official.h"

/* The signed list of official packages, between the start choice and the
 * settings. No partition of the release covers these sectors. */
static bool official_range(uint32_t at, const void *bytes, unsigned n)
{
    return at >= OFFICIAL_AREA && at < OFFICIAL_AREA + 2 * OFFICIAL_COPY && n <= S3_PAGE &&
           n <= OFFICIAL_AREA + 2 * OFFICIAL_COPY - at && transfer_allowed(0, bytes, n);
}

static bool official_read(uint32_t at, void *out, unsigned n)
{
    if (!official_range(at, out, n))
        return false;
    uint32_t i = disable_i(), d = disable_d();
    int result = rom_read(at, out, n);
    restore(i, d);
    return result == 0;
}

static bool official_program(uint32_t at, const void *bytes, unsigned n)
{
    if (!official_range(at, bytes, n) || n > S3_PAGE - at % S3_PAGE)
        return false;
    uint32_t i = disable_i(), d = disable_d();
    int result = rom_write(at, bytes, n);
    restore(i, d);
    return result == 0;
}

static bool official_erase(uint32_t at)
{
    if (at % S3_SECTOR || at < OFFICIAL_AREA || at >= OFFICIAL_AREA + 2 * OFFICIAL_COPY)
        return false;
    uint32_t i = disable_i(), d = disable_d();
    int result = rom_erase_sector(at / S3_SECTOR);
    restore(i, d);
    return result == 0;
}

const official_io_t s3_official_io = {official_read, official_program, official_erase};

#ifdef S3_BOOT_APPS
#include "card/cache.h"
#include "update/ota.h"

/* Restrict reads to metadata or the inactive system image. Only the
 * confirmation word can be programmed on the running side. */
static bool slot_range(uint32_t at, unsigned n, bool writing)
{
    const ota_running_t *r = OTA_RUNNING;
    if (r->slot != OTA_A && r->slot != OTA_B)
        return false;
    uint32_t other = r->slot == OTA_A ? OTA_B : OTA_A;
    uint32_t meta = ota_meta(other), own = ota_meta(r->slot);
    if (!writing && at >= own && at < own + OTA_SECTOR && n <= own + OTA_SECTOR - at)
        return true;
    if (r->state == OTA_TRIAL)
        return at == own + OTA_ACCEPTED && n == 4;
    if (r->state != OTA_STABLE && !(r->slot == OTA_A && r->state == OTA_FACTORY))
        return false;
    if (at >= meta && at < meta + OTA_SECTOR)
        return n <= meta + OTA_SECTOR - at && (!writing || (at == meta && n == OTA_PAGE));
    return at >= other && at < other + OTA_LIMIT && n <= other + OTA_LIMIT - at;
}

static bool slot_read(uint32_t at, void *out, unsigned n)
{
    if (n > OTA_PAGE || !transfer_allowed(0, out, n) || !slot_range(at, n, false) || at % 4)
        return false;
    uint32_t i = disable_i(), d = disable_d();
    int result = rom_read(at, out, n);
    restore(i, d);
    return result == 0;
}

static bool slot_program(uint32_t at, const void *bytes, unsigned n)
{
    if (at % OTA_PAGE || n > OTA_PAGE || !transfer_allowed(0, bytes, n) ||
        !slot_range(at, n, true))
        return false;
    uint32_t i = disable_i(), d = disable_d();
    int result = rom_write(at, bytes, n);
    restore(i, d);
    return result == 0;
}

static bool slot_erase(uint32_t at)
{
    if (at % OTA_SECTOR || !slot_range(at, OTA_PAGE, true))
        return false;
    uint32_t i = disable_i(), d = disable_d();
    int result = rom_erase_sector(at / OTA_SECTOR);
    restore(i, d);
    return result == 0;
}

const ota_io_t s3_slot_io = {slot_read, slot_program, slot_erase};

/* Access is deliberately separate from the settings volume. There is no
 * erase path here. The last CACHE_TAG bytes are always read-only. */
static bool cache_range(uint32_t at, const void *bytes, unsigned n)
{
    return at >= CACHE_BASE && at < S3_END && n <= S3_PAGE && n <= S3_END - at &&
           transfer_allowed(0, bytes, n);
}

bool cache_read(uint32_t at, void *out, unsigned n)
{
    if (!cache_range(at, out, n))
        return false;
    uint32_t i = disable_i(), d = disable_d();
    int result = rom_read(at, out, n);
    restore(i, d);
    return result == 0;
}

bool cache_program(uint32_t at, const void *bytes, unsigned n)
{
    if (!cache_range(at, bytes, n) || n > S3_PAGE - at % S3_PAGE ||
        at % OS_APP_PAGE + n > OS_APP_PAGE - CACHE_TAG)
        return false;
    uint32_t i = disable_i(), d = disable_d();
    int result = rom_write(at, bytes, n);
    restore(i, d);
    return result == 0;
}
#endif
