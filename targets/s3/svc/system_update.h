/* System updates over the network on the native build: the release updater's
 * online flow on a fiber. The signed description comes in the release format,
 * the image is a native A/B update (../update/ota.h) written into the
 * inactive slot as it arrives. The slot is chosen only after the whole
 * file matched the description and the native verifier.
 *
 * Calls return at once. One job runs at a time on a task from the pool in
 * tasks.c, and none begins while the boot menu reads or writes
 * (s3_home_guest_works); the daily look then tries again in an hour.
 * Only the core updates itself: nothing here touches apps. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "shell/link.h"
#include "../update/ota.h"

/* Where the native channel lies, as the release has them:
 * s3-stable.json and s3-test.json, each with a .sig next to it. */
#ifndef SVC_UPDATE_CHANNELS
#define SVC_UPDATE_CHANNELS "https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/updates/s3-"
#endif
/* The board a native description names. The release channel names
 * cardputer-adv and points at an image the native loader cannot run. */
#define SVC_UPDATE_BOARD "cardputer-adv-s3"

enum { SVC_UPDATE_BATTERY_MIN = 20 };

/* What only the board has. */
typedef struct {
    const ota_io_t *io;        /* s3_slot_io: the inactive slot and the metadata */
    ota_running_t *running;    /* what the loader started (OTA_RUNNING) */
    uint32_t built;            /* UTC seconds when this system was built */
    int (*battery)(void);      /* percent, or -1 when unknown, which is refused */
} svc_update_board_t;

void svc_update_bind(const svc_update_board_t *board);

/* Copies the facts if they changed since the last call. */
bool svc_update_facts(link_update_t *out);
/* Looks at the channel, as the owner asked. */
bool svc_update_look(void);
/* Looks once a day while nothing else runs. now is in seconds. */
void svc_update_daily(int64_t now);
/* Downloads, writes, checks and chooses what was found. LINK_UPDATE_RESTARTING
 * then asks the runtime to reset into it. */
bool svc_update_install(void);
void svc_update_stop(void);
bool svc_update_busy(void);
/* A job runs, or what an install chose waits for its restart: the other slot
 * is not free. */
bool svc_update_holds(void);
/* ../home.c, or false in an image without it. */
bool s3_home_guest_works(void);
void svc_update_test_versions(bool on);
