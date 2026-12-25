#include "layout.h"

#include <string.h>

static uint8_t kept[8]; /* A bit for each place before the fields that was left in Cyrillic. */
static uint8_t at;

bool s3_layout_second(const char *language)
{
    return !strcmp(language, "ru");
}

/* Any odd number would do. With this one no two of the first 32 apps meet. */
enum { FACTOR = 36815 };

unsigned s3_layout_app(const char *id)
{
    /* It opens with a password that shows as dots, so it begins as a field. */
    if (!strcmp(id, "passwords"))
        return S3_PLACE_VAULT;
    unsigned h = 0;
    while (*id)
        h = h * FACTOR + (uint8_t)*id++;
    return S3_PLACE_APPS + h % (S3_PLACE_FIELDS - S3_PLACE_APPS);
}

void s3_layout_place(keymap_t *keys, unsigned place)
{
    if (place == at)
        return;
    at = (uint8_t)place;
    keys->second = place != S3_PLACE_NONE;
    keys->cyrillic = keys->second && place < S3_PLACE_FIELDS && kept[(place - 1) / 8] >> (place - 1) % 8 & 1;
}

void s3_layout_keep(const keymap_t *keys)
{
    unsigned bit = at - 1u;
    if (at == S3_PLACE_NONE || at >= S3_PLACE_FIELDS)
        return;
    kept[bit / 8] = (uint8_t)((kept[bit / 8] & ~(1u << bit % 8)) | (unsigned)keys->cyrillic << bit % 8);
}
