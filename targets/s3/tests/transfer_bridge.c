/* Binary stdin/stdout test fixture. Exercise the firmware parser against
 * the actual Python client with partial I/O, virtual FAT32 and one pin. */
#include "../transfer.h"
#include "../card/cache.h"
#include "../boot/loader/sha256.h"
#include "files_disk.h"
#include "sumios/system.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t input[2048], output[2048];
static _Alignas(4) uint8_t buffer[4096], page[OS_APP_PAGE];
static unsigned used, size, written, staged;
static image_t package;
static bool stall;

bool os_time(os_time_t *time)
{
    (void)time;
    return false;
}

static unsigned receive(uint8_t *bytes, unsigned room)
{
    unsigned n = room < size - used ? room : size - used;
    if (n > 7)
        n = 7;
    memcpy(bytes, input + used, n);
    used += n;
    return n;
}

static unsigned transmit(const uint8_t *bytes, unsigned count)
{
    if (stall)
        return 0;
    unsigned n = count < 13 ? count : 13;
    assert(written + n <= sizeof output);
    memcpy(output + written, bytes, n);
    written += n;
    return n;
}

static const image_t *pin(unsigned index)
{
    return index == S3_APP_QR ? &package : NULL;
}

static uint8_t *reserve(unsigned count)
{
    return count <= sizeof buffer ? buffer : NULL;
}

bool cache_read(uint32_t address, void *out, unsigned count)
{
    unsigned at = address - cache_address(0);
    assert(at < sizeof page && count <= sizeof page - at);
    memcpy(out, page + at, count);
    return true;
}

bool cache_program(uint32_t address, const void *bytes, unsigned count)
{
    unsigned at = address - cache_address(0);
    assert(at < sizeof page && count <= sizeof page - at);
    memcpy(page + at, bytes, count);
    return true;
}

static bool stage(unsigned index, const uint8_t *data)
{
    assert(index == S3_APP_QR && data == buffer);
    if (!cache_store(index, &package, data))
        return false;
    ++staged;
    return true;
}

static const s3_transfer_link_t link = {receive, transmit, pin, reserve, stage};

int main(void)
{
    /* The test passes the pin before the first transfer. */
    if (fread(&package, 1, sizeof package, stdin) != sizeof package)
        return 1;
    memset(page, 0xff, sizeof page);
    uint8_t *tag = page + sizeof page - CACHE_TAG;
    memcpy(tag, "S3CACHE1", 8);
    memcpy(tag + 8, &package, sizeof package);
    files_fixture(true);
    uint32_t now = UINT32_MAX - 100;
    for (;;) {
        int command = getchar();
        if (command < 0)
            break;
        unsigned char length[2];
        if (fread(length, 1, 2, stdin) != 2)
            return 2;
        size = length[0] + 256u * length[1];
        if (size > sizeof input || fread(input, 1, size, stdin) != size)
            return 3;
        used = written = 0;
        stall = command == 'S';
        const s3_transfer_view_t *v = s3_transfer();
        if (v->state == LINK_CLOSED || v->state == LINK_DONE || v->state == LINK_ERROR ||
            command == 'R')
            s3_transfer_open(now);
        unsigned writes = model.writes;
        unsigned reads = model.reads;
        for (unsigned i = 0; i < 2048; ++i) {
            int delay = s3_transfer_step(now++, &link);
            if (v->state == LINK_CONFIRM) {
                assert(model.writes == writes && model.reads == reads);
                assert(!s3_transfer_allow(now));
                if (command == 'D') {
                    s3_transfer_cancel();
                } else if (command == 'T') {
                    now += 60000;
                } else {
                    now += 410;
                    assert(s3_transfer_allow(now));
                    s3_transfer_step(now++, &link);
                }
            } else if (delay < 0 || (delay && used == size && written)) {
                break;
            } else if (delay && used == size) {
                now += 60001;
            }
        }
        assert(!model.fault);
        uint8_t record[] = {written, written >> 8, v->state, v->error, staged};
        fwrite(record, 1, sizeof record, stdout);
        fwrite(v->code, 1, 6, stdout);
        fwrite(output, 1, written, stdout);
        fflush(stdout);
    }
    s3_transfer_close();
    return 0;
}
