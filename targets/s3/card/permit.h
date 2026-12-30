/* Apps from outside SumiOS that the owner allowed: a switch, and a list with
 * the SHA-256 of each build. Both are one value in the settings store, so
 * they change together, outlast a power cut and go with a factory reset.
 *
 * An allowed app is not an official one. The gate (boot/catalog/gate.h) knows
 * nothing of this list, and what it says decides everything but the start.
 * Apps share the system's memory, so this protects from accidents and not
 * from a hostile app. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "apps.h"

enum { PERMIT_MAX = 31 }; /* What fits a value of the store. */

/* Whether apps from outside may start at all. Off at first, and with a store
 * that cannot be read. */
bool permit_on(void);
/* Off keeps the list. On starts with the question before each new build, also
 * when it was off before. False when it could not be saved. */
bool permit_switch(bool on);
/* Whether the owner is asked about a build that is not on the list. Without
 * the question the screen gives the owner's yes itself (sideload.h), so the
 * build gets on the list all the same. True with a store that cannot be
 * read. The second is only for while apps from outside may start. */
bool permit_asks(void);
bool permit_ask(bool on);

/* Whether the build is on the list, whatever the switch says. NULL asks
 * whether anything is on it. */
bool permit_has(const uint8_t *sha256);
/* Build `i` of the list, the newest first. False past the end. */
bool permit_at(unsigned i, uint8_t sha256[32]);
/* The newest goes last, and the oldest goes when the list is full. `instead`
 * is the build of the same app that this one replaces, or NULL. */
bool permit_add(const uint8_t sha256[32], const uint8_t *instead);
bool permit_drop(const uint8_t sha256[32]);

/* permit_add for a build that is not on the list and still has to get to
 * flash. permit_undo is for when it did not: it takes the build off again and
 * puts back, as the newest, the one that went for it. */
typedef struct {
    uint8_t added[32], lost[32];
    bool pushed; /* `lost` is a build. */
} permit_try_t;
bool permit_try(const uint8_t sha256[32], const uint8_t *instead, permit_try_t *how);
void permit_undo(const permit_try_t *how);

/* Ids whose apps get more than the device by the id alone: saved passwords and
 * accounts, or the keys of a computer, which takes what they type for the
 * owner's own typing. Only official packages open under them. */
bool permit_reserved(const char *id);

/* What the owner says to a package that is not official: S3_APPS_RESERVED,
 * S3_APPS_OFF, S3_APPS_ASKS or S3_APPS_READY, in this order. Without a
 * SHA-256 it is about the id alone, and never S3_APPS_READY. */
s3_apps_open_t permit_says(const char *id, const uint8_t *sha256);
