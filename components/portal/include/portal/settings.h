#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PS_VERSION, PS_LANGUAGE, PS_BRIGHTNESS, PS_VOLUME, PS_SCREEN_OFF, PS_CITY, PS_FACE,
    PS_ICON_STYLE, PS_CLOCK_24, PS_AUTOMATIC, PS_ALWAYS_ON, PS_BLUETOOTH, PS_WIFI, PS_COUNT
};

/* The languages of the device, in an order that never changes. */
enum { PORTAL_LANGUAGES = 6 }; /* Up to 16 fit in the edition of http.c. */
extern const char portal_languages[PORTAL_LANGUAGES][3];
int portal_language(const char *code); /* -1 for one that is not there. */

/* A patch has a bit per supplied field. In a snapshot all fields are filled.
 * Language is a place in portal_languages. Wi-Fi is read-only. A device
 * without some of them sets their bits in `lacks`, and the browser gets and
 * shows only the others. */
typedef struct {
    uint32_t fields, value[PS_COUNT], lacks;
    const char *vpn; /* NULL on a device without one. */
    bool accounts;   /* It lists the accounts of apps at /api/apps?accounts=1. */
    bool networks;   /* It has Wi-Fi, and /api/networks. */
} portal_settings_t;

bool portal_read_settings(const void *body, size_t size, portal_settings_t *patch);
size_t portal_settings_json(void *out, size_t size, const portal_settings_t *settings,
                            const char *(*city_name)(const char *, int));
