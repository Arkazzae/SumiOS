/* Bluetooth in the running system: the radio (board.h) under the link layer
 * and the host, or Espressif's controller (vendor/ble_radio.h) under the host,
 * with memory, a clock, a random source and the store, as one task of the
 * scheduler. The runtime, the shell and the Keyboard app's calls (usb/hid.c)
 * use this.
 *
 * The switch in Settings only lends the memory, ram_ble, and reads the bonds.
 * The radio runs on demand: while the Keyboard app sends over Bluetooth or a
 * pairing window is open, and S3_BLE_LINGER after that. With the switch off
 * nothing here runs.
 *
 * The PHY has one user at a time (radio/owner.h):
 *   - Wi-Fi in use keeps it: a service holds the network, or somebody searches
 *     or joins. Wi-Fi that only lingers is sent off the air for Bluetooth.
 *   - Bluetooth in use keeps it with a live connection. While it only
 *     advertises, or only lingers, it gives way to a Wi-Fi that is wanted.
 * Whoever loses the radio while the owner waits for it says so once,
 * s3_ble_says().
 *
 * All calls are for the scheduler's stack. s3_ble_close may also come from a
 * service fiber; it then takes effect on the next turn. */
#pragma once
#include "on.h"
#ifdef S3_BLE
#include "../scheduler.h"
#include "shell/link.h"
#include "sumios/devices.h"

/* Who needs Bluetooth to be off. One bit each, as in wifi/system.h. */
enum {
    S3_BLE_FOR_ARENA = 1, /* an app that gets the memory */
    S3_BLE_FOR_SLEEP = 2, /* a sleep in which the radio loses its clock */
};

enum {
    S3_BLE_LINGER = 30000,  /* ms the radio stays on after the last user */
    S3_BLE_AGAIN = 1000,    /* ms between two looks whether Wi-Fi has let go */
    S3_BLE_GOODBYE = 300,   /* ms for the last reports and the end of the link */
    S3_BLE_BREAKS = 3,      /* restarts of a core that broke, for one user */
    S3_BLE_LOG = 80,       /* bytes for s3_ble_line */
};

#define S3_BLE_SWITCH "bluetooth-on" /* the switch in the store, absent for off */

/* What the owner has to hear. words.h has the words. */
typedef enum {
    S3_BLE_SAYS_NOTHING,
    S3_BLE_SAYS_WIFI,        /* Wi-Fi is using the radio */
    S3_BLE_SAYS_GAVE_WAY,    /* an app needed the network */
    S3_BLE_SAYS_NOT_STARTED, /* the radio did not start */
    S3_BLE_SAYS_UNSAVED,     /* a device or the switch was not kept */
    S3_BLE_SAYINGS,
} s3_ble_says_t;

/* Reads the switch. The radio stays off. */
void s3_ble_system_start(link_t *links);
void s3_ble_system_run(void *context, uint32_t now);
void s3_ble_system_arm(s3_task_t *task, uint32_t now);

/* The shell's requests: LINK_BLUETOOTH, LINK_PAIR, LINK_PAIR_STOP and
 * LINK_FORGET_DEVICE. False for any other. `links` is up to date after it. */
bool s3_ble_system_ask(const link_request_t *request);
/* True once after `links` changed: call shell_link. */
bool s3_ble_changed(void);

s3_ble_says_t s3_ble_says(void);
void s3_ble_read(void);     /* the owner has read it */

/* Right before every turn of Wi-Fi: leave the radio to it if it is wanted. */
void s3_ble_give_way(void);

/* The display went dark, or is back. In the dark only a connection that
 * somebody types over stays. */
void s3_ble_dark(bool dark);
/* Keep the display on: reports may flow, or a code is shown. */
bool s3_ble_awake(void);
/* In percent, below 0 while it is not known. */
void s3_ble_battery(int percent);

/* As s3_wifi_close and s3_wifi_open. */
bool s3_ble_close(unsigned who);
void s3_ble_open(unsigned who);

/* The Keyboard app has chosen Bluetooth, or has left it. False while the
 * switch is off. */
bool s3_ble_use(bool on);
void s3_ble_use_state(os_hid_t *out);
bool s3_ble_use_send(unsigned report, const uint8_t *bytes, size_t size);
void s3_ble_use_drop(void); /* The reports that still wait here. */

/* True once after a start of the radio that failed, with a line for the log.
 * The closed controller has a log of its own, vendor/log.h. */
bool s3_ble_line(char line[S3_BLE_LOG]);
#endif
