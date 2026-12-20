/* QEMU runs the real installer with a fragmented FAT32 file and test key. */
#include "keys.h"
#include "bus.h"
#include "tests/card_disk.h"
#include "tests/card_model.h"
#include "uart.h"

extern const uint8_t native_file[], native_end[];

bool s3_keys_init(void)
{
    s3_bus_init();
    disk = (card_disk_t){.bytes = native_file, .size = (uintptr_t)native_end - (uintptr_t)native_file,
                         .wide = true, .partition = true, .native = true};
    return true;
}

bool s3_button(void)
{
    return false;
}

int s3_key_typing(bool typing)
{
    (void)typing;
    static unsigned step;
    static const int keys[] = {0, 0, 0, S3_KEY_RIGHT, S3_KEY_ENTER, 'C',
                               S3_KEY_LEFT, S3_KEY_LEFT, S3_KEY_ENTER};
    if (step < sizeof keys / sizeof *keys)
        return keys[step++];
    if (model.started)
        return 0;
    if (model.fault || model.selected || model.reads < disk.size / 512) {
        emit("!native-card\n");
        return 0;
    }
    return step++ == sizeof keys / sizeof *keys ? 'I' : 0;
}
