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
/* Off keeps the list. False when it could not be saved. */
bool permit_switch(bool on);

/* Whether the build is on the list, whatever the switch says. NULL asks
 * whether anything is on it. */
bool permit_has(const uint8_t *sha256);
/* Build `i` of the list, the newest first. False past the end. */
bool permit_at(unsigned i, uint8_t sha256[32]);
/* The newest goes last, and the oldest goes when the list is full. `instead`
 * is the build of the same app that this one replaces, or NULL. */
bool permit_add(const uint8_t sha256[32], const uint8_t *instead);
bool permit_drop(const uint8_t sha256[32]);

/* Ids whose apps work with saved passwords and accounts, which the system
 * gives them by the id alone. Only official packages open under them. */
bool permit_reserved(const char *id);

/* What the owner says to a package that is not official: S3_APPS_RESERVED,
 * S3_APPS_OFF, S3_APPS_ASKS or S3_APPS_READY, in this order. Without a
 * SHA-256 it is about the id alone, and never S3_APPS_READY. */
s3_apps_open_t permit_says(const char *id, const uint8_t *sha256);
