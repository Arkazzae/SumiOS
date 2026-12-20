#include "test.h"
#include "usb_model.h"
#include "../usb/ncm.h"
#include "../usb/otg.h"
#include <string.h>

static ncm_t memory;
static uint8_t bytes[128];

static void tick(void)
{
    CHECK(ncm_step());
    CHECK(usb_model_valid());
}

static int control(unsigned type, unsigned code, unsigned value, unsigned index, unsigned size)
{
    usb_model_setup(type, code, value, index, size);
    tick();
    int n = usb_model_take(0, bytes);
    if (n < 0)
        return n;
    tick();
    if (type & 128) {
        if (n == 64 && size > 64) {
            int m = usb_model_take(0, bytes + 64);
            CHECK(m >= 0);
            n += m;
            tick();
        }
        usb_model_out(NULL, 0);
        tick();
    }
    return n;
}

static void configure(void)
{
    usb_model_event(3u << 12);
    tick();
    CHECK_EQ(control(128, 6, 0x100, 0, 18), 18);
    CHECK(bytes[4] == 0xef && bytes[5] == 2 && bytes[6] == 1);
    CHECK_EQ(control(0, 5, 1, 0, 0), 0);
    CHECK_EQ(control(128, 6, 0x200, 0, 255), 94);
    CHECK(bytes[2] == 94 && bytes[4] == 2 && bytes[23] == 13);
    CHECK(bytes[57] == 0x81 && bytes[82] == 2 && bytes[89] == 0x82);
    CHECK_EQ(control(128, 6, 0x303, 0x409, 255), 26);
    for (unsigned i = 0; i < 12; ++i)
        CHECK(bytes[2 + 2 * i] == "02123456789A"[i] && !bytes[3 + 2 * i]);
    CHECK_EQ(control(0xa1, 0x80, 0, 0, 28), -2);
    CHECK_EQ(control(0, 9, 1, 0, 0), 0);
    CHECK_EQ(control(0xa1, 0x80, 0, 0, 28), 28);
    CHECK(bytes[2] == 1 && bytes[5] == 8 && bytes[17] == 8 && bytes[26] == 8);
    CHECK_EQ(control(0x21, 0x86, 0, 0, 4), -1);
    usb_model_out((uint8_t[]){0,4,0,0}, 4);
    tick();
    CHECK_EQ(usb_model_take(0, bytes), -2);
    CHECK_EQ(control(0x21, 0x86, 0, 0, 8), -1);
    usb_model_out((uint8_t[]){0,8,0,0,1,0,0,0}, 8);
    tick();
    CHECK_EQ(usb_model_take(0, bytes), 0);
    CHECK_EQ(control(0x21, 0x43, 0x0e, 0, 0), 0);
    CHECK(!ncm_online() && !usb_model_bulk(NULL, 0));
    CHECK_EQ(control(1, 11, 1, 0, 0), -2);
    CHECK_EQ(control(1, 11, 1, 1, 0), 0);
    CHECK_EQ(usb_model_take(1, bytes), 16);
    CHECK(bytes[0] == 0xa1 && bytes[1] == 0x2a);
    tick();
    CHECK_EQ(usb_model_take(1, bytes), 8);
    CHECK(bytes[0] == 0xa1 && !bytes[1] && bytes[2] == 1);
    tick();
    CHECK(ncm_online());
}

static void loopback(unsigned length)
{
    uint8_t wire[NCM_NTB], *data = ncm_transmit();
    if (!data) {
        CHECK(false);
        return;
    }
    for (unsigned i = 0; i < length; ++i)
        data[i] = i * 19;
    CHECK(!ncm_submit(13) && !ncm_submit(1515));
    CHECK(ncm_submit(length) && !ncm_transmit());
    unsigned size = length + 30;
    for (unsigned off = 0; off <= size; off += 64) {
        tick();
        tick(); /* Busy until the simulated host consumes this packet. */
        CHECK_EQ(usb_model_take(2, wire + off), size - off < 64 ? size - off : 64);
    }
    tick();
    CHECK(ncm_transmit());
    CHECK(!memcmp(wire, "NCMH", 4) && !memcmp(wire + 12, "NCM0", 4));
    const uint8_t *frame = NULL;
    for (unsigned off = 0; off <= size; off += 64) {
        CHECK(!ncm_receive(&frame));
        CHECK(usb_model_bulk(wire + off, size - off < 64 ? size - off : 64));
        tick();
    }
    CHECK(!usb_model_bulk(NULL, 0));
    CHECK_EQ(ncm_receive(&frame), length);
    if (frame)
        for (unsigned i = 0; i < length; ++i)
            CHECK_EQ(frame[i], (uint8_t)(i * 19));
    CHECK(!ncm_receive(&frame));
    tick();
}

static void aggregate(void)
{
    uint8_t block[63] = {
        'N','C','M','H',12,0,1,0,63,0,12,0, 'N','C','M','0',20,0,0,0,
        34,0,14,0, 49,0,14,0, 0,0,0,0, [34] = 1, [49] = 2,
    };
    const uint8_t *f;
    CHECK(usb_model_bulk(block, sizeof block));
    tick();
    CHECK(ncm_receive(&f) == 14 && *f == 1);
    tick();
    CHECK(!usb_model_bulk(NULL, 0));
    CHECK(ncm_receive(&f) == 14 && *f == 2);
    tick();
    /* A broken second entry invalidates the first as well. */
    const uint8_t bad[][2] = {{24,34}, {24,50}, {8,64}, {10,13}, {18,12}, {28,9}, {4,10}};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        uint8_t old = block[bad[i][0]];
        block[bad[i][0]] = bad[i][1];
        CHECK(usb_model_bulk(block, sizeof block));
        tick();
        CHECK(!ncm_receive(&f));
        block[bad[i][0]] = old;
    }
}

int main(void)
{
    usb_model_init();
    const uint8_t host[] = {2,0x12,0x34,0x56,0x78,0x9a};
    CHECK(ncm_open(&memory, host));
    CHECK(!ncm_open(&memory, host));
    otg_connect(true);
    configure();
    loopback(14);
    loopback(34);
    loopback(98);
    loopback(1514);
    aggregate();
    CHECK(usb_model_bulk(bytes, 64));
    tick();
    usb_model_event(1 << 11);
    tick();
    CHECK(!ncm_online() && !ncm_transmit());
    usb_model_event(1u << 31);
    tick();
    CHECK(ncm_online());
    CHECK_EQ(control(1, 11, 0, 1, 0), 0);
    CHECK(!ncm_online() && !usb_model_bulk(NULL, 0));
    configure();
    loopback(98);
    CHECK(ncm_submit(100));
    tick();
    usb_model_event(1 << 12);
    tick();
    CHECK(!ncm_online() && usb_model_take(2, bytes) == -1);
    ncm_close();
    CHECK(!usb_model_connected());
    otg_release();
    CHECK(usb_model_restored());
    TEST_END();
}
