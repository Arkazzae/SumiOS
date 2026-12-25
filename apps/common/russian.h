/* A list where typing starts something new. Its arrows are on ; , . and /, so it does not ask for
 * characters, and a first letter would always be Latin. In Russian it asks for them, so that the
 * layout counts from the first letter on, and takes these four keys as arrows itself. */
#pragma once
#include <string.h>

#include "sumios.h"

static inline bool in_russian(void)
{
    const char *language = os_language();
    return language && !strcmp(language, "ru");
}
static inline void list_typing(void)
{
    os_typing(in_russian());
}
/* What the key means in such a list. The key of / types a dot in Cyrillic, which is Down here. */
static inline os_key_t list_key_of(const os_key_t *key)
{
    os_key_t k = *key;
    if (!in_russian() || k.held & (OS_CTRL | OS_ALT | OS_OPT))
        return k;
    switch (k.code) {
    case ';': case ':': case 0x416: case 0x436: /* Ж */
        k.code = OS_KEY_UP;
        break;
    case ',': case '<': case 0x411: case 0x431: /* Б */
        k.code = OS_KEY_LEFT;
        break;
    case '.': case '>': case 0x42e: case 0x44e: /* Ю */
        k.code = OS_KEY_DOWN;
        break;
    case '/': case '?':
        k.code = OS_KEY_RIGHT;
        break;
    }
    return k;
}

/* For a list that also needs Right. A dot is Down in Latin and Right in Cyrillic, and a key does
 * not tell its layout, so the app keeps here what the last letter was. */
static inline void list_learn(bool *cyrillic, const os_key_t *key)
{
    unsigned c = key->code, low = c | 32;
    if (key->kind != OS_PRESS || key->held & (OS_CTRL | OS_ALT | OS_OPT | OS_FN))
        return;
    if (c >= 0x401 && c <= 0x451)
        *cyrillic = true;
    else if ((low >= 'a' && low <= 'z') || (!(key->held & OS_SHIFT) && (c == ';' || c == ',')))
        *cyrillic = false;
}
static inline os_key_t list_arrow_of(const os_key_t *key, bool cyrillic)
{
    os_key_t k = list_key_of(key);
    if (k.code != key->code && ((key->code == '.' && cyrillic) ||
                                (key->code == ',' && key->held & OS_SHIFT)))
        k.code = OS_KEY_RIGHT;
    return k;
}
