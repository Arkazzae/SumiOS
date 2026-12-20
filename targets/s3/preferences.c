#include "preferences.h"
#include "store.h"
#include "shell/cities.h"
#include <string.h>

#define text_codes s3_text_codes
#define text_in s3_text_in
#include "text/text.c"
#undef text_in
#undef text_codes

/* A package ID cannot contain '!'. A saved language is independent of
 * the order of the dictionaries in the next build. */
static const char system_id[] = S3_SYSTEM_ID, key[] = S3_DISPLAY_KEY;
static s3_preferences_t current = {"en", 7, 1, 5, 0};
_Static_assert(sizeof current == S3_DISPLAY_BYTES, "display settings on flash");

const s3_preferences_t *s3_preferences(void)
{
    return &current;
}

const char *s3_text(text_t id)
{
    return s3_text_in(current.language, id);
}

static int language_index(const char code[3])
{
    for (int i = 0; i < TEXT_LANGUAGES; ++i)
        if (!memcmp(code, s3_text_codes[i], 3))
            return i;
    return -1;
}

void s3_preferences_restore(void)
{
    current = (s3_preferences_t){"en", 7, 1, 5, 0};
    /* Five-byte records predate volume, six-byte records predate city. */
    s3_preferences_t p = current;
    size_t size = s3_app_load(system_id, key, &p, sizeof p);
    if (size < 5 || size > sizeof p)
        return;
    if (language_index(p.language) >= 0)
        memcpy(current.language, p.language, 3);
    if (p.brightness >= 1 && p.brightness <= 10)
        current.brightness = p.brightness;
    if (p.off <= 4)
        current.off = p.off;
    if (p.volume <= 10)
        current.volume = p.volume;
    if (p.city < CITY_COUNT)
        current.city = p.city;
}

bool s3_preferences_apply(s3_preferences_t next)
{
    if (language_index(next.language) < 0 || !next.brightness || next.brightness > 10 ||
        next.off > 4 || next.volume > 10 || next.city >= CITY_COUNT ||
        !s3_app_save(system_id, key, &next, sizeof next))
        return false;
    current = next;
    return true;
}

bool s3_set_city(unsigned city)
{
    if (city >= CITY_COUNT)
        return false;
    if (current.city == city)
        return true;
    s3_preferences_t next = current;
    next.city = city;
    return s3_preferences_apply(next);
}

bool s3_adjust(unsigned row, int direction)
{
    if (row >= PREF_COUNT || (direction != 1 && direction != -1))
        return false;
    s3_preferences_t next = current;
    if (row == PREF_LANGUAGE) {
        int i = (language_index(next.language) + TEXT_LANGUAGES + direction) % TEXT_LANGUAGES;
        memcpy(next.language, s3_text_codes[i], 3);
    } else if (row == PREF_LIGHT) {
        next.brightness += direction;
        if (next.brightness < 1 || next.brightness > 10)
            return true;
    } else if (row == PREF_OFF) {
        next.off = (next.off + direction + 5) % 5;
    } else if (row == PREF_VOLUME) {
        if ((direction < 0 && !next.volume) || (direction > 0 && next.volume == 10))
            return true;
        next.volume += direction;
    } else {
        return false;
    }
    return s3_preferences_apply(next);
}

/* Match the release shell's brightness and screen-off intervals. */
int64_t s3_off_time(void)
{
    static const uint16_t seconds[] = {30, 60, 120, 300};
    return current.off < 4 ? seconds[current.off] * 1000000LL : INT64_MAX;
}

uint8_t s3_brightness(void)
{
    return (current.brightness * 255 + 5) / 10;
}
