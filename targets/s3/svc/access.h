/* Which app may connect, and what the owner allowed and typed for one that
 * declares `network` in its app.json. The files are the card's private
 * /accounts/<id>.net, in the format of rules.h, and /accounts/<id>.had, the
 * section itself.
 * accounts.c keeps the files, access.c works on their text, and
 * app_http.c and the Portal's forms (settings.c) use both.
 *
 * An official app with fixed hosts needs no word and no file. The ids that
 * the owner took this back from are a list in the settings store, where no
 * app can write and which stays when the card is out.
 *
 * An app calls none of this. access_agree, access_allow and access_withdraw
 * are for the screen or the Portal form that shows the owner the hosts,
 * access_remove for the place that removes an app. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "rules.h"

typedef enum {
    ACCESS_ORDINARY, /* The digest in the file decides. */
    ACCESS_ALLOWED,  /* Without a word or a card. */
    ACCESS_TAKEN,    /* On the list: refused, whatever the file says. */
} access_word_t;
/* The one place that decides this, for a section that passed
 * rules_section. official is the launch gate's verdict on the package, and
 * not knowing it is false. With a list that cannot be read nobody is
 * ACCESS_ALLOWED. */
access_word_t access_word(const char *id, const char *section, bool official);

/* The text of the file with its end: its bytes, -1 without one, or one of
 * these. A file that could not be read is never taken for a missing one,
 * as the next word would then be written over what the owner typed. */
enum { ACCESS_BROKEN = -2, ACCESS_NO_CARD = -3 }; /* The card is out or failed. */
int access_load(const char *id, char *out, size_t cap);
/* Replace the whole file, or remove it with an empty text. */
bool access_store(const char *id, const char *contents);
/* One value that is no secret, and only below the owner's word on the
 * section with this digest. */
bool access_field(const char *id, const char *digest, const char *field, char *out, size_t cap);
/* The section in <id>.had, as access_load, and its replacement. Call
 * access_before instead, which checks what it reads. */
int access_had(const char *id, char *out, size_t cap);
bool access_keep(const char *id, const char *section, size_t size);

/* The SHA-256 that stands for a section, in digits. */
void access_digest(const char *section, size_t size, char text[RULES_DIGEST + 1]);

/* The owner agrees to this section of a package, of at most room bytes.
 * What was typed before stays. work is for the file, RULES_ACCOUNT bytes,
 * and comes back clear. */
bool access_agree(const char *id, const char *section, size_t room, char *work);
/* Back to ACCESS_ALLOWED from ACCESS_TAKEN. */
bool access_allow(const char *id);
/* The owner takes it back from an app with this word. An allowed one goes
 * on the list, of ACCESS_TAKEN_MAX, and is false when that is full or
 * cannot be read or saved. From an ordinary one the line of consent goes
 * and what was typed stays. work as above. */
enum { ACCESS_TAKEN_MAX = 16 };
bool access_withdraw(const char *id, access_word_t word, char *work);
/* Deletes the files. What the owner took back stays so. */
bool access_forget(const char *id);
/* The app is gone: its files too, and its id from the list, so that it
 * starts anew if it comes back. */
bool access_remove(const char *id);

/* The section that the owner agreed to, to show what a new version of the
 * app changed. out has RULES_SECTION + 1 bytes. account is the text of
 * the file. 0 when no copy matches the digest in it. Only for show:
 * whether an app may ask is decided by the digest of its own section. */
size_t access_before(const char *id, const char *account, char *out);

/* The account's new text from a form: out, RULES_ACCOUNT bytes, gets the
 * line of consent in old and the fields that the section declares. lines
 * holds "name=value" for what was typed. A field without a line keeps its
 * value, and an empty value clears it. 0, or
 *
 *   OS_CHANGED  a host that gets the account changed, and a secret was
 *               not typed again. The old secret never goes to a new host.
 *   OS_DENIED   a value that breaks a rule, or none for a needed field. */
int access_form(const char *section, const char *old, const char *lines, char *out);
