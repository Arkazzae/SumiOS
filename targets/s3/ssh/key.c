/* The names of keys. See key.h. */
#include "key.h"
#include <string.h>

static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/* The first digit has the last two bits of the type, which are clear. */
void ssh_key_tail(const uint8_t key[32], char tail[SSH_KEY_TAIL + 1])
{
    unsigned bits = 0, count = 2;
    for (unsigned i = 0, n = 0; n < SSH_KEY_TAIL;) {
        if (count < 6) {
            bits = bits << 8 | key[i++];
            count += 8;
        }
        while (count >= 6) {
            count -= 6;
            tail[n++] = digits[(bits >> count) & 63];
        }
    }
    tail[SSH_KEY_TAIL] = 0;
}

unsigned ssh_key_named(const char *name, uint8_t key[32])
{
    unsigned slot = 0, bits = 0, count = 0, at = 0;
    if (*name < '1' || *name > '9')
        return 0;
    while (*name >= '0' && *name <= '9' && slot <= SSH_KEY_SLOTS)
        slot = slot * 10 + (unsigned)(*name++ - '0');
    if (slot > SSH_KEY_SLOTS || *name++ != ' ')
        return 0;
    for (unsigned i = 0; i < SSH_KEY_TAIL; ++i) {
        const char *digit = *name ? strchr(digits, *name++) : NULL;
        if (!digit)
            return 0;
        bits = bits << 6 | (unsigned)(digit - digits);
        count += 6;
        if (!i) {
            if (bits >> 4)
                return 0;
            count = 4;
        }
        if (count >= 8) {
            count -= 8;
            key[at++] = (uint8_t)(bits >> count);
        }
    }
    return !*name || *name == '\n' || *name == '\r' ? slot : 0;
}
