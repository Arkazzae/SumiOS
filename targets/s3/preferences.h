#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The built-in QR app and the desktop each have their own dictionary. */
#define text_codes s3_text_codes
#define text_in s3_text_in
#include "text/text.h"
#undef text_in
#undef text_codes

enum { PREF_LANGUAGE, PREF_LIGHT, PREF_OFF, PREF_VOLUME,
#if defined(S3_FLASH_STORE) || defined(HOST)
       PREF_COUNT = PREF_VOLUME + 1
#else
       PREF_COUNT = PREF_VOLUME
#endif
};
typedef struct {
    char language[3];
    uint8_t brightness, off, volume, city;
} s3_preferences_t;

const s3_preferences_t *s3_preferences(void);
const char *s3_text(text_t id);
void s3_preferences_restore(void);
bool s3_preferences_apply(s3_preferences_t next);
bool s3_adjust(unsigned row, int direction);
bool s3_set_city(unsigned city);
int64_t s3_off_time(void);
uint8_t s3_brightness(void);
