/* Binary stdin/stdout test fixture. Exercise the firmware parser against
 * the actual Python client with partial I/O, virtual FAT32, the library of
 * apps, the owner's list and one official package. */
#include "transfer_library.h"
#include <stdio.h>

static uint8_t input[2048], output[2048];
static unsigned used, size, written;
static bool stall;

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

/* As s3_app_staging. */
static uint8_t *staging(unsigned count)
{
    return count <= S3_TRANSFER_MAX ? app_page : NULL;
}

static const s3_transfer_link_t link = {
    receive, transmit, s3_transfer_says, staging, s3_transfer_install,
};

/* What the test does or asks beside the transfers, by the owner's hand or by
 * looking at the device. */
static bool aside(int command)
{
    static const uint8_t none[32];
    uint8_t sha[32] = {0};
    if (command == 'O') { /* The switch. */
        bool ok = permit_switch(input[0]);
        fputc(ok, stdout);
    } else if (command == 'P') { /* Whether a build is on the list. */
        fputc(permit_has(input), stdout);
    } else if (command == 'F') { /* The build in flash. */
        input[size] = 0;
        const os_package_t *p = s3_install_flash((const char *)input);
        if (p)
            s3_apps_digest(p, sha);
        fwrite(p ? sha : none, 1, 32, stdout);
    } else {
        return false;
    }
    fflush(stdout);
    return true;
}

int main(void)
{
    /* The test names the package before the first transfer. */
    if (fread(&official, 1, sizeof official, stdin) != sizeof official)
        return 1;
    files_fixture(true);
    blank();
    uint32_t now = UINT32_MAX - 100;
    for (;;) {
        int command = getchar();
        if (command < 0)
            break;
        unsigned char length[2];
        if (fread(length, 1, 2, stdin) != 2)
            return 2;
        size = length[0] + 256u * length[1];
        if (size >= sizeof input || fread(input, 1, size, stdin) != size)
            return 3;
        if (aside(command))
            continue;
        used = written = 0;
        stall = command == 'S';
        const s3_transfer_view_t *v = s3_transfer();
        if (v->state == LINK_CLOSED || v->state == LINK_DONE || v->state == LINK_ERROR ||
            command == 'R')
            s3_transfer_open(now);
        unsigned writes = model.writes;
        unsigned reads = model.reads;
        long before = changes;
        bool outside = false;
        for (unsigned i = 0; i < 2048; ++i) {
            int delay = s3_transfer_step(now++, &link);
            if (v->state == LINK_CONFIRM) {
                assert(model.writes == writes && model.reads == reads && changes == before);
                outside = v->outside;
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
        uint8_t record[] = {written, written >> 8, v->state, v->error, outside};
        fwrite(record, 1, sizeof record, stdout);
        fwrite(v->code, 1, 6, stdout);
        fwrite(output, 1, written, stdout);
        fflush(stdout);
    }
    s3_transfer_close();
    return 0;
}
