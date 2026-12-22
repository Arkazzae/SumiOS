#include "keys.h"
#include "bus.h"
#include "../../components/board/src/key.h"

enum {
    ADDRESS = 0x34,
    CFG = 0x01,
    INT_STAT = 0x02,
    KEY_EVENT_A = 0x04,
    KP_GPIO_1 = 0x1d,
    KP_GPIO_2 = 0x1e,
};

static bool lost; /* The last read of the FIFO failed. */

static bool put(uint8_t reg, uint8_t value)
{
    return s3_bus_write(ADDRESS, reg, &value, 1);
}

static int get(uint8_t reg)
{
    uint8_t value;
    return s3_bus_read(ADDRESS, reg, &value, 1) ? value : -1;
}

bool s3_keys_init(void)
{
    s3_bus_init();
    if (!put(KP_GPIO_1, 0x7f) || !put(KP_GPIO_2, 0xff) || !put(CFG, 0x11) ||
        get(KP_GPIO_1) != 0x7f || get(KP_GPIO_2) != 0xff || get(CFG) != 0x11)
        return false;

    for (unsigned i = 0; i < S3_KEYS_MOST; i++) {
        int event = get(KEY_EVENT_A);
        if (event < 0)
            return false;
        if (!event)
            break;
    }
    return put(INT_STAT, 0x1f);
}

bool s3_key_event(keymap_t *map, int64_t now, os_key_t *out)
{
    if (!s3_bus_key_pending())
        return keymap_repeat(map, now, out);
    int code = get(KEY_EVENT_A);
    lost = code < 0;
    if (lost) {
        /* Do not repeat a stuck key after a disconnect. */
        map->repeating = 0;
        map->held = 0;
        map->chord = false;
        return false;
    }
    if (!code)
        put(INT_STAT, 0x1f);
    key_event_t raw;
    return key_decode((uint8_t)code, &raw) && keymap_event(map, raw, now, out);
}

bool s3_keys_waiting(void)
{
    return !lost && s3_bus_key_pending();
}

bool s3_button(void)
{
    return s3_bus_button();
}
