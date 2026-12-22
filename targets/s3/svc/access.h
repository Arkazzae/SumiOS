/* What the owner allowed and typed for an app that declares `network` in
 * its app.json. The files are the card's private /accounts/<id>.net, in
 * the format of rules.h. accounts.c keeps them and app_http.c uses them.
 *
 * An app calls none of this. access_agree is for the screen or the Portal
 * form that shows the owner the hosts, access_remove for the place that
 * removes an app. */
#pragma once
#include <stdbool.h>
#include <stddef.h>

/* The text of the file with its end: its bytes, -1 without one or -2 when
 * it cannot be used. */
int access_load(const char *id, char *out, size_t cap);
/* Replace the whole file, or remove it with an empty text. */
bool access_store(const char *id, const char *contents);
/* One value that is no secret, and only below the owner's word on the
 * section with this digest. */
bool access_field(const char *id, const char *digest, const char *field, char *out, size_t cap);

/* The owner agrees to this section of a package, of at most room bytes.
 * What was typed before stays. work is for the file, RULES_ACCOUNT bytes,
 * and comes back clear. */
bool access_agree(const char *id, const char *section, size_t room, char *work);
bool access_remove(const char *id);
