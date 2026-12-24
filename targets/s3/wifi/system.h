/* Wi-Fi in the running system: the radio (radio.h) under the manager
 * (manager.h), with memory, a clock, a random source and the chip's own
 * address, as one task of the scheduler. The runtime and the shell call
 * this. Services go on using wifi_hold and wifi_facts (svc/system.c).
 *
 * The memory is a buffer of its own, not the app page. So an app, the card
 * and the Portal do not touch Wi-Fi. It belongs to the radio while the
 * Wi-Fi switch is on and nobody has closed it. Closing works at once from
 * any state, also in the middle of a start.
 *
 * Without S3_WIFI_SHOWN nobody can see or change the Wi-Fi switch. Then the
 * radio stays off whatever the store says, and the stored switches and
 * networks stay as they are.
 *
 * All calls are for the scheduler's stack. s3_wifi_close may also come from
 * a service fiber; it then takes effect on the next turn. */
#pragma once
#include "manager.h"
#include "radio.h"

/* Who needs Wi-Fi to be off. One bit each, so they do not undo each other. */
enum {
    S3_WIFI_FOR_ARENA = 1, /* an app that gets the memory of the radio */
    S3_WIFI_FOR_SLEEP = 2, /* a sleep in which the radio loses its clock */
};

#if S3_VENDOR_ON
enum { S3_WIFI_LINE = 64 }; /* one packet of the USB port, and its end */
#else
enum { S3_WIFI_LINE = 80 }; /* bytes for s3_wifi_line */
#endif

/* Read the switches and the known networks. The radio stays off. `port` is
 * NULL for the chip itself. Of a model's port the hooks for registers,
 * cycles and addresses are used. */
void s3_wifi_system_start(const s3_radio_port_t *port, link_t *links, uint32_t now);

/* One turn, as s3_task_t wants it, and its arming after every pass. */
void s3_wifi_system_run(void *context, uint32_t now);
void s3_wifi_system_arm(s3_task_t *task, uint32_t now);

#if S3_VENDOR_BLE
/* The part of the memory that a closed driver has, lent to Bluetooth's
 * controller while Bluetooth owns the PHY (radio/owner.h). NULL at any other
 * time. The controller leaves it empty, before the PHY goes back. */
uint8_t *s3_wifi_driver_memory(size_t *size);
#endif

/* Forward every request of the shell. False for one that is not about
 * Wi-Fi, on a fiber, and while the rows are hidden. The password is wiped
 * in any case. */
bool s3_wifi_system_ask(link_request_t *request);
/* The shell's switch for the automatic clock, after any change of settings. */
void s3_wifi_system_clock(bool automatic);

/* The display went dark, or is back. In the dark the radio stays on only
 * for a service that holds it, or to finish joining. */
void s3_wifi_dark(bool dark);

/* Turn the radio off and give its memory away until s3_wifi_open. True
 * when that is done: the radio is off, the memory is zero and free. False
 * on a fiber, and for the 0.6 seconds that the closed driver has to say
 * goodbye: ask again after a turn. */
bool s3_wifi_close(unsigned who);
void s3_wifi_open(unsigned who);

/* The station's own address, for a page on the device that tells it. */
const uint8_t *s3_wifi_address(void);
#if !S3_VENDOR_ON
/* The last start in numbers, for a status page. */
const s3_radio_facts_t *s3_wifi_radio_facts(void);
#endif
/* True once after a start that failed or was not clean, with a line for
 * the log: the link_reason_t plus one, 0 if it runs, then the numbers of
 * s3_radio_facts_t. It holds no name and no address. With the closed driver
 * the next line of vendor/log.h, whenever one waits. */
bool s3_wifi_line(char line[S3_WIFI_LINE]);
