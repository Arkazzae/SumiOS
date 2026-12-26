#include "system/keymap.h"

#include <string.h>

#define DELAY_US    350000
#define INTERVAL_US 90000

/* The characters on each key, by position, without and with Shift: 2 x 57 bytes. A zero is a key
 * that types nothing. */
static const char plain[KEY_COUNT + 1] = "`1234567890-=\0"
                                         "\0qwertyuiop[]\\"
                                         "\0\0asdfghjkl;'\0"
                                         "\0\0\0zxcvbnm,./ ";
static const char shifted[KEY_COUNT + 1] = "~!@#$%^&*()_+\0"
                                           "\0QWERTYUIOP{}|"
                                           "\0\0ASDFGHJKL:\"\0"
                                           "\0\0\0ZXCVBNM<>? ";

/* With Alt, the letters of the Polish programmer's layout: 9 + 18 bytes. Capitals are one code
 * lower, except Ó. */
static const char accented[] = "acelnosxz";
static const uint16_t accents[9] = {0x105, 0x107, 0x119, 0x142, 0x144, 0xf3, 0x15b, 0x17a, 0x17c};

/* The Russian letters, small, by position: 57 bytes, each the distance from U+0400. ё is on the
 * top left key, together with Fn. */
static const char cyrillic[KEY_COUNT + 1] = "\x51\0\0\0\0\0\0\0\0\0\0\0\0\0"
                                            "\0" "9FC:5=3HI7EJ" "\0"
                                            "\0\0" "DK20?@>;46M" "\0"
                                            "\0\0\0" "OGA<8BL1N" "\0\0";
/* What Shift types over 2 to 7. The zero is №. */
static const char signs[] = "\"\0;%:?";

enum {
    ESC_KEY = 0,
    TWO_KEY = 2,
    SEVEN_KEY = 7,
    BACKSPACE_KEY = 13,
    TAB_KEY = 14,
    BACKSLASH_KEY = 27,
    FN_KEY = 28,
    SHIFT_KEY = 29,
    UP_KEY = 39,
    ENTER_KEY = 41,
    CTRL_KEY = 42,
    OPT_KEY = 43,
    ALT_KEY = 44,
    LEFT_KEY = 52,
    DOWN_KEY = 53,
    RIGHT_KEY = 54,
};

static unsigned modifier(unsigned key)
{
    switch (key) {
    case FN_KEY:
        return OS_FN;
    case SHIFT_KEY:
        return OS_SHIFT;
    case CTRL_KEY:
        return OS_CTRL;
    case OPT_KEY:
        return OS_OPT;
    case ALT_KEY:
        return OS_ALT;
    }
    return 0;
}

static uint16_t arrow(unsigned key)
{
    switch (key) {
    case UP_KEY:
        return OS_KEY_UP;
    case LEFT_KEY:
        return OS_KEY_LEFT;
    case DOWN_KEY:
        return OS_KEY_DOWN;
    case RIGHT_KEY:
        return OS_KEY_RIGHT;
    }
    return 0;
}

/* What a key types in Cyrillic, or 0 where that is the same as in Latin. */
static uint16_t russian(unsigned key, bool shift, bool caps)
{
    unsigned small = (unsigned char)cyrillic[key];
    if (small)
        return (uint16_t)(0x400 + small - (shift == caps ? 0 : small == 0x51 ? 0x50 : 0x20));
    if (key == RIGHT_KEY)
        return shift ? ',' : '.';
    if (!shift)
        return 0;
    if (key == BACKSLASH_KEY)
        return '/';
    if (key < TWO_KEY || key > SEVEN_KEY)
        return 0;
    char c = signs[key - TWO_KEY];
    return c ? (uint16_t)c : 0x2116;
}

static uint16_t meaning(const keymap_t *m, unsigned key, bool *in_russian)
{
    bool fn = m->held & OS_FN, shift = m->held & OS_SHIFT;
    /* Shortcuts are Latin. Fn is one for every key but ё. */
    bool second = m->cyrillic && !(m->held & (OS_CTRL | OS_OPT | OS_ALT)) && (!fn || key == ESC_KEY);
    char c = shift ? shifted[key] : plain[key];
    uint16_t other = second ? russian(key, shift, m->caps) : 0;
    switch (key) {
    case ESC_KEY:
        *in_russian = fn && other;
        return !fn ? OS_KEY_ESC : other ? other : (uint16_t)c;
    case BACKSPACE_KEY:
        return fn ? OS_KEY_DELETE : OS_KEY_BACKSPACE;
    case TAB_KEY:
        return OS_KEY_TAB;
    case ENTER_KEY:
        return OS_KEY_ENTER;
    }
    if (arrow(key) && (fn || !m->typing))
        return arrow(key);
    *in_russian = other;
    if (other)
        return other;
    if (c >= 'a' && c <= 'z' && m->caps)
        c = shifted[key];
    else if (c >= 'A' && c <= 'Z' && m->caps)
        c = plain[key];
    const char *accent = m->held & OS_ALT && plain[key] ? strchr(accented, plain[key]) : NULL;
    if (!accent)
        return (uint16_t)c;
    uint16_t small = accents[accent - accented];
    return c >= 'a' ? small : small == 0xf3 ? 0xd3 : (uint16_t)(small - 1);
}

static os_key_t key_of(const keymap_t *m, unsigned key, uint16_t code, os_key_kind_t kind)
{
    return (os_key_t){code, (uint8_t)(m->held | (m->others >> key & 1 ? OS_CYRILLIC : 0)), kind};
}

bool keymap_event(keymap_t *m, key_event_t e, int64_t now, os_key_t *out)
{
    unsigned key = e.key, bit = modifier(key);
    if (key >= KEY_COUNT)
        return false;
    if (bit) {
        if (!e.down && m->chord == (OS_FN | OS_SHIFT))
            m->caps = !m->caps;
        else if (!e.down && m->chord && m->second)
            m->cyrillic = !m->cyrillic;
        m->held = (uint8_t)(e.down ? m->held | bit : m->held & ~bit);
        bool chord = m->held == (OS_FN | OS_SHIFT) || m->held == (OS_ALT | OS_SHIFT);
        m->chord = e.down && chord ? m->held : 0;
        return false;
    }
    m->chord = 0;
    bool other = false;
    uint16_t code = e.down ? meaning(m, key, &other) : m->codes[key];
    m->codes[key] = e.down ? code : 0;
    if (e.down)
        m->others = (m->others & ~(1ull << key)) | (uint64_t)other << key;
    if (!code)
        return false;
    if (e.down) {
        m->repeating = (uint8_t)(key + 1);
        m->repeat_at = now + DELAY_US;
    } else if (m->repeating == key + 1) {
        m->repeating = 0;
    }
    *out = key_of(m, key, code, e.down ? OS_PRESS : OS_RELEASE);
    return true;
}

bool keymap_repeat(keymap_t *m, int64_t now, os_key_t *out)
{
    if (!m->repeating || now < m->repeat_at)
        return false;
    m->repeat_at += INTERVAL_US;
    if (m->repeat_at <= now)
        m->repeat_at = now + INTERVAL_US;
    unsigned key = m->repeating - 1u;
    *out = key_of(m, key, m->codes[key], OS_REPEAT);
    return true;
}

int64_t keymap_next(const keymap_t *m)
{
    return m->repeating ? m->repeat_at : INT64_MAX;
}
