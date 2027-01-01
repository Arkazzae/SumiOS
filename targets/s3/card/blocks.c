#include "blocks.h"
#include "../clock.h"
#include <string.h>

static sd_t card;
static bool lent, reserved;

#ifdef S3_FILE_TEST
/* Only for the host and the deterministic application tour. */
static unsigned elapsed(void)
{
    static unsigned calls;
    return ++calls;
}
#else
static unsigned elapsed(void)
{
    unsigned v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}
#endif

static uint32_t milliseconds(unsigned start)
{
    unsigned delta = elapsed() - start;
#ifdef S3_FILE_TEST
    return delta;
#else
    return delta / (s3_ticks_us * 1000u);
#endif
}

__attribute__((weak)) void blocks_meanwhile(void) {}

/* Also after the last step: a quick card is never waited for, but many
 * blocks in a row take as long as a slow one. */
static bool waits(enum sd_result result)
{
    blocks_meanwhile();
    return result == SD_WAIT;
}

bool blocks_lend(bool on)
{
    if (on && (card.phase || reserved))
        return false;
    lent = on;
    return true;
}

bool blocks_lent(void)
{
    return lent;
}

bool blocks_reserve(bool on)
{
    if (on && lent)
        return false;
    reserved = on;
    return true;
}

bool blocks_reserved(void)
{
    return reserved;
}

uint64_t blocks_start(void)
{
    if (lent)
        return 0;
    unsigned start = elapsed();
    sd_start(&card, 0);
    enum sd_result result;
    do {
        result = sd_init(&card, milliseconds(start));
    } while (waits(result));
    return result == SD_READY ? card.sectors : 0;
}

bool blocks_identity(uint8_t cid[16])
{
    unsigned start = elapsed();
    enum sd_result result;
    do {
        result = sd_identity(&card, milliseconds(start), cid);
    } while (waits(result));
    return result == SD_READY;
}

bool blocks_read(uint32_t lba, uint8_t bytes[SD_BYTES])
{
    unsigned start = elapsed();
    enum sd_result result;
    do {
        result = sd_read(&card, milliseconds(start), lba, bytes);
    } while (waits(result));
    return result == SD_READY;
}

bool blocks_write(uint32_t lba, const uint8_t bytes[SD_BYTES])
{
    unsigned start = elapsed();
    enum sd_result result;
    do {
        result = sd_write(&card, milliseconds(start), lba, bytes);
    } while (waits(result));
    uint8_t check[SD_BYTES];
    return result == SD_READY && blocks_read(lba, check) && !memcmp(bytes, check, SD_BYTES);
}

bool blocks_write_run(uint32_t lba, const uint8_t *bytes, unsigned count)
{
    unsigned start = elapsed();
    enum sd_result result;
    do {
        result = sd_write_run(&card, milliseconds(start), lba, bytes, count);
    } while (waits(result));
    uint8_t check[SD_BYTES];
    bool same = result == SD_READY;
    for (unsigned i = 0; i < count && same; ++i)
        same = blocks_read(lba + i, check) && !memcmp(bytes + i * SD_BYTES, check, SD_BYTES);
    return same;
}

void blocks_stop(void)
{
    sd_stop(&card);
}
