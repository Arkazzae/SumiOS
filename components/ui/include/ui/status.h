/* The status bar along the top edge. */
#pragma once

#include "gfx/surface.h"

/* There is no charging sign: the charger's status pins are not connected (docs/hardware.md). */
typedef struct {
    const char *left; /* The time or the date, or NULL. */
    uint8_t wifi;     /* 0 for no icon, 1 to 3 bars. */
    uint8_t battery;  /* Percent, UINT8_MAX until the first reading. */
    bool bell;        /* Something in Notifications is unread. */
    bool locked;      /* A small closed lock beside the battery. */
    bool portal;      /* The web portal runs over Wi-Fi: a sign beside its icon. */
} ui_status_t;

/* Pixels for a text that starts at x = 12, up to the first icon. */
int ui_status_room(const ui_status_t *status);

void ui_status(gfx_surface_t *s, const ui_status_t *status);
void ui_status_light(gfx_surface_t *s, const ui_status_t *status);
