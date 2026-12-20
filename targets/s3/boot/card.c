/* Exercise the real input, SD, FAT, flash and XIP paths. Only the key
 * source and the SPI wires are simulated. No write to the virtual SD. */
#include "app.h"
#include "keys.h"
#include "bus.h"
#include "catalog/xip.h"
#include "tests/card_disk.h"
#include "tests/card_model.h"
#include "uart.h"

extern uint8_t card_file[], card_end[];
extern uint8_t update_file[], update_end[];
static bool installed;
static unsigned step;

bool s3_keys_init(void)
{
    s3_bus_init();
    installed = s3_map_app(S3_APP_LEVEL) != NULL;
    disk = (card_disk_t){.bytes = update_file, .size = (uintptr_t)update_end - (uintptr_t)update_file,
                         .wide = true, .partition = true, .update = true};
    return true;
}

bool s3_button(void)
{
    return false;
}

static bool previous(void)
{
    return !model.fault && !model.selected && !s3_map_app(S3_APP_LEVEL) &&
           s3_map_app(S3_APP_QR);
}

int s3_key_typing(bool typing)
{
    (void)typing;
    if (step++ < 3)
        return 0;
    unsigned n = step - 4;
    if (installed) {
        static const int launch[] = {S3_KEY_RIGHT, S3_KEY_RIGHT, S3_KEY_RIGHT, S3_KEY_ENTER};
        if (model.started)
            emit("!unexpected-card-access\n");
        return n < sizeof launch / sizeof *launch ? launch[n] : 0;
    }
    static const int start[] = {S3_KEY_RIGHT, S3_KEY_ENTER, 'C', S3_KEY_LEFT, S3_KEY_ENTER};
    if (n < sizeof start / sizeof *start)
        return start[n];
    if (n == 5) {
        if (model.started) {
            --step;
            return 0;
        }
        update_file[disk.size - 1] ^= 1;
        return S3_KEY_ENTER;
    }
    if (n == 6) {
        if (model.started) {
            --step;
            return 0;
        }
        if (!previous())
            emit("!update-changed-apps\n");
        disk.update = false;
        disk.bytes = card_file;
        disk.size = (uintptr_t)card_end - (uintptr_t)card_file;
        model.reads = 0;
        return S3_KEY_RIGHT; /* Update -> QR. */
    }
    if (n == 7) {
        static bool selected;
        if (!selected) {
            selected = true;
            --step;
            return S3_KEY_RIGHT; /* QR -> Level. */
        }
        return S3_KEY_ENTER;
    }
    if (n == 8) {
        if (model.started) {
            /* The first file sector has arrived. Remove the card. */
            if (model.reads >= 7)
                model.disconnected = true;
            --step;
            return 0;
        }
        if (!model.disconnected || !previous())
            emit("!card-removal\n");
        emit("@previous-ok\n");
        model.disconnected = false;
        card_file[disk.size - 1] ^= 1;
        return S3_KEY_ENTER;
    }
    if (n == 9) {
        if (model.started) {
            --step;
            return 0;
        }
        if (!previous())
            emit("!card-change\n");
        emit("@previous-ok\n");
        card_file[disk.size - 1] ^= 1;
        return S3_KEY_ENTER;
    }
    return 0;
}
