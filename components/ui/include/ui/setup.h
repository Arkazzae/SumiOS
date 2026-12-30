/* The screens of the first start that settings shares: a line to type, the date and time, the keys
 * and a pairing code. Each has a title in the place of a list's. */
#pragma once

#include "gfx/path.h"
#include "ui/status.h"
#include "ui/theme.h"

/* A password or a name being typed, and what happens next in two lines below it. */
typedef struct {
    ui_status_t status;
    const char *title;
    const gfx_icon_t *icon; /* NULL for no field at all, such as for an open network. */
    const char *text;
    size_t cursor;    /* In bytes. The text scrolls to keep it in the field. */
    const char *hint; /* Instead of an empty text. */
    const char *line; /* Or NULL. */
    const char *note; /* A quieter line under it, or NULL. */
    bool alert;       /* The line is white, such as for a wrong password. */
} ui_field_t;

void ui_field(gfx_surface_t *s, const ui_field_t *field);

/* Hours and minutes, and the date under them. */
typedef struct {
    ui_status_t status;
    const char *title;
    uint8_t hour, minute, day, month; /* The month from 1. */
    int16_t year;
    const char *const *months; /* The twelve names that follow a day. */
    int selected;              /* 0 hours, 1 minutes, 2 day, 3 month, 4 year. */
} ui_clock_t;

void ui_clock(gfx_surface_t *s, const ui_clock_t *clock);

/* Three keys and what they do, or four closer together, above a button. */
typedef struct {
    ui_status_t status;
    const char *title;
    const char *keys[4], *meanings[4]; /* The fourth may be NULL. */
    const char *button;
} ui_keys_t;

void ui_keys(gfx_surface_t *s, const ui_keys_t *keys);

/* A code to type on another device, in large digits. */
typedef struct {
    ui_status_t status;
    const char *title;
    const char *code; /* Digits and spaces, or NULL while there is none yet. */
    const char *line, *note;
    bool alert; /* The line is white, as when pairing cannot start. */
} ui_code_t;

void ui_code(gfx_surface_t *s, const ui_code_t *code);

/* The smallest QR code, version 1 with error correction L, for up to 25 digits, capital letters and
 * the signs of an address. */
enum { UI_QR = 21, UI_QR_TEXT = 25 };

/* A row in each word, its left end in bit 0. False when the text has another character or is too
 * long. */
bool ui_qr(uint32_t rows[UI_QR], const char *text);

/* Where to open the web portal: a smaller code, up to two addresses under it and a note. */
typedef struct {
    ui_status_t status;
    const char *title;
    const char *code;          /* Digits and spaces, or NULL while there is none. */
    const char *addresses[2];  /* Such as http://sumi.local and http://192.168.1.23, or NULL. */
    const char *link;          /* Beside them as a QR code, for ui_qr, or NULL. */
    const char *note;          /* A quieter line at the bottom, or NULL. 118 px beside a QR code. */
    const char *line;          /* Instead of the code and the addresses, such as a reason. */
    bool alert;                /* The line is white. */
} ui_portal_t;

void ui_portal(gfx_surface_t *s, const ui_portal_t *portal);
