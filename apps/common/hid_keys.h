/* Which key of a computer's keyboard types a character: HID usage codes, with the physical US
 * layout. */
#pragma once
#include "ui.h"

/* The key, or 0 when there is none. `shift` becomes true when the character needs it. */
static inline int hid_usage(int c, bool *shift)
{
    if (c >= 'A' && c <= 'Z') {
        *shift = true;
        c = lower(c);
    }
    if (c >= 'a' && c <= 'z')
        return 4 + c - 'a';
    if (c >= OS_KEY_UP && c <= OS_KEY_RIGHT)
        return (int[]){82, 81, 80, 79}[c - OS_KEY_UP];
    if (c == OS_KEY_ENTER)
        return 40;
    if (c == OS_KEY_ESC)
        return 41;
    if (c == OS_KEY_BACKSPACE)
        return 42;
    if (c == OS_KEY_TAB)
        return 43;
    if (c == OS_KEY_DELETE)
        return 76;
    if (c == ' ')
        return 44;
    static const char normal[] = "1234567890-=[]\\;'`,./";
    static const char upper[] = "!@#$%^&*()_+{}|:\"~<>?";

    if (c < 1 || c >= 127)
        return 0;
    const char *at = strchr(normal, c);
    int index;
    if (at)
        index = (int)(at - normal);
    else {
        at = strchr(upper, c);
        if (!at)
            return 0;
        index = (int)(at - upper);
        *shift = true;
    }
    return index < 10 ? 30 + index : index < 15 ? 45 + index - 10 : 51 + index - 15;
}

/* Polish layouts have ą on right Alt and a. Gives the letter without its mark and sets `alt`, and any
 * other character as it is. */
static inline int hid_plain(int c, bool *alt)
{
    static const char *const accented = "ąćęłńóśźżĄĆĘŁŃÓŚŹŻ";
    const char *at = accented, *end = at + strlen(at);
    for (int i = 0; c >= 128 && at < end; i++)
        if (gfx_utf8(&at, end) == (uint32_t)c) {
            *alt = true;
            return "acelnosxzACELNOSXZ"[i];
        }
    return c;
}
