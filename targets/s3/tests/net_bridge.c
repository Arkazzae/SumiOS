/* A private USB bus over stdin/stdout. The test speaks Ethernet, the
 * firmware still transfers each packet through the controller FIFOs. */
#include "../net/internal.h"
#include "../civil.h"
#include "../vault.h"
#include "usb_model.h"
#include "files_disk.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static s3_net_t page;
static uint32_t now = UINT32_MAX - 1100;
static uint8_t input[NCM_NTB], output[NCM_NTB];
static unsigned used;
static bool broken;

s3_net_t *s3_net_memory(void) { return &page; }
bool os_time(os_time_t *time) { (void)time; return false; }
int64_t s3_wall_utc(void) { return INT64_C(1700000000000000); }
const char *os_language(void) { return "en"; }

bool vault_random(uint8_t *out, size_t size)
{
    static unsigned pos;
    if (broken)
        return false;
    while (size--)
        *out++ = pos++;
    return true;
}

static void write16(unsigned value)
{
    putchar(value & 255);
    putchar(value >> 8);
}

static void pump(void)
{
    s3_portal_step(++now, 67);
    uint8_t packet[64];
    usb_model_take(1, packet);
    int size = usb_model_take(2, packet);
    if (size >= 0) {
        assert(used + size <= sizeof output);
        memcpy(output + used, packet, size);
        used += size;
        if (size < 64) {
            assert(used >= 44 && !memcmp(output, "NCMH", 4) &&
                   !memcmp(output + 12, "NCM0", 4) && output[20] == 30);
            assert(output[22] + 256u * output[23] == used - 30);
            write16(used - 30);
            assert(fwrite(output + 30, 1, used - 30, stdout) == used - 30);
            used = 0;
        }
    }
    assert(usb_model_valid());
}

static void drain(void)
{
    for (unsigned i = 0; i < 80; ++i) {
        pump();
        if (!page.usb.queued && !page.usb.count)
            break;
    }
    assert(!used && !page.usb.queued && !page.usb.count);
}

static void finish(void)
{
    write16(0);
    fwrite(s3_portal()->code, 1, 6, stdout);
    putchar(s3_portal()->state);
    putchar(s3_portal()->paired);
    fflush(stdout);
}

static void control(unsigned type, unsigned code, unsigned value, unsigned index)
{
    uint8_t data[64];
    usb_model_setup(type, code, value, index, 0);
    pump();
    assert(usb_model_take(0, data) == 0);
    pump();
}

static void open_link(void)
{
    usb_model_init();
    s3_portal_open();
    assert(s3_portal()->state == USB_START);
    for (int i = 0; i < 28; i++)
        pump();
    assert(usb_model_connected());
    usb_model_event(3u << 12);
    pump();
    control(0, 5, 6, 0);
    control(0, 9, 1, 0);
    control(1, 11, 1, 1);
    drain();
    assert(s3_portal()->state == USB_LISTEN);
    finish();
}

static void stop(void)
{
    s3_portal_close();
    for (unsigned i = 0; i < 30; ++i)
        pump();
    assert(!s3_portal_pending() && usb_model_restored());
    for (size_t i = 0; i < sizeof page; ++i)
        assert(!((uint8_t *)&page)[i]);
}

int main(void)
{
    files_fixture(true);
    /* A failed entropy source must never put a fixed code on the wire. */
    usb_model_init();
    broken = true;
    s3_portal_open();
    assert(s3_portal()->state == USB_FAILED && !s3_portal()->code[0]);
    stop();
    broken = false;
    s3_portal_open();
    pump();
    now += 30001;
    pump();
    assert(s3_portal()->state == USB_FAILED);
    stop();
    open_link();
    while (true) {
        int lo = getchar(), hi = getchar();
        if (hi < 0 || lo < 0)
            break;
        unsigned size = lo | hi << 8;
        if (!size) {
            now += 1000;
        } else if (size == 1) {
            usb_model_event(1 << 12);
        } else if (size == 2) {
            broken = true;
        } else {
            assert(size >= 14 && size <= NCM_FRAME);
            static const uint8_t header[30] = {
                'N','C','M','H',12,0,1,0,0,0,12,0,'N','C','M','0',16,0,0,0,30,
            };
            memcpy(input, header, 30);
            input[22] = size;
            input[23] = size >> 8;
            assert(fread(input + 30, 1, size, stdin) == size);
            size += 30;
            input[8] = size;
            input[9] = size >> 8;
            for (unsigned off = 0; off <= size; off += 64) {
                unsigned count = size - off < 64 ? size - off : 64;
                assert(usb_model_bulk(input + off, count));
                pump();
            }
        }
        drain();
        finish();
    }
    stop();
    return 0;
}
