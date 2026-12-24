/* The Store on the device: the apps of the official source over the network,
 * installed and removed with the installer that the Portal has too
 * (../card/install.h).
 *
 * What may run is on the signed list alone: id, version, size and SHA-256.
 * The Store fetches it from the source, and ../update/official.h checks its
 * signature and keeps it. sumios.json (docs/apps.md) only adds the names, the
 * summary, the icon, the interface and the file, and only to a version that is on
 * the list with the same four. Where the two do not agree, there is no offer.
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
#ifndef SVC_STORE_SOURCE
#define SVC_STORE_SOURCE "https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/"
#endif

enum { SVC_STORE_ROOM = 35328 };

/* Copies the facts if they changed since the last call. */
bool svc_store_facts(link_store_t *out);
/* Shows this page of the source's apps, updates first. With `fetch` it gets the
 * signed list before that, otherwise the one here counts. `room` is aligned
 * to 16. */
void svc_store_look(void *room, const char *language, uint32_t page, bool fetch);
/* App `i` of the page with this token: takes the version offered, or takes the
 * app away. Removing one that is only in flash is over when this returns. */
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
