/* Drive both EP0 and the interrupt pipe through register and FIFO accesses. */
#include "test.h"
#include "usb_model.h"
#include "../usb/hid.h"
#include "../usb/otg.h"
#include "../app.h"
#include "sumios/devices.h"
#include <string.h>

static const char *app = "keyboard";
static uint32_t now;
static uint8_t bytes[64];
static bool tilt;
const char *s3_app_id(void) { return app; }
static bool genuine; /* The gate's verdict, as app_host.c joins it with the id. */
bool s3_app_sushi(void) { return genuine && !strcmp(app, S3_SUSHI); }
static unsigned denied;
void s3_app_deny(void) { ++denied; }
#ifdef S3_BLE
/* Built twice: here Bluetooth answers for OS_HID_BLE, ble/system.c. */
#include "../ble/system.h"
static struct {
    bool allowed, used, online;
    unsigned sent, waits; /* `waits`: reports that the computer does not have yet. */
    uint8_t keys[8], mouse[4]; /* What the computer has. */
} ble;
bool s3_ble_use(bool on) { return ble.used = on && ble.allowed; }
void s3_ble_use_state(os_hid_t *out)
{
    *out = (os_hid_t){.online = ble.used && ble.online, .failed = !ble.used, .code = -1};
}
bool s3_ble_use_send(unsigned report, const uint8_t *data, size_t size)
{
    bool sent = ble.used && ble.online && size == (report == 1 ? 8 : 4);
    CHECK(data);
    ble.sent += sent;
    if (sent)
        memcpy(report == 1 ? ble.keys : ble.mouse, data, size);
    return sent;
}
void s3_ble_use_drop(void)
{
    if (ble.used)
        ble.waits = 0;
}
#endif
bool os_tilt(os_tilt_t *sample) { *sample = (os_tilt_t){0}; return tilt; }

static void tick(void)
{
    s3_hid_step(++now);
    CHECK(usb_model_valid());
}

static bool online(void)
{
    os_hid_t state;
    os_hid_state(&state);
    CHECK_EQ(state.code, -1);
    CHECK(!state.pairing && !state.peer[0]);
    return state.online;
}

static void start(void)
{
    usb_model_init();
    CHECK(os_hid(OS_HID_USB));
    CHECK(s3_hid_pending() && !online());
    for (unsigned i = 0; i < 25; ++i) {
        tick();
        CHECK(!usb_model_connected());
    }
    tick();
    CHECK(usb_model_connected());
    usb_model_event(3u << 12);
    tick();
    CHECK_EQ(otg_read(0x60080024), 128);
    CHECK_EQ(otg_read(0x60080028), (64 << 16) | 128);
    CHECK_EQ(otg_read(0x60080104), (64 << 16) | 192);
}

static int request(unsigned type, unsigned code, unsigned value, unsigned index, unsigned size)
{
    usb_model_setup(type, code, value, index, size);
    tick();
    int n = usb_model_take(0, bytes);
    if (n >= 0) {
        tick();
        if (type & 128 && (n < 64 || size == 64)) {
            usb_model_out(NULL, 0);
            tick();
        }
    }
    return n;
}

static void configure(void)
{
    CHECK_EQ(request(0, 5, 37, 0, 0), 0);
    CHECK_EQ((otg_read(0x60080800) >> 4) & 127, 37);
    CHECK_EQ(request(128, 8, 0, 0, 1), 1);
    CHECK(!bytes[0]);
    CHECK_EQ(request(0, 9, 1, 0, 0), 0);
    CHECK(online());
}

static void descriptors(void)
{
    CHECK_EQ(request(0x80, 6, 0x100, 0, 8), 8);
    CHECK_EQ(bytes[7], 64);
    CHECK_EQ(request(0x80, 6, 0x100, 0, 255), 18);
    CHECK_EQ(bytes[17], 1);
    CHECK_EQ(request(0x80, 6, 0x200, 0, 9), 9);
    CHECK_EQ(bytes[2], 34);
    CHECK_EQ(request(0x80, 6, 0x200, 0, 34), 34);
    CHECK(bytes[14] == 3 && bytes[18] == 9 && bytes[19] == 0x21);
    CHECK(bytes[29] == 0x81 && bytes[30] == 3 && bytes[31] == 16 && bytes[33] == 5);
    unsigned total = bytes[25];
    CHECK_EQ(request(0x80, 6, 0x300, 0, 255), 4);
    CHECK_EQ(request(0x80, 6, 0x302, 0x409, 255), 32);
    CHECK(bytes[2] == 'S' && bytes[3] == 0);
    CHECK_EQ(request(0x80, 6, 0x303, 0, 255), -2);
    CHECK_EQ(request(0x80, 6, 0x600, 0, 10), -2);
    CHECK_EQ(request(0, 5, 128, 0, 0), -2);
    CHECK_EQ(request(0, 9, 1, 0, 0), -2);
    configure();
    CHECK_EQ(request(0x81, 6, 0x2100, 0, 9), 9);
    CHECK_EQ(bytes[7], total);
    CHECK(total > 64 && total < 128);
    if (total <= 64 || total >= 128)
        return;
    CHECK_EQ(request(0x81, 6, 0x2200, 0, 65535), 64);
    uint8_t report[128];
    memcpy(report, bytes, 64);
    CHECK_EQ(usb_model_take(0, bytes), total - 64);
    memcpy(report + 64, bytes, total - 64);
    usb_model_out(NULL, 0);
    tick();
    /* Independently count the HID fields, including constant padding. */
    unsigned id = 0, width = 0, count = 0, input[3] = {0}, output[3] = {0};
    for (unsigned i = 0; i < total;) {
        unsigned tag = report[i++];
        if (tag == 0xc0)
            continue;
        if ((tag & 3) != 1 || i >= total) {
            CHECK(false);
            break;
        }
        unsigned value = report[i++];
        if (tag == 0x85) id = value;
        if (tag == 0x75) width = value;
        if (tag == 0x95) count = value;
        if (id > 2) {
            CHECK(false);
            break;
        }
        if (tag == 0x81) input[id] += count * width;
        if (tag == 0x91) output[id] += count * width;
    }
    CHECK(input[1] == 64 && input[2] == 32 && output[1] == 8 && !output[2]);
    /* A new SETUP can abort a descriptor before the host reads it. */
    usb_model_setup(0x81, 6, 0x2200, 0, 128);
    tick();
    CHECK_EQ(request(0x80, 8, 0, 0, 1), 1);
    CHECK_EQ(bytes[0], 1);
}

static void controls(void)
{
    CHECK_EQ(request(0x21, 9, 0x201, 0, 2), -1);
    usb_model_out((uint8_t[]){1, 0xff}, 2);
    tick();
    CHECK_EQ(usb_model_take(0, bytes), 0);
    tick();
    CHECK_EQ(request(0xa1, 1, 0x201, 0, 2), 2);
    CHECK(bytes[0] == 1 && bytes[1] == 31);
    CHECK_EQ(request(0x21, 9, 0x201, 0, 2), -1);
    usb_model_out((uint8_t[]){2, 1}, 2);
    tick();
    CHECK_EQ(usb_model_take(0, bytes), -2);
    CHECK_EQ(request(0x21, 9, 0x201, 0, 3), -2);
    CHECK_EQ(request(0x21, 9, 0x101, 0, 8), -2);
    CHECK_EQ(request(0x81, 10, 0, 0, 1), 1);
    CHECK_EQ(request(0x01, 11, 0, 0, 0), 0);
    CHECK_EQ(request(0x02, 3, 0, 0x81, 0), 0);
    CHECK(!online());
    CHECK_EQ(request(0x82, 0, 0, 0x81, 2), 2);
    CHECK_EQ(bytes[0], 1);
    CHECK_EQ(request(0x02, 1, 0, 0x81, 0), 0);
    CHECK(online());
    CHECK_EQ(usb_model_take(1, bytes), 9);
    tick();
    CHECK_EQ(usb_model_take(1, bytes), 5);
    tick();
}

static void neutral(void)
{
    for (int id = 1; id <= 2; ++id) {
        int n = usb_model_take(1, bytes);
        CHECK_EQ(n, id == 1 ? 9 : 5);
        CHECK_EQ(bytes[0], id);
        for (int i = 1; i < n; ++i)
            CHECK(!bytes[i]);
        tick();
    }
}

static void reports(void)
{
    uint8_t key[8] = {2, 0, 4}, mouse[] = {1, 7, 0xfc, 0};
    CHECK(!os_hid_send(1, key, 7) && !os_hid_send(2, NULL, 4) && !os_hid_send(3, key, 8));
    CHECK(os_hid_send(1, key, 8));
    CHECK(os_hid_send(2, mouse, 4));
    key[2] = 5;
    tick();
    tick();
    CHECK_EQ(usb_model_take(1, bytes), 9);
    CHECK(bytes[0] == 1 && bytes[1] == 2 && bytes[3] == 4);
    tick();
    CHECK_EQ(usb_model_take(1, bytes), 5);
    CHECK(bytes[0] == 2 && !memcmp(bytes + 1, mouse, 4));
    tick();
    CHECK_EQ(request(0xa1, 1, 0x102, 0, 64), 5);
    CHECK(bytes[1] == 1 && !bytes[2] && !bytes[3] && !bytes[4]);
    CHECK_EQ(request(0x21, 10, 0x0102, 0, 0), 0);
    CHECK_EQ(request(0xa1, 2, 2, 0, 1), 1);
    CHECK_EQ(bytes[0], 1);
    for (int i = 0; i < 5; ++i)
        tick();
    CHECK_EQ(usb_model_take(1, bytes), 5);
    CHECK(bytes[0] == 2 && bytes[1] == 1 && !bytes[2] && !bytes[3]);
    CHECK_EQ(request(0x21, 10, 0, 0, 0), 0);
    for (unsigned i = 0; i < 12; ++i)
        CHECK(os_hid_send(1, key, sizeof key));
    CHECK(!os_hid_send(1, key, sizeof key));
    tick();
    neutral();
    CHECK(os_hid_send(1, key, sizeof key));
    tick();
    usb_model_event(1 << 11);
    tick();
    CHECK(!online() && !os_hid_send(1, key, sizeof key));
    usb_model_event(1u << 31);
    tick();
    neutral();
    CHECK(os_hid_send(1, key, sizeof key));
    tick();
    usb_model_event(3 << 12);
    tick();
    CHECK(!online());
    CHECK_EQ(usb_model_take(1, bytes), -1);
    CHECK_EQ((otg_read(0x60080800) >> 4) & 127, 0);
    configure();
    CHECK_EQ(request(0, 9, 0, 0, 0), 0);
    CHECK(!online());
    CHECK_EQ(request(0, 9, 1, 0, 0), 0);
}

static unsigned written;
static bool write_gyro(uint8_t addr, uint8_t reg, const uint8_t *p, size_t n)
{
    CHECK_EQ(addr, BMI270_ADDRESS);
    CHECK(!written ? (reg == 0x42 && n == 2 && p[0] == 0xe8 && !p[1])
                   : (reg == 0x7d && n == 1 && p[0] == 6));
    ++written;
    return true;
}

static bool read_gyro(uint8_t addr, uint8_t reg, uint8_t *p, size_t n)
{
    CHECK(addr == BMI270_ADDRESS && reg == 0x12 && n == 6);
    memcpy(p, "\x4c\x04\0\0\xda\xfd", 6);
    return true;
}

static void rotation(void)
{
    const bmi270_bus_t bus = {read_gyro, write_gyro};
    int16_t v[3];
    CHECK(!os_turn(v));
    tilt = true;
    CHECK(!os_turn(v));
    s3_hid_motion(UINT32_MAX - 50, &bus);
    CHECK_EQ(written, 2);
    s3_hid_motion(33, &bus);
    CHECK(!os_turn(v));
    s3_hid_motion(34, &bus);
    CHECK(os_turn(v) && v[0] == 1100 && v[1] == 0 && v[2] == -550);
    CHECK(!s3_turn_fast());
    app = "nightsky";
    CHECK(os_turn(v) && s3_turn_fast());
    CHECK(!os_hid(OS_HID_USB) && !os_hid(OS_HID_BLE));
    s3_turn_reset();
    CHECK(!s3_turn_fast() && !os_turn(v));
    s3_turn_reset();
    app = "keyboard";
}

/* Whether the open app gets nothing at all from the devices of this file. */
static bool closed(void)
{
    static const uint8_t keys[8] = {0, 0, 4};
    os_hid_t state;
    int16_t v[3];
    os_hid_state(&state);
    return !os_hid(OS_HID_USB) && !os_hid(OS_HID_BLE) && !os_hid(OS_HID_OFF) && state.failed && !state.online &&
           !os_hid_send(1, keys, 8) && !os_hid_send(2, keys, 4) && !os_turn(v);
}

static void finish_usb(void)
{
    for (unsigned i = 0; i < 65 && s3_hid_pending(); ++i)
        tick();
    CHECK(!s3_hid_pending() && usb_model_restored());
}

static void finish(void)
{
    finish_usb();
    CHECK(!online());
}

/* Sushi types a text: every report comes once and in order, however full the
 * queue is, and the last key goes up when the app closes. */
static void sushi(void)
{
    uint8_t keys[8] = {0}, mouse[4] = {1};
    int16_t v[3];
    usb_model_init();
    app = S3_SUSHI;
    CHECK(closed() && !s3_hid_pending()); /* A package from outside with this id. */
    genuine = true;
    start();
    configure();
    tilt = true;
    CHECK(!os_hid_send(2, mouse, 4) && !os_turn(v));
    /* The first answer is no for Keyboard too, but then the gyro starts. */
    s3_hid_motion(now, &(bmi270_bus_t){read_gyro, write_gyro});
    CHECK_EQ(written, 2); /* Those of rotation(). */
    unsigned sent = 0, got = 0, refused = 0;
    while (got < 60) {
        while (sent < 60) {
            keys[2] = (uint8_t)(4 + sent);
            if (!os_hid_send(1, keys, 8)) {
                ++refused;
                break;
            }
            ++sent;
        }
        tick();
        CHECK_EQ(usb_model_take(1, bytes), 9);
        CHECK(bytes[0] == 1 && bytes[3] == 4 + got);
        ++got;
        if (test_failures)
            return;
    }
    CHECK(refused > 40);
    /* Closed with keys that still wait: none of them comes, and all go up. So
     * it is when the app closes, and when the system stops an app that stays
     * open, which then sends nothing more and is told. */
    for (int open = 0; open < 2; ++open) {
        CHECK(os_hid_send(1, keys, 8) && os_hid_send(1, keys, 8));
        s3_hid_close();
        app = open ? S3_SUSHI : "";
        CHECK(s3_hid_draining() && !os_hid_send(1, keys, 8));
        s3_hid_close(); /* Again, on every turn. */
        tick();
        neutral();
        os_hid_t state;
        os_hid_state(&state);
        CHECK(state.failed && !state.online);
        finish_usb();
        app = S3_SUSHI;
        if (!open) {
            start();
            configure();
        }
    }
    app = "keyboard";
}

/* The screen locks over the open app: the runtime closes the connection on every
 * turn until the PIN is there. `held`: the computer has the key already. */
static void locked(const char *id, bool held)
{
    static const uint8_t keys[8] = {0, 0, 4};
    os_hid_t state;
    usb_model_init();
    app = id;
    genuine = true;
    start();
    configure();
    CHECK(os_hid_send(1, keys, 8));
    if (held) {
        tick();
        CHECK_EQ(usb_model_take(1, bytes), 9);
        CHECK_EQ(bytes[3], 4);
        tick();
    }
    for (int i = 0; i < 5; ++i)
        CHECK(os_hid_send(1, keys, 8));
    unsigned releases = 0;
    for (int i = 0; i < 200; ++i) {
        s3_hid_close();
        tick();
        CHECK(!os_hid_send(1, keys, 8));
        int n = usb_model_take(1, bytes);
        for (int k = 1; k < n; ++k)
            CHECK(!bytes[k]); /* None of those that waited. */
        releases += n > 0;
        os_hid_state(&state);
        CHECK(state.failed && !state.online);
    }
    CHECK_EQ(releases, 2);
    CHECK(!s3_hid_pending() && usb_model_restored());
    /* After the PIN the app asks again, and nothing old comes. */
    usb_model_init();
    start();
    configure();
    for (int i = 0; i < 20; ++i)
        tick();
    CHECK_EQ(usb_model_take(1, bytes), -1);
    s3_hid_close();
    finish();
    app = "keyboard";
}

/* The Portal or the drive has the port, and the lock leaves it alone. */
static void others(void)
{
    static const otg_function_t other = {0};
    usb_model_init();
    CHECK(otg_start(&other));
    otg_connect(true);
    for (int i = 0; i < 50; ++i) {
        s3_hid_close();
        s3_hid_step(++now);
        CHECK(usb_model_connected() && !s3_hid_pending());
    }
    CHECK(!otg_start(&other)); /* It is still theirs. */
    otg_connect(false);
    otg_release();
    CHECK(usb_model_restored());
}

#ifdef S3_BLE
/* One way at a time, and only for the Keyboard app and Sushi. */
static void bluetooth(void)
{
    static const uint8_t keys[8] = {0, 0, 4};
    usb_model_init();
    CHECK(!os_hid(OS_HID_BLE)); /* switched off in Settings */
    ble.allowed = ble.online = true;
    CHECK(!online());
    CHECK(os_hid(OS_HID_BLE) && online() && !s3_hid_pending());
    CHECK(os_hid_send(1, keys, 8) && os_hid_send(2, keys, 4) && ble.sent == 2);
    CHECK(!os_hid_send(3, keys, 2) && !os_hid_send(1, NULL, 8));
    app = "notes";
    CHECK(!online() && !os_hid_send(1, keys, 8) && !os_hid(OS_HID_BLE) && ble.sent == 2);
    app = "keyboard";
    CHECK(ble.keys[2] == 4 && ble.mouse[2] == 4);
    CHECK(os_hid(OS_HID_USB) && !ble.used && s3_hid_pending() && !online());
    CHECK(!ble.keys[2] && !ble.mouse[2]); /* They would repeat over a connection that stays. */
    CHECK(!os_hid_send(1, keys, 8) && ble.sent == 4);
    CHECK(os_hid(OS_HID_BLE) && ble.used && online());
    finish_usb();
    CHECK(online()); /* the port's end is not Bluetooth's */
    s3_hid_close();
    CHECK(!ble.used && !online());
    os_hid(OS_HID_BLE);
    CHECK(os_hid(OS_HID_OFF) && !ble.used);

    genuine = false;
    app = S3_SUSHI;
    CHECK(closed() && !ble.used);
    genuine = true;
    CHECK(os_hid(OS_HID_BLE) && online());
    ble.sent = 0;
    CHECK(!os_hid_send(2, keys, 4) && !ble.sent && os_hid_send(1, keys, 8) && ble.keys[2] == 4);
    ble.waits = 30;
    s3_hid_close(); /* In the middle of a letter. */
    CHECK(!ble.keys[2] && !ble.used && !ble.waits);
    app = "keyboard";
    CHECK(os_hid(OS_HID_BLE) && os_hid_send(1, keys, 8) && os_hid_send(2, keys, 4));
    ble.waits = 30;
    s3_hid_close();
    CHECK(!ble.keys[2] && !ble.mouse[2] && !ble.used && !ble.waits);
    unsigned sent = ble.sent;
    for (int i = 0; i < 50; ++i)
        s3_hid_close();
    CHECK(ble.sent == sent && !online());
    /* An app that goes by itself has its last reports sent. */
    CHECK(os_hid(OS_HID_BLE));
    ble.waits = 30;
    CHECK(os_hid(OS_HID_OFF) && ble.waits == 30);
}
#endif

int main(void)
{
    now = UINT32_MAX - 10;
    app = "notes";
    CHECK(!os_hid(OS_HID_USB) && !s3_hid_pending());
    app = "keyboard";
    CHECK(!os_hid(OS_HID_BLE));
    start();
    descriptors();
    controls();
    reports();
    rotation();
    s3_hid_close();
    app = "notes";
    CHECK(!online() && s3_hid_draining());
    now += 80; /* Last poll was before a slow panel transfer. */
    tick();
    neutral();
    CHECK(!s3_hid_draining() && s3_hid_pending());
    finish();
    app = "keyboard";
    start();
    configure();
    CHECK(os_hid(OS_HID_OFF));
    finish(); /* A host that stops polling must not keep the pins. */
    /* The port is somebody else's, as while the Portal runs. */
    usb_model_init();
    static const otg_function_t other = {0};
    CHECK(!denied && otg_start(&other));
    CHECK(!os_hid(OS_HID_USB) && !s3_hid_pending() && !online());
    CHECK_EQ(denied, 1);
    otg_release();
    usb_model_init();
    usb_model_stuck(true, false);
    CHECK(!os_hid(OS_HID_USB) && usb_model_restored());
    start();
    usb_model_stuck(false, true);
    usb_model_event(1 << 12);
    tick();
    finish();
    sushi();
    for (int held = 0; held < 2; ++held) {
        locked("keyboard", held);
        locked(S3_SUSHI, held);
    }
    others();
#ifdef S3_BLE
    bluetooth();
#endif
    TEST_END();
}
