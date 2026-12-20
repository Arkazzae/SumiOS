/* QEMU only. Run the package, scheduler and controller against a host
 * on a memory-backed USB bus. There is no physical USB output here. */
#include "app.h"
#include "bus.h"
#include "desktop.h"
#include "keys.h"
#include "usb/hid.h"
#include "tests/usb_model.h"
#include "sumios/devices.h"
#include "uart.h"
#include <string.h>

static unsigned step, polls;

bool s3_keys_init(void)
{
    usb_model_init();
    return true;
}

bool s3_button(void) { return false; }

/* An absent accelerometer must leave mouse keys usable. */
bool __wrap_s3_bus_read(uint8_t address, uint8_t reg, uint8_t *data, size_t count)
{
    (void)address;
    (void)reg;
    (void)data;
    (void)count;
    return false;
}

static bool fail(const char *message)
{
    emit(message);
    step = 100;
    return false;
}

static bool report(unsigned id, uint8_t button, uint8_t x, uint8_t key)
{
    uint8_t received[64], expected[9] = {id, button, x, key};
    int n = usb_model_take(1, received);
    if (n == -1 && usb_model_connected())
        return false;
    if (n != (id == 1 ? 9 : 5) || memcmp(received, expected, n))
        return fail("!hid-report\n");
    return true;
}

bool s3_key_event(keymap_t *map, int64_t now, os_key_t *out)
{
    (void)now;
    if (++polls < 6)
        return false;
    uint8_t packet[64];
    int n;
    os_hid_t state;
    *out = (os_key_t){.kind = OS_PRESS};
    switch (step) {
    case 0: case 1: case 2:
        out->code = S3_KEY_LEFT;
        break;
    case 3:
        out->code = S3_KEY_ENTER;
        break;
    case 4:
        if (!map->typing || strcmp(s3_app_id(), "keyboard") ||
            s3_hid_pending() || !usb_model_restored())
            return fail("!hid-launch\n");
        emit("@hid-local\n");
        out->code = 'u';
        out->held = OS_CTRL;
        break;
    case 5:
        if (!usb_model_connected())
            return false;
        usb_model_event(3u << 12); /* reset and enumeration done */
        break;
    case 6:
        usb_model_setup(0x80, 6, 0x100, 0, 18);
        break;
    case 7:
        n = usb_model_take(0, packet);
        if (n == -1)
            return false;
        if (n != 18 || packet[1] != 1 || packet[7] != 64)
            return fail("!hid-descriptor\n");
        usb_model_out(NULL, 0);
        break;
    case 8:
        usb_model_setup(0, 5, 7, 0, 0);
        break;
    case 9:
        n = usb_model_take(0, packet);
        if (n == -1)
            return false;
        if (n)
            return fail("!hid-address\n");
        usb_model_setup(0, 9, 1, 0, 0);
        break;
    case 10:
        n = usb_model_take(0, packet);
        if (n == -1)
            return false;
        os_hid_state(&state);
        if (n || !state.online || !usb_model_valid())
            return fail("!hid-config\n");
        emit("@hid-online\n");
        out->code = 'a';
        break;
    case 11:
        if (!report(1, 0, 0, 4))
            return false;
        out->code = 'a';
        out->kind = OS_RELEASE;
        break;
    case 12:
        if (!report(1, 0, 0, 0))
            return false;
        emit("@hid-key\n");
        out->code = S3_KEY_TAB;
        break;
    case 13:
        if (map->typing)
            return fail("!hid-tab\n");
        if (!report(1, 0, 0, 0))
            return false;
        break;
    case 14:
        if (!report(2, 0, 0, 0))
            return false;
        out->code = S3_KEY_RIGHT;
        break;
    case 15:
        if (!report(2, 0, 8, 0))
            return false;
        out->code = ' ';
        break;
    case 16:
        if (!report(2, 1, 0, 0))
            return false;
        emit("@hid-mouse\n");
        out->code = GO_HOME; /* Exit with a button still down. */
        break;
    case 17: case 18:
        if (!report(step - 16, 0, 0, 0))
            return false;
        break;
    case 19:
        if (s3_hid_pending())
            return false;
        if (*s3_app_id() || !usb_model_restored())
            return fail("!hid-restore\n");
        emit("@hid-ok\n");
        break;
    default:
        return false;
    }
    ++step;
    return out->code != 0;
}
