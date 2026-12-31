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
    OVERFLOW = 8,             /* Of INT_STAT. */
    ESC_PRESSED = 128 + 1, ENTER_PRESSED = 128 + 67, /* Events of KEY_EVENT_A. */
};

static bool lost; /* The last read of the FIFO failed. */
static uint16_t boot_key;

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
    lost = false;
    boot_key = 0;
    s3_bus_init();
    if (!put(KP_GPIO_1, 0x7f) || !put(KP_GPIO_2, 0xff) || !put(CFG, 0x11) ||
        get(KP_GPIO_1) != 0x7f || get(KP_GPIO_2) != 0xff || get(CFG) != 0x11)
        return false;

    /* A reset may have left old events behind. Count only the last press
     * in a queue with room for its release. */
    int last = 0;
    unsigned i = 0;
    for (; i < S3_KEYS_MOST; i++) {
        int event = get(KEY_EVENT_A);
        if (event < 0)
            return false;
        if (!event)
            break;
        last = event;
    }
    if ((last == ESC_PRESSED || last == ENTER_PRESSED) && i < S3_KEYS_MOST && !(get(INT_STAT) & OVERFLOW))
        boot_key = last == ESC_PRESSED ? S3_KEY_ESC : S3_KEY_ENTER;
    return put(INT_STAT, 0x1f);
}

uint16_t s3_keys_boot(void)
{
    return boot_key;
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
        map->chord = 0;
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

bool s3_keys_lost(void)
{
    return lost;
}
