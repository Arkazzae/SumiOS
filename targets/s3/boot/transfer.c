/* Script the endpoint and keys. All other code, including cache writes,
 * app mapping and scheduler dispatch, runs on the emulated S3. */
#include "keys.h"
#include "app.h"
#include "bus.h"
#include "catalog/xip.h"
#include "tests/card_model.h"
#include "transfer.h"
#include "transfer_vectors.h"
#include "uart.h"
#include <string.h>

static bool installed, retry;
static unsigned received, sent;

static unsigned receive(uint8_t *bytes, unsigned room)
{
    unsigned n = sizeof requests - received;
    if (n > room)
        n = room;
    if (n > 41)
        n = 41;
    memcpy(bytes, requests + received, n);
    received += n;
    return n;
}

static unsigned transmit(const uint8_t *bytes, unsigned count)
{
    const uint8_t *expected = retry ? replies : declined;
    unsigned required = retry ? sizeof replies : sizeof declined;
    unsigned n = count > 8 ? 8 : count;
    if (n > required - sent || memcmp(bytes, expected + sent, n)) {
        emit("!reply\n");
        return 0;
    }
    sent += n;
    return n;
}

const s3_transfer_link_t __wrap_s3_transfer_usb = {
    receive, transmit, s3_package_pin, s3_app_buffer, s3_package_stage,
};

bool s3_keys_init(void)
{
    s3_bus_init();
    installed = s3_map_app(S3_APP_LEVEL) != NULL;
    return true;
}

bool s3_button(void) { return false; }

int s3_key_typing(bool typing)
{
    (void)typing;
    static unsigned calls, state, hold, index;
    if (model.started || model.writes || model.reads)
        emit("!unexpected-sd\n");
    if (++calls < 6)
        return 0;
    if (installed) {
        static const int launch[] = {S3_KEY_RIGHT, S3_KEY_RIGHT, S3_KEY_RIGHT, S3_KEY_ENTER};
        return index < sizeof launch / sizeof *launch ? launch[index++] : 0;
    }
    const s3_transfer_view_t *v = s3_transfer();
    switch (state) {
    case 0: ++state; return S3_KEY_RIGHT;
    case 1: ++state; return S3_KEY_ENTER;
    case 2: ++state; return 'C';
    case 3: ++state; return 'U';
    case 4:
        if (v->state != LINK_CONFIRM)
            return 0;
        if (sent || strcmp(v->code, APP_CODE))
            emit("!approval\n");
        emit("@usb-confirm\n");
        ++state;
        return S3_KEY_ESC;
    case 5:
        if (v->state != LINK_ERROR || sent != sizeof declined)
            return 0;
        if (s3_map_app(S3_APP_LEVEL) || !s3_map_app(S3_APP_QR))
            emit("!declined\n");
        received = sent = 0;
        retry = true;
        emit("@usb-declined\n");
        ++state;
        return S3_KEY_ESC;
    case 6: ++state; return 'u';
    case 7:
        if (v->state != LINK_CONFIRM || ++hold < 110)
            return 0;
        if (sent || strcmp(v->code, APP_CODE))
            emit("!code\n");
        ++state;
        return S3_KEY_ENTER;
    case 8:
        if (v->state == LINK_ERROR)
            emit("!transfer\n");
        if (v->state != LINK_DONE || sent != sizeof replies)
            return 0;
        if (received != sizeof requests || !s3_map_app(S3_APP_LEVEL))
            emit("!package\n");
        emit("@usb-installed\n");
        ++state;
        return S3_KEY_ESC;
    case 9:
    case 10: ++state; return S3_KEY_ESC;
    case 11:
    case 12: ++state; return S3_KEY_RIGHT;
    case 13: ++state; return S3_KEY_ENTER;
    default: return 0;
    }
}
