/* The Store on the device: the apps of the official source over the network,
 * installed and removed with the installer that the Portal has too
 * (../card/install.h).
 *
 * Each channel has its own signed list of IDs, versions, sizes and SHA-256 digests.
 * The Store fetches it from the source, and ../update/official.h checks its
 * signature and keeps it. sumios.json (docs/apps.md) only adds the names, the
 * summary, the author, the icon, the category and the interface, and only to a version that is
 * on the list with the same four. Where the two do not agree, there is no offer.
 *
 * Every app of the source is there at once: small records and, behind them, their texts and
 * icons. An install takes the size and the SHA-256 from the signed list again.
 *
 * All of it works in SVC_STORE_ROOM bytes that the caller lends from the first
 * look to svc_store_close, and `apps` in the facts points there. Calls return
 * at once. One job runs at a time on a task from the pool in tasks.c, with
 * Wi-Fi held if it needs the network. Nothing installs by itself, and the
 * caller asks only while no app is open and nothing else writes to the card or
 * to flash. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "shell/link.h"

/* The official source. Every address is this and a path. */
#include "../store_source.h"

enum { SVC_STORE_ROOM = 38400 };

/* Copies the facts if they changed since the last call. */
bool svc_store_facts(link_store_t *out);
/* Gets the signed list and every app of the source, with texts in `language`. `room` is aligned
 * to 16. */
void svc_store_look(void *room, const char *language);
/* App `i` of the list with this token: takes the version offered, or takes the
 * app away. Removing one that is only in flash is over when this returns. After a removal the
 * facts have the room there is for what did not fit before. */
void svc_store_install(unsigned i, uint32_t token);
void svc_store_remove(unsigned i, uint32_t token);
/* The answer to such a request that cannot begin now. */
void svc_store_refuse(void);
/* Ends an install. What was there before still is. */
void svc_store_stop(void);
/* Ends everything and lets go of the room. False while a job has not come to
 * its end: the room is still in use then, so ask again. */
bool svc_store_close(void);
/* From a look to the end of close. */
bool svc_store_open(void);
/* A job runs, so the daily look for system updates waits. */
bool svc_store_busy(void);
