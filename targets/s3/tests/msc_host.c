/* See msc_host.h. */
#include "msc_host.h"
#include "../usb/otg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

disk_t disk;
host_t host;
bool (*host_step)(uint32_t now);
bool (*host_card)(uint32_t lba, uint8_t block[MSC_BLOCK]);
static msc_t memory;
static uint8_t space[HOST_GUARD + HOST_SLOTS * MSC_BLOCK + HOST_GUARD];
static unsigned slots;

static bool lost; /* host_step has said so, until the next host_configure. */

/* What breaks here breaks everything after it, so the test ends. */
static void check(bool good, const char *what)
{
    if (!good) {
        printf("%s\n", what);
        exit(1);
    }
}

static enum msc_result step(void *context, bool write, uint32_t lba, uint8_t *block)
{
    disk_t *d = context;
    size_t at = block - (space + HOST_GUARD);
    check(d == &disk && at < slots * MSC_BLOCK && at % MSC_BLOCK == 0,
          "a block outside the buffer");
    check(!d->gone, "asked a card that is gone");
    check(lba < d->sectors, "an address past the end of the card");
    ++d->steps;
    if (!d->busy) {
        ++d->begun;
        d->busy = true;
        d->writes = write;
        d->lba = lba;
        d->block = block;
        d->left = d->delay;
        if (write) {
            uint32_t i = lba - host.first;
            check(i < host.count, "wrote a block that nobody sent");
            check((uint64_t)(i + 1) * MSC_BLOCK <= host.sent,
                  "wrote a block that was not sent whole");
            check(!memcmp(block, host.data + i * MSC_BLOCK, MSC_BLOCK), "wrote something else");
            memcpy(d->copy, block, MSC_BLOCK);
        }
    }
    check(d->writes == write && d->lba == lba && d->block == block, "changed a request in hand");
    check(!write || !memcmp(d->copy, block, MSC_BLOCK), "changed a block in hand");
    if (d->gone_at && d->steps >= d->gone_at) {
        d->gone = true;
        d->busy = false;
        return MSC_GONE;
    }
    if (d->steps == d->error_at) {
        d->busy = false;
        return MSC_ERROR;
    }
    if (d->left) {
        --d->left;
        /* What is there before the answer is worth nothing. */
        if (!write)
            memset(block, 0xee, MSC_BLOCK);
        return MSC_WAIT;
    }
    d->busy = false;
    check(lba - d->base < DISK_BLOCKS, "a block the test does not keep");
    if (write) {
        memcpy(d->bytes[lba - d->base], block, MSC_BLOCK);
        ++d->written;
    } else {
        memcpy(block, d->bytes[lba - d->base], MSC_BLOCK);
    }
    return MSC_READY;
}

static enum msc_result disk_read(void *context, uint32_t lba, uint8_t block[MSC_BLOCK])
{
    return step(context, false, lba, block);
}

static enum msc_result disk_write(void *context, uint32_t lba, const uint8_t block[MSC_BLOCK])
{
    return step(context, true, lba, (uint8_t *)block);
}

void disk_fill(uint64_t sectors, uint32_t base, unsigned delay)
{
    memset(&disk, 0, sizeof disk);
    disk.sectors = sectors;
    disk.base = base;
    disk.delay = delay;
    uint32_t x = 1;
    for (unsigned i = 0; i < sizeof disk.bytes; ++i) {
        x = x * 1664525 + 1013904223;
        disk.bytes[i / MSC_BLOCK][i % MSC_BLOCK] = x >> 24;
    }
}

void host_guards(void)
{
    for (unsigned i = 0; i < HOST_GUARD; ++i)
        check(space[i] == 0xa5 && space[HOST_GUARD + slots * MSC_BLOCK + i] == 0xa5,
              "wrote past the buffer");
}

void host_open(unsigned count)
{
    slots = count;
    memset(space, 0xa5, sizeof space);
    msc_disk_t d = {&disk, disk_read, disk_write, disk.sectors, "0123456789ABCDEF",
                    space + HOST_GUARD, count};
    usb_model_init();
    host = (host_t){.now = UINT32_MAX - 200, .tag = 0x1000};
    check(msc_open(&memory, &d), "msc_open");
    otg_connect(true);
    host_configure();
}

void host_close(void)
{
    host.cut_at = 0;
    msc_finish();
    for (unsigned i = 0; i <= disk.delay + 1 && !msc_rested(); ++i)
        host_pass();
    check(msc_rested() && msc_close(), "not at rest");
    otg_release();
    check(usb_model_restored(), "the pins");
    host_guards();
}

static bool half(void)
{
    return !host.cut_at || --host.cut_at || !host.cut();
}

/* Whether these bytes from the start of a block are on the card. */
static bool holds(uint32_t lba, unsigned at, const uint8_t *bytes, unsigned size)
{
    uint8_t block[MSC_BLOCK];
    if (!host_card)
        return !memcmp((uint8_t *)disk.bytes + (size_t)(lba - disk.base) * MSC_BLOCK + at,
                       bytes, size);
    for (; size; at += MSC_BLOCK, bytes += MSC_BLOCK) {
        unsigned n = size < MSC_BLOCK ? size : MSC_BLOCK;
        if (!host_card(lba + at / MSC_BLOCK, block) || memcmp(block + at % MSC_BLOCK, bytes, n))
            return false;
        size -= n;
    }
    return true;
}

/* False when the computer gives up here. */
bool host_pass(void)
{
    if (!half())
        return false;
    ++host.passes;
    if (host_step && (lost || !host_step(host.now++))) {
        lost = true;
        return false;
    }
    if (!host_step)
        check(msc_step(host.now++), "msc_step");
    check(usb_model_valid(), "the controller was used wrongly");
    return half();
}

static void pass_only(void)
{
    unsigned at = host.cut_at;
    host.cut_at = 0;
    host_pass();
    host.cut_at = at;
}

int host_control(unsigned type, unsigned code, unsigned value, unsigned index, unsigned size,
                 uint8_t *out)
{
    uint8_t bytes[128];
    pass_only();
    if (lost)
        return -1;
    usb_model_setup(type, code, value, index, size);
    pass_only();
    int n = usb_model_take(0, bytes);
    if (n < 0)
        return n;
    pass_only();
    if (type & 128) {
        if (n == 64 && size > 64) {
            n += usb_model_take(0, bytes + 64);
            pass_only();
        }
        if (lost)
            return -1;
        usb_model_out(NULL, 0);
        pass_only();
    }
    if (out && n > 0)
        memcpy(out, bytes, n);
    return n;
}

void host_configure(void)
{
    host.count = 0;
    lost = false;
    usb_model_event(3u << 12);
    pass_only();
    check((!host_control(0, 5, 1, 0, 0, NULL) && !host_control(0, 9, 1, 0, 0, NULL)) || lost,
          "configure");
    host.wire = (usb_wire_t){0};
}

void host_clear(bool in)
{
    check(!host_control(2, 1, 0, in ? 0x82 : 2, 0, NULL) || lost, "CLEAR_FEATURE");
    *(in ? &host.wire.in : &host.wire.out) = false;
}

/* Bulk-Only Transport 1.0, 5.3.4 */
void host_recover(void)
{
    check(!host_control(0x21, 0xff, 0, 0, 0, NULL), "the mass storage reset");
    host.count = 0; /* Until then the device may go on with what it has. */
    host_clear(true);
    host_clear(false);
}

enum { CUT = -9 };

/* Longer than the longest VERIFY of the tests. */
static unsigned patience(void)
{
    return 200 * (disk.delay + 1);
}

int host_out(const uint8_t *bytes, unsigned size)
{
    for (unsigned i = 0; i < patience(); ++i) {
        int n = usb_model_wire_out(&host.wire, bytes, size);
        check(n != USB_WIRE_DROPPED, "the toggles of OUT differ");
        host.packets += n == USB_WIRE_TAKEN;
        if (n != USB_WIRE_NAK)
            return n;
        if (!host_pass())
            return CUT;
    }
    check(false, "the device takes no packet any more");
    return CUT;
}

int host_in(uint8_t packet[64])
{
    for (unsigned i = 0; i < patience(); ++i) {
        int n = usb_model_wire_in(&host.wire, packet);
        check(n != USB_WIRE_REPEAT, "the toggles of IN differ");
        host.packets += n >= 0;
        if (n != USB_WIRE_NAK)
            return n;
        if (!host_pass())
            return CUT;
    }
    check(false, "the device sends no packet any more");
    return CUT;
}

static uint32_t big(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

static uint32_t little(const uint8_t *p)
{
    return (uint32_t)p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0];
}

answer_t host_command(const uint8_t *cdb, unsigned size, bool in, uint32_t length, void *data)
{
    answer_t a = {.end = HOST_CUT};
    uint8_t cbw[31] = {'U', 'S', 'B', 'C'}, packet[64], *bytes = data;
    uint32_t tag = host.tag += 0x01010101;
    for (unsigned i = 0; i < 4; ++i) {
        cbw[4 + i] = tag >> 8 * i;
        cbw[8 + i] = length >> 8 * i;
    }
    cbw[12] = in ? 0x80 : 0;
    cbw[14] = size;
    memcpy(cbw + 15, cdb, size);
    host.count = host.sent = 0;
    int n = host_out(cbw, sizeof cbw);
    if (n == CUT)
        return a;
    if (n == USB_WIRE_STALL) {
        a.end = HOST_STALLED;
        return a;
    }
    unsigned count = size == 10 ? cdb[7] << 8 | cdb[8] : 0;
    if (cdb[0] == 0x2a && size == 10 && !in && count * MSC_BLOCK <= length &&
        big(cdb + 2) + (uint64_t)count <= disk.sectors) {
        host.first = big(cdb + 2);
        host.count = count;
        host.data = data;
    }
    while (a.moved < length) {
        unsigned want = length - a.moved < 64 ? length - a.moved : 64;
        if (in) {
            n = host_in(packet);
            check(n <= (int)want, "more data than asked for");
            if (n >= 0)
                memcpy(bytes + a.moved, packet, n);
            if (n >= 0 && cdb[0] == 0x28)
                check(holds(big(cdb + 2), a.moved, packet, n), "read something else");
        } else {
            n = host_out(bytes + a.moved, want);
            if (n == USB_WIRE_TAKEN) {
                n = want;
                host.sent += want;
            }
        }
        if (n == CUT)
            return a;
        if (n == USB_WIRE_STALL) {
            a.stalled = true;
            host_clear(in);
            break;
        }
        a.moved += n;
        if (n < (int)want)
            break;
    }
    for (unsigned i = 0;; ++i) {
        n = host_in(packet);
        if (n != USB_WIRE_STALL)
            break;
        if (i == 2) {
            a.end = HOST_STALLED;
            return a;
        }
        a.stalled = true;
        host_clear(true);
    }
    if (n == CUT)
        return a;
    check(n == 13 && !memcmp(packet, "USBS", 4) && little(packet + 4) == tag, "a wrong CSW");
    a.end = HOST_ENDED;
    a.residue = little(packet + 8);
    a.status = packet[12];
    check(a.residue <= length && a.status <= 2, "the numbers in the CSW");
    if (in)
        check(length - a.residue == a.moved, "the residue");
    if (!a.status && host.count) {
        check(length - a.residue == count * MSC_BLOCK, "the residue of a WRITE");
        check(!count || holds(host.first, 0, bytes, count * MSC_BLOCK),
              "good, and not on the card");
    }
    if (!host_step)
        host_guards();
    return a;
}

answer_t host_blocks(bool write, uint32_t lba, unsigned count, void *data)
{
    uint8_t cdb[10] = {write ? 0x2a : 0x28, 0, lba >> 24, lba >> 16, lba >> 8, lba, 0,
                       count >> 8, count};
    return host_command(cdb, sizeof cdb, !write, count * MSC_BLOCK, data);
}
