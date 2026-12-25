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

/* The Russian ЙЦУКЕН layout on the same physical keys. The top-left key types ё
 * with Fn, as it does grave in the US layout. */
static const uint16_t ru_plain[KEY_COUNT] = {
    0x0451, 0x0031, 0x0032, 0x0033, 0x0034, 0x0035, 0x0036, 0x0037, 0x0038, 0x0039, 0x0030, 0x002d, 0x003d, 0x0000,
    0x0000, 0x0439, 0x0446, 0x0443, 0x043a, 0x0435, 0x043d, 0x0433, 0x0448, 0x0449, 0x0437, 0x0445, 0x044a, 0x005c,
    0x0000, 0x0000, 0x0444, 0x044b, 0x0432, 0x0430, 0x043f, 0x0440, 0x043e, 0x043b, 0x0434, 0x0436, 0x044d, 0x0000,
    0x0000, 0x0000, 0x0000, 0x044f, 0x0447, 0x0441, 0x043c, 0x0438, 0x0442, 0x044c, 0x0431, 0x044e, 0x002e, 0x0020,
};
static const uint16_t ru_shifted[KEY_COUNT] = {
    0x0401, 0x0021, 0x0040, 0x0023, 0x0024, 0x0025, 0x005e, 0x0026, 0x002a, 0x0028, 0x0029, 0x005f, 0x002b, 0x0000,
    0x0000, 0x0419, 0x0426, 0x0423, 0x041a, 0x0415, 0x041d, 0x0413, 0x0428, 0x0429, 0x0417, 0x0425, 0x042a, 0x007c,
    0x0000, 0x0000, 0x0424, 0x042b, 0x0412, 0x0410, 0x041f, 0x0420, 0x041e, 0x041b, 0x0414, 0x0416, 0x042d, 0x0000,
    0x0000, 0x0000, 0x0000, 0x042f, 0x0427, 0x0421, 0x041c, 0x0418, 0x0422, 0x042c, 0x0411, 0x042e, 0x002c, 0x0020,
};

/* With Alt, the letters of the Polish programmer's layout: 9 + 18 bytes. Capitals are one code
 * lower, except Ó. */
static const char accented[] = "acelnosxz";
static const uint16_t accents[9] = {0x105, 0x107, 0x119, 0x142, 0x144, 0xf3, 0x15b, 0x17a, 0x17c};

enum {
    ESC_KEY = 0,
    BACKSPACE_KEY = 13,
    TAB_KEY = 14,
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
    SPACE_KEY = 55,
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

static uint16_t meaning(const keymap_t *m, unsigned key)
{
    bool fn = m->held & OS_FN, shift = m->held & OS_SHIFT;
    bool ru = m->layout == KEYMAP_RU;
    uint16_t c = ru ? (shift ? ru_shifted[key] : ru_plain[key])
                    : (uint8_t)(shift ? shifted[key] : plain[key]);
    switch (key) {
    case ESC_KEY:
        return fn ? c : OS_KEY_ESC;
    case BACKSPACE_KEY:
        return fn ? OS_KEY_DELETE : OS_KEY_BACKSPACE;
    case TAB_KEY:
        return OS_KEY_TAB;
    case ENTER_KEY:
        return OS_KEY_ENTER;
    }
    if (arrow(key) && (fn || !m->typing))
        return arrow(key);
    if (ru) {
        bool lower = (c >= 0x430 && c <= 0x44f) || c == 0x451;
        bool upper = (c >= 0x410 && c <= 0x42f) || c == 0x401;
        if (m->caps && lower)
            c = c == 0x451 ? 0x401 : (uint16_t)(c - 0x20);
        else if (m->caps && upper)
            c = c == 0x401 ? 0x451 : (uint16_t)(c + 0x20);
        return c;
    }
    if (c >= 'a' && c <= 'z' && m->caps)
        c = shifted[key];
    else if (c >= 'A' && c <= 'Z' && m->caps)
        c = plain[key];
    const char *accent = m->held & OS_ALT && plain[key] ? strchr(accented, plain[key]) : NULL;
    if (!accent)
        return c;
    uint16_t small = accents[accent - accented];
    return c >= 'a' ? small : small == 0xf3 ? 0xd3 : (uint16_t)(small - 1);
}

bool keymap_event(keymap_t *m, key_event_t e, int64_t now, os_key_t *out)
{
    unsigned key = e.key, bit = modifier(key);
    if (key >= KEY_COUNT)
        return false;
    if (bit) {
        if (!e.down && m->chord)
            m->caps = !m->caps;
        m->held = (uint8_t)(e.down ? m->held | bit : m->held & ~bit);
        m->chord = e.down && m->held == (OS_FN | OS_SHIFT);
        return false;
    }
    if (e.down && key == SPACE_KEY && (m->held & OS_FN)) {
        m->layout = m->layout == KEYMAP_RU ? KEYMAP_US : KEYMAP_RU;
        m->codes[key] = 0;
        return false;
    }
    m->chord = false;
    uint16_t code = e.down ? meaning(m, key) : m->codes[key];
    m->codes[key] = e.down ? code : 0;
    if (!code)
        return false;
    if (e.down) {
        m->repeating = (uint8_t)(key + 1);
        m->repeat_at = now + DELAY_US;
    } else if (m->repeating == key + 1) {
        m->repeating = 0;
    }
    *out = (os_key_t){code, m->held, e.down ? OS_PRESS : OS_RELEASE};
    return true;
}

void keymap_set_layout(keymap_t *m, uint8_t layout)
{
    m->layout = layout == KEYMAP_RU ? KEYMAP_RU : KEYMAP_US;
}

bool keymap_repeat(keymap_t *m, int64_t now, os_key_t *out)
{
    if (!m->repeating || now < m->repeat_at)
        return false;
    m->repeat_at += INTERVAL_US;
    if (m->repeat_at <= now)
        m->repeat_at = now + INTERVAL_US;
    *out = (os_key_t){m->codes[m->repeating - 1], m->held, OS_REPEAT};
    return true;
}

int64_t keymap_next(const keymap_t *m)
{
    return m->repeating ? m->repeat_at : INT64_MAX;
}
