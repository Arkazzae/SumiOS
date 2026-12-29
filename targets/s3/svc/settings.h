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
#include "../ssh/key.h"

enum {
    SETTINGS_BODY = 4160,  /* the longest request: an id, an action and 4 KB */
    SETTINGS_ROOM = 14112, /* the memory both need */
    SETTINGS_NO_CARD = -100, /* an error besides those: it needs a card that can be read */
};

/* {"apps":[{"id","name","account","profiles","label"}]} at memory + at. The
 * account is "service" or "app", and an app has "agreed" too: whether it may
 * connect. "profiles" counts the accounts that are typed, none in a damaged
 * file, and "label" is the first one's name or the first value that is no
 * secret. Without a card what the card has the answer to is left out. */
int settings_apps(uint8_t *memory, size_t room, size_t at);

/* The request "id\naction\nrest" in the first size bytes of memory. The
 * answer goes to memory + at.
 *
 *   settings, save        a service, in the format of the full Portal
 *   keys, key, drop       Docker's files, see below: {"keys":[{"ca","crt",
 *                         "key"}]} for 8 profiles, "n kind\nPEM", and "n"
 *   key, tidy             SSH's keys. "new" makes one and the text of a
 *                         private key file brings one. The answer is
 *                         "key=slot tail", for the account that is saved
 *                         next, or "refused=" and one of locked, rsa, ecdsa,
 *                         other and none. tidy removes those of no account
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
/* Whether /accounts has files for the app that stay there: Docker's
 * certificates. */
bool settings_left(const char *id);

/* Docker's CA, client certificate and key of profiles 1 to 8, in accounts.c,
 * which opens the folder. What is in a file never comes back. */
enum { DOCKER_CA, DOCKER_CRT, DOCKER_KEY, DOCKER_KINDS, DOCKER_PEM = 3071 /* as network.c reads */ };
static inline uint32_t docker_bit(unsigned n, unsigned kind) { return 1u << (DOCKER_KINDS * (n - 1) + kind); }
bool accounts_docker(void); /* Any of them. */
/* Those of a size that network.c takes. */
bool accounts_keys(uint32_t *there);
/* The whole file or the one before. No bytes take it away. */
bool accounts_key(unsigned n, unsigned kind, const char *pem, size_t size);
/* Takes profile `n` off the list with its files, and the files of those
 * after it move down with them. A cut at any point leaves no profile with
 * the files of another, at worst without. Two buffers of `cap` bytes, which
 * holds the list. 0, OS_DENIED without that profile or OS_FAILED_REQUEST,
 * and then the list is as it was. */
int accounts_drop(unsigned n, char *text, char *check, size_t cap);

/* The keys for SSH logins, in accounts.c too. A key is named by its slot and
 * its public half, never by a place in the list of hosts. */
/* Puts one in a free slot, which is the answer. 0 when that failed or none
 * is free. Nothing names it yet. */
unsigned accounts_ssh_put(const uint8_t key[SSH_KEY]);
/* The key in this slot, if it is the one with this public half. */
bool accounts_ssh_load(unsigned slot, const uint8_t public[32], uint8_t key[SSH_KEY]);
/* Removes every key that the list of hosts does not name, and what a cut
 * left. `text` has room for that list and comes back clear. Without it all
 * go. False when the list or the folder cannot be read. */
bool accounts_ssh_tidy(char *text, size_t cap);

/* Before the app goes: takes the account, the owner's word and the copy of
 * its section away. False when something may be left: also without a card,
 * if the app can have files there. */
bool settings_forget(const char *id, const os_package_t *package);
/* The app is gone, so it starts anew if it comes back. Not before: what
 * the owner took back has to stay with an app that stays. */
void settings_gone(const char *id);
