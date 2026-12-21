/* Exercise the real input, SD, FAT and update checks. Only the key source
 * and the SPI wires are simulated. No write to the virtual SD. The apps on
 * a card have a test of their own, tests/device/card_apps. */
#include "app.h"
#include "card/apps.h"
#include "keys.h"
#include "bus.h"
#include "tests/card_disk.h"
#include "tests/card_model.h"
#include "uart.h"

extern uint8_t update_file[], update_end[];
static unsigned step;
static int apps;

bool s3_keys_init(void)
{
    s3_bus_init();
    disk = (card_disk_t){.bytes = update_file, .size = (uintptr_t)update_end - (uintptr_t)update_file,
                         .wide = true, .partition = true, .update = true};
    return true;
}

bool s3_button(void)
{
    return false;
}

int s3_key_typing(bool typing)
{
    (void)typing;
    if (step++ < 3)
        return 0;
    unsigned n = step - 4;
    /* From System to its card screen, then left to the release's update. */
    static const int start[] = {S3_KEY_ENTER, 'C', S3_KEY_LEFT, S3_KEY_ENTER};
    enum { STARTED = sizeof start / sizeof *start };
    if (!n)
        apps = s3_apps_count();
    if (n < STARTED)
        return start[n];
    if (n > STARTED + 4)
        return 0;
    if (n < STARTED + 3 && model.started) {
        /* While the last pass reads, remove the card. */
        if (n == STARTED + 2 && model.reads >= 7)
            model.disconnected = true;
        --step;
        return 0;
    }
    switch (n - STARTED) {
    case 0: /* It was good. The same file with one bit changed is not. */
        update_file[disk.size - 1] ^= 1;
        return S3_KEY_ENTER;
    case 1:
        update_file[disk.size - 1] ^= 1;
        model.reads = 0;
        return S3_KEY_ENTER;
    case 2:
        if (!model.disconnected)
            emit("!card-removal\n");
        return S3_KEY_ESC;
    case 3:
        return S3_KEY_ESC;
    default:
        emit(!model.fault && !model.selected && apps > 0 && s3_apps_count() == apps ?
             "@card-ok\n" : "!card-changed-apps\n");
        return 0;
    }
}
