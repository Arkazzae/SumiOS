/* The accounts of apps for the Portal and the form on the device: the seven
 * services of components/system/src/direct and every installed official app
 * with a `network` section. net/http.c calls this for a paired session and
 * account.c for its form. A build without services has the refusals of
 * offline.c.
 *
 * Both calls work only in the caller's memory, never park and leave
 * nothing there but the answer. A secret never is in an answer. The
 * result is the answer's bytes, or an error of sumios/connect.h. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "package.h"

enum {
    SETTINGS_BODY = 4160,  /* the longest request: an id, an action and 4 KB */
    SETTINGS_ROOM = 14112, /* the memory both need */
    SETTINGS_NO_CARD = -100, /* an error besides those: it needs a card that can be read */
};

/* {"apps":[{"id","name","account"}]} at memory + at. The account is
 * "service" or "app", and an app has "agreed" too: whether it may connect.
 * Without a card that is left out where the card has the answer. */
int settings_apps(uint8_t *memory, size_t room, size_t at);

/* The request "id\naction\nrest" in the first size bytes of memory. The
 * answer goes to memory + at.
 *
 *   settings, save        a service, in the format of the full Portal
 *   access                an app: its state, its section, what was agreed
 *                         to before and the values, as JSON. The state is
 *                         "official" for one that needs no agreement, or
 *                         "agreed", "changed", "new" or "broken"
 *   agree\ndigest\nlines  the owner's word on the section with this
 *                         digest, and what was typed: "name=value"
 *   fields                what the device's form needs of `access`, as
 *                         lines: the digest, "broken" or nothing, then
 *                         "name=value", or "name*" for a value kept
 *   fill\ndigest\nlines   what was typed, as with `agree` but without the
 *                         owner's word on the servers
 *   withdraw              takes the permission back from an official app or
 *                         an agreed one. What was typed stays
 *   forget                removes the app's account and the owner's word.
 *                         What was taken back stays so */
int settings_call(uint8_t *memory, size_t room, size_t size, size_t at, bool *json);

/* The name of the first of these fields that the service would refuse, or
 * NULL: also for an app that is no service. */
const char *settings_fault(const char *id, const char *const names[], const char *const values[], unsigned count);

/* For the app with this id, when it is about to go. Whether the card has
 * an account of it, read in RULES_ACCOUNT bytes that come back clear. The
 * owner's word on its servers alone is none. */
bool settings_account(const char *id, uint8_t *memory);
/* Whether /accounts can have files of the app, for when there is no card to
 * look. `package` is the app in flash, or NULL. One whose servers are fixed
 * keeps nothing there, but a version before it may have. */
bool settings_files(const char *id, const os_package_t *package);
/* Whether the owner copied files for the app to /accounts, which stay there:
 * Docker's certificates. */
bool settings_left(const char *id);
bool accounts_docker(void); /* In accounts.c, which opens the folder. */
/* Before the app goes: takes the account, the owner's word and the copy of
 * its section away. False when something may be left: also without a card,
 * if the app can have files there. */
bool settings_forget(const char *id, const os_package_t *package);
/* The app is gone, so it starts anew if it comes back. Not before: what
 * the owner took back has to stay with an app that stays. */
void settings_gone(const char *id);
