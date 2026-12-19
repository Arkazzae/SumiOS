#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PS_VERSION, PS_LANGUAGE, PS_BRIGHTNESS, PS_VOLUME, PS_SCREEN_OFF, PS_CITY, PS_FACE,
    PS_ICON_STYLE, PS_CLOCK_24, PS_AUTOMATIC, PS_ALWAYS_ON, PS_BLUETOOTH, PS_WIFI, PS_COUNT
};

/* A patch has a bit per supplied field. In a snapshot all fields are filled.
 * Language is 0 for English and 1 for Polish. Wi-Fi is read-only. */
typedef struct {
    uint32_t fields, value[PS_COUNT];
    const char *vpn;
} portal_settings_t;

typedef enum { PS_OK, PS_INVALID, PS_BUSY, PS_CONFLICT } portal_result_t;

bool portal_read_settings(const void *body, size_t size, portal_settings_t *patch);
size_t portal_settings_json(void *out, size_t size, const portal_settings_t *settings,
                            const char *(*city_name)(const char *, int));
