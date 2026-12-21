/* Binary stdin/stdout test fixture. Exercise the firmware parser against
 * the actual Python client with partial I/O, virtual FAT32 and one
 * official package. */
#include "../transfer.h"
#include "files_disk.h"
#include "sumios/system.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t input[2048], output[2048];
static _Alignas(4) uint8_t buffer[4096];
static unsigned used, size, written, staged;
static struct {
    char id[16];
    uint32_t size;
    uint8_t sha256[32];
} package;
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

static bool official(const char *id, uint32_t bytes, const uint8_t sha256[32])
{
    return !strcmp(id, package.id) && bytes == package.size &&
           !memcmp(sha256, package.sha256, sizeof package.sha256);
}

static uint8_t *reserve(unsigned count)
{
    return count <= sizeof buffer ? buffer : NULL;
}

static bool install(const uint8_t *data, uint32_t bytes)
{
    assert(data == buffer && bytes == package.size);
    ++staged;
    return true;
}

static const s3_transfer_link_t link = {receive, transmit, official, reserve, install};

int main(void)
{
    /* The test names the package before the first transfer. */
    if (fread(&package, 1, sizeof package, stdin) != sizeof package)
        return 1;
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
