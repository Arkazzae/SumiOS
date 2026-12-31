/* QEMU runs the real installer with a fragmented FAT32 file and test key.
 * It starts from the small launcher's card view, or with a note on flash that
 * begins with "Settings" from Settings, Update. */
#include "keys.h"
#include "bmi270.h"
#include "desktop.h"
#include "store.h"
#include "bus.h"
#include "tests/card_disk.h"
#include "tests/card_model.h"
#include "uart.h"
#include <string.h>

/* There is no accelerometer in the installer fixture. Keep its 8 KiB
 * program out of the slot holding both the installer and the update. */
int __wrap_bmi270_step(bmi270_t *sensor, const bmi270_bus_t *bus, int16_t out[3])
{
    (void)sensor;
    (void)bus;
    (void)out;
    return BMI270_ERROR;
}

extern const uint8_t native_file[], native_end[];
static bool settings, prompted;

/* The card can finish between two input polls. Settings learns of the
 * offer when it draws, so press Enter only after that frame. */
void __real_s3_home_render(desktop_t *d);
void __wrap_s3_home_render(desktop_t *d)
{
    __real_s3_home_render(d);
    prompted = d->card == CARD_APPROVE;
}

bool s3_keys_init(void)
{
    s3_bus_init();
    disk = (card_disk_t){.bytes = native_file, .size = (uintptr_t)native_end - (uintptr_t)native_file,
                         .wide = true, .partition = true, .native = true};
    char note[S3_NOTE_MAX];
    settings = s3_load(S3_NOTE, note, sizeof note) >= 8 && !memcmp(note, "Settings", 8);
    if (settings)
        s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, (uint8_t[]){1, 1, 1, 0, 0, 0}, S3_HOME_BYTES);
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
    static const int card[] = {0, 0, 0, S3_KEY_ENTER, 'C', S3_KEY_ENTER};
    /* Open Settings → Update by name. Other rows may appear below it.
     * The second Enter reads the card. Approval still waits for the prompt. */
    static const int update[] = {
        0, 0, 0, 'u', 'p', 'd', 'a', 't', 'e', S3_KEY_ENTER, S3_KEY_ENTER,
    };
    const int *keys = settings ? update : card;
    unsigned count = settings ? sizeof update / sizeof *update : sizeof card / sizeof *card;
    if (step < count)
        return keys[step++];
    if (model.started)
        return 0;
    if (model.fault || model.selected || model.reads < disk.size / 512) {
        emit("!native-card\n");
        return 0;
    }
    if (settings && !prompted)
        return 0;
    return step++ == count ? settings ? S3_KEY_ENTER : 'I' : 0;
}
