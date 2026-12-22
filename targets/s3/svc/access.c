/* The owner's word and the account's text. See access.h. The files are in
 * accounts.c, the list in the settings store, and nothing here keeps
 * anything. */
#include <string.h>
#include "access.h"
#include "../boot/loader/sha256.h"
#include "../store.h"
#include "../vault.h"
#include "sumios/connect.h"

/* ---- What the owner took back ---- */

/* The value of S3_TAKEN_KEY: ids, each padded with zeros to a whole row. */
enum { ROW = 16 };
typedef struct {
    char id[ACCESS_TAKEN_MAX][ROW];
} taken_t;

static bool good_id(const char *id)
{
    size_t n = strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-");
    return n && n < ROW && !id[n];
}

/* The rows, or -1 when nobody can tell: a store that is not mounted or has
 * failed, a wrong size or an id that cannot be. A missing value is an empty
 * list, as after a factory reset. s3_app_load says 0 for both, so the store
 * is asked first. A build without the flash store has all its values in RAM. */
static int taken_load(taken_t *t)
{
#ifdef S3_FLASH_STORE
    if (s3_storage() != S3_FLASH && s3_storage() != S3_PENDING)
        return -1;
#endif
    size_t size = s3_app_load(S3_SYSTEM_ID, S3_TAKEN_KEY, t, sizeof *t);
    if (size > sizeof *t || size % ROW)
        return -1;
    int count = (int)(size / ROW);
    for (int i = 0; i < count; ++i) {
        const char *id = t->id[i];
        if (id[ROW - 1] || !good_id(id))
            return -1;
        for (size_t at = strlen(id); at < ROW; ++at)
            if (id[at])
                return -1;
    }
    return count;
}

static int taken_find(const taken_t *t, int count, const char *id)
{
    while (count-- && strcmp(t->id[count], id)) {
    }
    return count;
}

/* Puts an id on the list or takes it off. A list that cannot be read stays
 * as it is, as a new one would forget the others. */
static bool taken_set(const char *id, bool on)
{
    taken_t t;
    int count = taken_load(&t);
    if (count < 0 || !good_id(id))
        return false;
    int at = taken_find(&t, count, id);
    if ((at >= 0) == on)
        return true;
    if (on) {
        if (count == ACCESS_TAKEN_MAX)
            return false;
        memset(t.id[count], 0, ROW);
        memcpy(t.id[count++], id, strlen(id));
    } else {
        --count;
        memmove(t.id[at], t.id[at + 1], (size_t)(count - at) * ROW);
    }
    return s3_app_save(S3_SYSTEM_ID, S3_TAKEN_KEY, &t, (size_t)count * ROW);
}

access_word_t access_word(const char *id, const char *section, bool official)
{
    taken_t t;
    if (!official || !rules_fixed(section))
        return ACCESS_ORDINARY;
    int count = taken_load(&t);
    return count < 0 ? ACCESS_ORDINARY : taken_find(&t, count, id) < 0 ? ACCESS_ALLOWED : ACCESS_TAKEN;
}

bool access_allow(const char *id)
{
    return taken_set(id, false);
}

/* ---- The files ---- */

void access_digest(const char *section, size_t size, char text[RULES_DIGEST + 1])
{
    s3_sha256_t hash;
    uint8_t bytes[32];
    s3_sha256_begin(&hash);
    s3_sha256_add(&hash, (const uint8_t *)section, size);
    s3_sha256_end(&hash, bytes);
    for (unsigned i = 0; i < sizeof bytes; ++i) {
        text[2 * i] = "0123456789abcdef"[bytes[i] >> 4];
        text[2 * i + 1] = "0123456789abcdef"[bytes[i] & 15];
    }
    text[RULES_DIGEST] = 0;
}

bool access_agree(const char *id, const char *section, size_t room, char *work)
{
    size_t size = section ? rules_section(section, room) : 0;
    if (!size)
        return false;
    char digest[RULES_DIGEST + 1];
    access_digest(section, size, digest);
    enum { LINE = 7 + RULES_DIGEST + 1 };
    int n = access_load(id, work, RULES_ACCOUNT);
    if (n < -1)
        return false;
    size_t old = 0, rest = 0;
    if (n > 0) {
        /* The last word goes, the values stay. */
        old = strncmp(work, "agreed ", 7) ? 0 : strcspn(work, "\n") + 1;
        if (old > (size_t)n)
            old = (size_t)n;
        rest = (size_t)n - old;
    } else {
        work[0] = 0;
    }
    if (LINE + rest >= RULES_ACCOUNT) {
        vault_wipe(work, RULES_ACCOUNT);
        return false;
    }
    memmove(work + LINE, work + old, rest + 1);
    memcpy(work, "agreed ", 7);
    memcpy(work + 7, digest, RULES_DIGEST);
    work[LINE - 1] = '\n';
    bool ok = access_store(id, work);
    vault_wipe(work, RULES_ACCOUNT);
    /* The copy is only for show, so the word counts without it. */
    if (ok)
        access_keep(id, section, size);
    return ok;
}

/* The line of consent goes. True when there is none any more. */
static bool drop(const char *id, char *work)
{
    int n = access_load(id, work, RULES_ACCOUNT);
    bool ok = n == -1 || !n; /* No file, or an empty one. */
    if (n > 0) {
        const char *rest = work;
        while (!strncmp(rest, "agreed ", 7)) {
            rest += strcspn(rest, "\n");
            rest += *rest == '\n';
        }
        ok = rest == work || access_store(id, rest);
        vault_wipe(work, RULES_ACCOUNT);
    }
    return ok;
}

bool access_withdraw(const char *id, access_word_t word, char *work)
{
    if (word == ACCESS_ORDINARY)
        return drop(id, work);
    if (!taken_set(id, true))
        return false;
    /* The list is enough. An older word in the file would count only while
     * the list cannot be read, so it goes too if the card is here. */
    drop(id, work);
    return true;
}

bool access_forget(const char *id)
{
    /* The secrets first. */
    return access_store(id, "") && access_keep(id, "", 0);
}

bool access_remove(const char *id)
{
    bool files = access_forget(id);
    return access_allow(id) && files;
}

size_t access_before(const char *id, const char *account, char *out)
{
    int n = access_had(id, out, RULES_SECTION + 1);
    if (n <= 0 || rules_section(out, (size_t)n) != (size_t)n)
        return 0;
    char digest[RULES_DIGEST + 1];
    access_digest(out, (size_t)n, digest);
    return rules_agreed(account, digest) ? (size_t)n : 0;
}

/* The typed value of a field, NULL without a line for it. */
static const char *typed(const char *lines, const char *name, size_t length, size_t *size)
{
    for (const char *p = lines; *p;) {
        size_t n = strcspn(p, "\n");
        if (n > length && !memcmp(p, name, length) && p[length] == '=') {
            *size = n - length - 1;
            return p + length + 1;
        }
        p += n + (p[n] == '\n');
    }
    return NULL;
}

/* Every line is a declared field, once. */
static bool good_lines(const char *section, const char *lines)
{
    for (const char *p = lines; *p;) {
        size_t n = strcspn(p, "\n"), name = 0, size;
        while (name < n && p[name] != '=')
            ++name;
        if (name == n || rules_field(section, p, name) < 0 || n - name - 1 > RULES_VALUE ||
            typed(lines, p, name, &size) != p + name + 1)
            return false;
        for (size_t i = name + 1; i < n; ++i)
            if ((unsigned char)p[i] < 32 || p[i] == 127)
                return false;
        p += n + (p[n] == '\n');
    }
    return true;
}

/* Whether the section has the host {name}, and with the auth header. */
static int host_field(const char *section, const char *name, size_t length)
{
    int found = RULES_NO;
    for (const char *p = section; *p; p += strlen(p) + 1)
        if ((*p == 'h' || *p == 'H') && p[1] == '{' && strlen(p) == length + 3 &&
            !memcmp(p + 2, name, length) && found != RULES_AUTH_HOST)
            found = *p == 'H' ? RULES_AUTH_HOST : RULES_HOST;
    return found;
}

int access_form(const char *section, const char *old, const char *lines, char *out)
{
    if (!good_lines(section, lines))
        return OS_DENIED;
    size_t at = 0;
    if (!strncmp(old, "agreed ", 7)) {
        at = strcspn(old, "\n");
        if (at != 7 + RULES_DIGEST)
            return OS_DENIED;
        memcpy(out, old, at);
        out[at++] = '\n';
    }
    bool moved = false, kept = false;
    for (const char *p = section; *p == 'f'; p += strlen(p) + 1) {
        const char *name = p + 1;
        size_t length = strcspn(name, "?!*"), had_size = 0, size = 0, unused;
        uint16_t port;
        int marks = rules_field(section, name, length);
        bool was_secret = false, secret = marks & RULES_SECRET;
        const char *had = rules_value(old, name, length, &had_size, &was_secret);
        const char *value = typed(lines, name, length, &size);
        if (!value && had) {
            /* It stays as it was saved. */
            value = had;
            size = had_size;
            secret |= was_secret;
            kept |= secret;
        }
        int host = host_field(section, name, length);
        if (host == RULES_AUTH_HOST && value != had &&
            (size != had_size || (size && memcmp(value, had, size))))
            moved = true;
        if (!size) {
            if (!(marks & (RULES_OPTIONAL | RULES_SWITCH)))
                return OS_DENIED;
            continue;
        }
        if ((marks & RULES_SWITCH && (size != 1 || (*value != '0' && *value != '1'))) ||
            (host && (secret || !rules_host(value, size, &unused, &port))))
            return OS_DENIED;
        /* Fits: eight of the longest lines are within RULES_ACCOUNT. */
        memcpy(out + at, name, length);
        at += length;
        if (secret)
            out[at++] = '*';
        out[at++] = '=';
        memcpy(out + at, value, size);
        at += size;
        out[at++] = '\n';
    }
    out[at] = 0;
    if (moved && kept)
        return OS_CHANGED;
    /* A header that could never be sent is better refused here. */
    const char *auth = section;
    while (*auth && *auth != 'a')
        auth += strlen(auth) + 1;
    return *auth && rules_auth(section, out, NULL, 0) < 0 ? OS_DENIED : 0;
}
_Static_assert(7 + RULES_DIGEST + 1 + RULES_FIELDS * (RULES_FIELD + 2 + RULES_VALUE + 1) <
                   RULES_ACCOUNT,
               "an account of the longest fields");
