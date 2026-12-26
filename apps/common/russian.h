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
/* What the key means in such a list. In Cyrillic the key of / types a dot, and with Shift a comma,
 * and the other signs are on keys that are no arrows. */
static inline os_key_t list_key_of(const os_key_t *key)
{
    os_key_t k = *key;
    if (!in_russian() || k.held & (OS_CTRL | OS_ALT | OS_OPT))
        return k;
    bool cyrillic = k.held & OS_CYRILLIC;
    switch (k.code) {
    case 0x416: case 0x436: /* Ж */
        k.code = OS_KEY_UP;
        break;
    case 0x411: case 0x431: /* Б */
        k.code = OS_KEY_LEFT;
        break;
    case 0x42e: case 0x44e: /* Ю */
        k.code = OS_KEY_DOWN;
        break;
    case ';': case ':':
        k.code = cyrillic ? k.code : OS_KEY_UP;
        break;
    case ',': case '<':
        k.code = cyrillic ? OS_KEY_RIGHT : OS_KEY_LEFT;
        break;
    case '.': case '>':
        k.code = cyrillic ? OS_KEY_RIGHT : OS_KEY_DOWN;
        break;
    case '/': case '?':
        k.code = cyrillic ? k.code : OS_KEY_RIGHT;
        break;
    }
    return k;
}
