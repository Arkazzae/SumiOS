/* What the radio task shares with the parts it runs. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "machine.h"

/* Bytes a radio takes when it starts, from docs/hardware.md section 10 with room for a connection,
 * and what has to stay free for everything else. A radio starts only if both fit. */
enum {
    NEED_WIFI = 40 * 1024,
    NEED_TLS = 48 * 1024,
    NEED_BT = 56 * 1024,
    NEED_RESERVE = 16 * 1024,
};

/* Requests for Bluetooth travel through the same queue as those for Wi-Fi, above them. */
enum { BT_HOLD = 64, BT_RELEASE, BT_ALLOW, BT_PAIR, BT_STOP_PAIRING, BT_FORGET };

extern const char RADIO_PARTITION[];

bool radio_room(size_t need);
void radio_post(const radio_event_t *e);
void radio_lock(void);
void radio_unlock(void);
void radio_changed(void); /* Tells whoever shows the facts. */

/* Bluetooth, in the radio task. */
void bt_begin(bool allowed, bool keep);
void bt_handle(const radio_event_t *e);
