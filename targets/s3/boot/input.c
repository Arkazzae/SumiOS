/* Scripted QEMU inputs are discrete presses. The real TCA8418 event
 * driver, including releases and auto-repeat, has a GPIO-level host test. */
#include "keys.h"

extern int s3_key_typing(bool typing);

bool s3_key_event(keymap_t *map, int64_t now, os_key_t *out)
{
    (void)now;
    int code = s3_key_typing(map->typing);
    if (!code)
        return false;
    *out = (os_key_t){.code = (uint16_t)code, .kind = OS_PRESS};
    return true;
}
