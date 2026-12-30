/* Time, saved values, the home screen, sound and the motion sensor. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx/text.h"

/* Text covers the Latin alphabets of Europe. For anything larger there is gfx_number. */
typedef enum {
    OS_FONT_12,      /* Weight 500. */
    OS_FONT_12_BOLD, /* 600, like the other bold ones. */
    OS_FONT_14,
    OS_FONT_14_BOLD,
    OS_FONT_15,
    OS_FONT_15_BOLD,
    OS_FONT_17_BOLD,
    OS_FONT_19_BOLD, /* 700. */
    OS_FONT_MONO_13, /* Every character is 8 px wide. */
} os_font_t;

const gfx_font_t *os_font(os_font_t font);

/* The time of day, in the time zone of the device. */
typedef struct {
    int16_t year;
    uint8_t month, day; /* From 1. */
    uint8_t weekday;    /* 0 is Monday. */
    uint8_t hour, minute, second;
    int16_t zone; /* Minutes ahead of UTC, summer time included. */
} os_time_t;

/* False while the device does not know the time yet. */
bool os_time(os_time_t *out);

/* The language of the device: two letters, such as "pl". It stays the same while an app is open. */
const char *os_language(void);

/* Cities to show the time of. A city keeps its number in every version of the system, so an app can
 * save it. The name is in the language of the device, and NULL past the last city. */
const char *os_city_name(int city);

/* Minutes ahead of UTC in the city at `utc`, in seconds since 1970, summer time included. */
int os_city_offset(int city, int64_t utc);

/* The same for the zone chosen in Settings. */
int os_zone_offset(int64_t utc);

/* The first city from `from` on whose name starts with `typed`, ignoring case and marks. The
 * English name counts too. -1 when there is none. */
int os_city_find(const char *typed, int from);

/* Small values that survive closing the app and turning the device off, such as a high score. Every
 * app has its own. Names have 1 to 15 characters, values up to 1024 bytes. Use the card for more.
 *
 * False when the value is not kept: a wrong name or size, or the store is full. Values reach flash
 * a moment later. If that fails, os_save says false from then on, and the values last until a restart.
 * Size 0 takes the value away, like os_forget. */
bool os_save(const char *name, const void *data, size_t size);

/* Takes a saved value away, so that os_load finds none. */
void os_forget(const char *name);

/* Returns the size of the saved value, 0 if there is none. Copies at most `size` bytes. */
size_t os_load(const char *name, void *data, size_t size);

/* What the app leaves on the home screen. It is only data: the system draws it and counts the time
 * while the app is closed. The system copies the texts and shows at most 47 bytes of each. */
typedef struct {
    const char *title, *line; /* Both required. */
    /* 96 x 96 pixels, a constant of the app, or NULL for a ring with the time that is left. A
     * picture elsewhere is gone when the app closes, so the ring shows instead. The native build
     * always shows none. */
    const uint16_t *picture;
    uint16_t colour;    /* RGB565, the main colour of the card. */
    int64_t start, end; /* As `now`. The card disappears at the end. 0 for both: it stays.
                         * Otherwise the end comes after the start. */
    /* Shown with a sound at the end, or NULL. Not while the app itself is open: it says so on its
     * own and takes the card away with os_card(NULL). A card left there rings when the app closes,
     * on the native build. */
    const char *alert;
} os_card_t;

/* One card per app. NULL takes it away. */
void os_card(const os_card_t *card);

/* Something to tell the owner. It shows for a moment over whatever is on the screen, with a sound,
 * and stays in Notifications until it is read. */
typedef struct {
    const char *title; /* Required. The system shows at most 47 bytes of each text. */
    const char *line;  /* Or NULL. */
    int64_t at;        /* When, in seconds since 1970 in UTC, or 0 for now. Kept while the app is
                        * closed and the device off. */
    uint16_t tag;      /* A later one with the same tag takes the place of this one. 0 for none. */
} os_notice_t;

/* False when it is not kept: no title, no clock for `at`, eight waiting already, no room to save
 * it, or the owner has muted the app. While the app itself is open, one for now only goes to the
 * list. An app that posts many gets one banner with a sound in 30 seconds. */
bool os_notify(const os_notice_t *notice);
/* Takes back those of this app with the tag, waiting or shown, or all of them with 0. */
void os_notify_cancel(uint16_t tag);

/* Plays a tone and comes back at once. A new tone replaces the last one. */
void os_tone(unsigned hz, unsigned ms);

/* Which way is down, in 1/1000 of gravity: x to the right, y down the screen, z into the screen.
 * Lying flat on a table it is 0, 0, 1000. False when the sensor does not answer, and on the native
 * build also in open() and close() and at the first call while something plays: try again later. */
typedef struct {
    int16_t x, y, z;
} os_tilt_t;

bool os_tilt(os_tilt_t *out);

uint32_t os_random(void);
