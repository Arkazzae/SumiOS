/* USB 2.0 chapter 9 and HID 1.11. Only the foreground keyboard, or Sushi with
 * its keys alone, can enable the port or supply input. Host output is limited
 * to five LEDs. */
#include "hid.h"
#include "otg.h"
#include "../app.h"
#include "sumios/devices.h"
#ifdef S3_BLE
#include "../ble/system.h"
#endif
#include <string.h>

/* Retain the development USB identity of the SumiOS USB-HID build. */
static const uint8_t device[] = {
    18, 1, 0, 2, 0, 0, 0, 64, 0x3a, 0x30, 4, 0x40, 0, 1, 1, 2, 0, 1,
};
static const uint8_t reports[] = {
    /* Keyboard, ID 1. Eight modifiers, reserved byte, six keys. */
    5, 1, 9, 6, 0xa1, 1, 0x85, 1, 5, 7,
    0x19, 0xe0, 0x29, 0xe7, 0x15, 0, 0x25, 1, 0x75, 1, 0x95, 8, 0x81, 2,
    0x75, 8, 0x95, 1, 0x81, 1,
    5, 8, 0x19, 1, 0x29, 5, 0x75, 1, 0x95, 5, 0x91, 2, 0x75, 3, 0x95, 1, 0x91, 1,
    5, 7, 0x19, 0, 0x29, 0x65, 0x25, 0x65, 0x75, 8, 0x95, 6, 0x81, 0, 0xc0,
    /* Mouse, ID 2. Three buttons, signed relative X, Y and wheel. */
    5, 1, 9, 2, 0xa1, 1, 0x85, 2, 9, 1, 0xa1, 0,
    5, 9, 0x19, 1, 0x29, 3, 0x15, 0, 0x25, 1, 0x75, 1, 0x95, 3, 0x81, 2,
    0x75, 5, 0x95, 1, 0x81, 1, 5, 1, 9, 0x30, 9, 0x31, 9, 0x38,
    0x15, 0x81, 0x25, 0x7f, 0x75, 8, 0x95, 3, 0x81, 6, 0xc0, 0xc0,
};
static const uint8_t config[] = {
    9, 2, 34, 0, 1, 1, 0, 0x80, 50,
    9, 4, 0, 0, 1, 3, 0, 0, 0,
    9, 0x21, 0x11, 1, 0, 1, 0x22, sizeof reports, 0,
    7, 5, 0x81, 3, USB_INTERRUPT, 0, 5,
};
_Static_assert(sizeof reports <= USB_CONTROL, "report descriptor too large");

enum { QUEUE = 12 };
typedef struct {
    uint8_t id, bytes[8];
} report_t;
static struct {
    enum { OFF, STARTING, GAP, ATTACHED, CLOSING, DRAIN, RESTORE } phase;
    uint32_t now, since;
    bool addressed, configured, halted, suspended;
    uint8_t leds, expected, idle[2];
    report_t last[2], queue[QUEUE];
    unsigned first, count;
    uint32_t sent[2];
} h;

static unsigned length(unsigned id)
{
    return id == 1 ? 9 : 5;
}

static bool online(void)
{
    return h.configured && !h.halted && !h.suspended;
}

static void clear(void)
{
    h.first = h.count = 0;
    memset(h.queue, 0, sizeof h.queue);
    for (unsigned i = 0; i < 2; ++i) {
        h.last[i] = (report_t){.id = i + 1};
        h.sent[i] = h.now;
    }
}

static void neutral(void)
{
    clear();
    h.queue[0].id = 1;
    h.queue[1].id = 2;
    h.count = 2;
}

static void hid_reset(void)
{
    h.configured = h.addressed = h.suspended = h.halted = false;
    h.idle[0] = h.idle[1] = h.leds = h.expected = 0;
    clear();
}

static void hid_suspend(bool suspend)
{
    if (h.suspended != suspend) {
        h.suspended = suspend;
        neutral();
    }
}

static int descriptor(unsigned value, unsigned index, uint8_t *reply)
{
    if (value == 0x100 && !index) {
        memcpy(reply, device, sizeof device);
        return sizeof device;
    }
    if (value == 0x200 && !index) {
        memcpy(reply, config, sizeof config);
        return sizeof config;
    }
    if (value == 0x300 && !index) {
        memcpy(reply, "\4\3\11\4", 4);
        return 4;
    }
    if ((value == 0x301 || value == 0x302) && (index == 0x409 || !index)) {
        const char *s = value == 0x301 ? "SumiOS" : "SumiOS Keyboard";
        unsigned n = 2;
        for (; *s; ++s) {
            reply[n++] = *s;
            reply[n++] = 0;
        }
        reply[0] = n;
        reply[1] = 3;
        return n;
    }
    return USB_STALL;
}

static int configure(bool on)
{
    if (!otg_interrupt(on, false))
        return USB_STALL;
    h.configured = on;
    h.halted = false;
    h.idle[0] = h.idle[1] = h.leds = 0;
    clear();
    return 0;
}

static unsigned word(const uint8_t *p)
{
    return p[0] | p[1] << 8;
}

/* Return the descriptor's true size. The controller handles truncation
 * to wLength, short packets and the status stage. */
static int hid_setup(const uint8_t setup[8], uint8_t reply[USB_CONTROL])
{
    unsigned v = word(setup + 2), i = word(setup + 4), n = word(setup + 6);
    h.expected = 0;
    switch (setup[0] << 8 | setup[1]) {
    case 0x8006: return descriptor(v, i, reply);
    case 0x8106:
        if (!i && v == 0x2100) {
            memcpy(reply, config + 18, 9);
            return 9;
        }
        if (!i && v == 0x2200) {
            memcpy(reply, reports, sizeof reports);
            return sizeof reports;
        }
        break;
    case 0x0005: /* SET_ADDRESS */
        if (!i && !n && v < 128 && !h.configured) {
            otg_address(v);
            h.addressed = v != 0;
            return 0;
        }
        break;
    case 0x0009:
        if (!i && !n && v <= 1 && h.addressed)
            return configure(v != 0);
        break;
    case 0x8008:
        if (!i && !v && n == 1 && h.addressed) {
            reply[0] = h.configured;
            return 1;
        }
        break;
    case 0x810a:
        if (!i && !v && n == 1 && h.configured) {
            reply[0] = 0;
            return 1;
        }
        break;
    case 0x010b:
        if (!i && !v && !n && h.configured)
            return configure(true);
        break;
    case 0x8000: case 0x8100: case 0x8200:
        if (v || n != 2 || (setup[0] == 0x81 && !h.configured))
            break;
        if (!i || (setup[0] == 0x82 && (i == 0x80 || (i == 0x81 && h.configured)))) {
            reply[0] = i == 0x81 && h.halted;
            reply[1] = 0;
            return 2;
        }
        break;
    case 0x0201: case 0x0203: /* CLEAR/SET_FEATURE (endpoint halt) */
        if (i == 0x81 && !n && !v && h.configured && otg_interrupt(true, setup[1] == 3)) {
            h.halted = setup[1] == 3;
            neutral();
            return 0;
        }
        break;
    case 0xa101: /* GET_REPORT */
        if (i || !h.configured)
            break;
        if (v == 0x101 || v == 0x102) {
            unsigned size = length(v & 255);
            memcpy(reply, &h.last[(v & 255) - 1], size);
            return size;
        }
        if (v == 0x201) {
            reply[0] = 1;
            reply[1] = h.leds;
            return 2;
        }
        break;
    case 0x2109:
        if (!i && h.configured && v == 0x201 && (n == 1 || n == 2)) {
            h.expected = n;
            return USB_OUTPUT;
        }
        break;
    case 0x210a: /* SET_IDLE, in units of four milliseconds */
        if (!i && !n && h.configured && (v & 255) <= 2) {
            for (unsigned j = 0; j < 2; ++j)
                if (!(v & 255) || (v & 255) == j + 1)
                    h.idle[j] = v >> 8;
            return 0;
        }
        break;
    case 0xa102:
        if (!i && n == 1 && h.configured && (v == 1 || v == 2)) {
            reply[0] = h.idle[v - 1];
            return 1;
        }
        break;
    }
    return USB_STALL;
}

static bool hid_output(const uint8_t *packet, unsigned count)
{
    unsigned expected = h.expected;
    h.expected = 0;
    if (!expected || expected != count || (count == 2 && packet[0] != 1))
        return false;
    h.leds = packet[count - 1] & 31;
    return true;
}

static bool keyboard(void)
{
    return !strcmp(s3_app_id(), "keyboard");
}

static bool caller(void)
{
    return keyboard() || s3_app_sushi();
}

#ifdef S3_BLE
/* The connection stays for a while after its user, and a key that is down
 * would repeat on the computer all that time. */
static void bluetooth_off(void)
{
    static const uint8_t up[8];
    s3_ble_use_send(1, up, 8);
    s3_ble_use_send(2, up, 4);
    s3_ble_use(false);
}
#endif

static void stop(void)
{
    otg_connect(false);
    hid_reset();
    h.phase = RESTORE;
    h.since = h.now;
}

static void leave(void)
{
    s3_turn_reset();
#ifdef S3_BLE
    bluetooth_off();
#endif
    if (h.phase == OFF || h.phase > ATTACHED)
        return;
    if (h.phase == ATTACHED && online()) {
        neutral();
        h.phase = CLOSING;
    } else {
        stop();
    }
}

/* The system ends it, for the lock or with the app, so nothing that waits is
 * typed any more. An app that ends it itself has its last reports sent. */
void s3_hid_close(void)
{
#ifdef S3_BLE
    s3_ble_use_drop();
#endif
    leave();
}

bool os_hid(int transport)
{
    if (!caller())
        return false;
    if (transport != OS_HID_USB) {
        leave();
#ifdef S3_BLE
        if (transport == OS_HID_BLE)
            return s3_ble_use(true);
#endif
        return transport == OS_HID_OFF;
    }
#ifdef S3_BLE
    bluetooth_off();
#endif
    if (h.phase != OFF)
        return h.phase <= ATTACHED;
    static const otg_function_t device_class = {hid_setup, hid_output, hid_reset, hid_suspend, NULL};
    if (!otg_start(&device_class)) {
        s3_app_deny(); /* The Portal may have the port. */
        return false;
    }
    hid_reset();
    h.phase = STARTING;
    return true;
}

void os_hid_state(os_hid_t *out)
{
    if (out) {
        bool enabled = caller() && h.phase >= STARTING && h.phase <= ATTACHED;
#ifdef S3_BLE
        if (caller() && !enabled) {
            s3_ble_use_state(out);
            return;
        }
#endif
        *out = (os_hid_t){.failed = !enabled, .online = enabled && online(), .code = -1};
    }
}

bool os_hid_send(unsigned id, const uint8_t *data, size_t size)
{
    /* The mouse is the keyboard app's alone. */
    if (!data || !(id == 1 ? caller() : id == 2 && keyboard()))
        return false;
#ifdef S3_BLE
    if (s3_ble_use_send(id, data, size))
        return true;
#endif
    if (h.phase != ATTACHED || !online() ||
        !((id == 1 && size == 8) || (id == 2 && size == 4)))
        return false;
    if (h.count == QUEUE) {
        /* A full queue must never swallow the only release. Sushi types a
         * text: what waits stays, and it sends the refused report again. */
        if (keyboard())
            neutral();
        return false;
    }
    report_t *r = h.queue + (h.first + h.count++) % QUEUE;
    r->id = id;
    memcpy(r->bytes, data, size);
    return true;
}

static void submit(const report_t *r)
{
    unsigned i = r->id - 1;
    otg_send((const uint8_t *)r, length(r->id));
    h.sent[i] = h.now;
    h.last[i] = *r;
    /* Idle refresh repeats button state but never relative movement. */
    if (i)
        memset(h.last[i].bytes + 1, 0, 7);
}

bool s3_hid_pending(void)
{
    return h.phase != OFF;
}

bool s3_hid_draining(void)
{
    return h.phase == CLOSING || h.phase == DRAIN;
}

void s3_hid_step(uint32_t now)
{
    h.now = now;
    if (h.phase == OFF)
        return;
    if (h.phase == STARTING) {
        h.phase = GAP;
        h.since = now;
        return;
    }
    if (h.phase == RESTORE) {
        if (now - h.since >= 25) {
            otg_release();
            h.phase = OFF;
        }
        return;
    }
    if (h.phase == GAP) {
        if (now - h.since < 25)
            return;
        otg_connect(true);
        h.phase = ATTACHED;
    }
    if (h.phase == CLOSING) {
        /* Time the host from our first chance to post the releases.
         * The last poll may have preceded an expensive draw. */
        h.since = now;
        h.phase = DRAIN;
    }
    if (!otg_poll() || (h.phase == DRAIN &&
            (!online() || now - h.since >= 30 || (!h.count && otg_ready())))) {
        stop();
        return;
    }
    if (!online() || !otg_ready())
        return;
    if (h.count) {
        submit(&h.queue[h.first]);
        h.first = (h.first + 1) % QUEUE;
        --h.count;
    } else {
        for (unsigned i = 0; i < 2; ++i)
            if (h.idle[i] && now - h.sent[i] >= h.idle[i] * 4u) {
                submit(h.last + i);
                break;
            }
    }
}
