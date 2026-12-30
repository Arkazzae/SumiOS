/* The Portal's side of the account files. See settings.h. */
#include "settings.h"
#include "access.h"
#include "direct.h"
#include "room.h"
#include "../card/apps.h"
#include "../card/files.h"
#include "../ssh/ed25519.h"
#include "../tls/cert.h"
#include "../vault.h"
#include "portal/json.h"
#include "sumios/connect.h"
#include "sumios/files.h"
#include "sumios/system.h"

typedef struct {
    const os_package_t *package;
    const char *section; /* NULL for a service. */
    size_t size;
    access_word_t word;
    char digest[RULES_DIGEST + 1];
} account_t;

/* An app with an account that may start: official, or from outside and
 * allowed by the owner. The files are named by its id. Only an official one
 * may have its word without a file. The hash is last, because it reads the
 * whole package. */
static bool has_account(const os_package_t *p, account_t *a)
{
    size_t room;
    *a = (account_t){.package = p};
    if (!direct_app(p->id)) {
        a->section = s3_apps_network(p, &room);
        a->size = a->section ? rules_section(a->section, room) : 0;
        if (!a->size)
            return false;
    }
    bool official = s3_apps_genuine(p);
    if (!official && !s3_apps_may(p))
        return false;
    if (a->section) {
        access_digest(a->section, a->size, a->digest);
        a->word = access_word(p->id, a->section, official);
    }
    return true;
}

static bool find(const char *id, account_t *a)
{
    const os_package_t *p;
    for (unsigned page = 0; (p = s3_apps_next(&page));)
        if (eq(p->id, id) && has_account(p, a))
            return true;
    return false;
}

/* The first `most` bytes of a text without a character cut in two. */
static size_t whole(const char *text, size_t size, size_t most)
{
    if (size <= most)
        return size;
    while (most && ((uint8_t)text[most] & 0xc0) == 0x80)
        --most;
    return most;
}

/* The first value of an app's account that a form may show. */
static const char *first_shown(const char *section, const char *file, size_t *size)
{
    for (const char *p = section; *p == 'f'; p += strlen(p) + 1) {
        size_t length = strcspn(p + 1, "?!*");
        bool secret;
        const char *value = rules_value(file, p + 1, length, size, &secret);
        if (value && *size && !secret && !(rules_field(section, p + 1, length) & (RULES_SECRET | RULES_SWITCH)))
            return value;
    }
    return NULL;
}

/* An account file without the line of the owner's word. */
static const char *typed(const char *file)
{
    if (!strncmp(file, "agreed ", 7)) {
        file += strcspn(file, "\n");
        file += *file == '\n';
    }
    return file;
}

/* Bytes of a label in the list. */
enum { LABEL = 48 };
typedef struct {
    char file[CONFIG_BYTES > (int)RULES_ACCOUNT ? CONFIG_BYTES : (int)RULES_ACCOUNT];
    profile_t profile[PROFILES];
} listed_t;

/* How many accounts and what the first is called. `have` is what
 * access_load gave, 0 for an app whose servers are fixed. */
static void count(portal_json_t *w, const account_t *a, int have, listed_t *l)
{
    int n;
    const char *label = NULL;
    size_t size = 0;
    if (a->section) {
        n = have > 0 && *typed(l->file);
        label = n ? first_shown(a->section, l->file, &size) : NULL;
    } else {
        char name[16];
        snprintf(name, sizeof name, "%.8s.ini", a->package->id);
        n = profile_load(name, l->file, sizeof l->file);
        if (n < 0 && !s3_card_here())
            return;
        n = n < 0 ? 0 : direct_profiles(a->package->id, l->file, l->profile);
        if (n > 0) {
            label = get_field(l->profile, "name");
            size = strlen(label);
        }
    }
    portal_json_key(w, "profiles");
    portal_json_int(w, n > 0 ? n : 0);
    if (label) {
        portal_json_key(w, "label");
        portal_json_bytes(w, label, whole(label, size, LABEL));
    }
}

int settings_apps(uint8_t *memory, size_t room, size_t at)
{
    size_t start = (room - sizeof(listed_t)) & ~(size_t)15;
    if (room < sizeof(listed_t) || start < at)
        return OS_TOO_LARGE;
    listed_t *l = (listed_t *)(void *)(memory + start);
    char *file = l->file;
    portal_json_t w;
    portal_json_start(&w, memory + at, start - at);
    portal_json_object(&w);
    portal_json_key(&w, "apps");
    portal_json_array(&w);
    const os_package_t *p;
    account_t a;
    for (unsigned page = 0; (p = s3_apps_next(&page));) {
        if (!has_account(p, &a))
            continue;
        portal_json_object(&w);
        portal_json_key(&w, "id");
        portal_json_string(&w, p->id);
        portal_json_key(&w, "name");
        portal_json_string(&w, catalog_name(p, os_language()));
        portal_json_key(&w, "account");
        portal_json_string(&w, a.section ? "app" : "service");
        int have = a.section && a.word == ACCESS_ORDINARY ? access_load(p->id, file, RULES_ACCOUNT) : 0;
        if (a.section && have != ACCESS_NO_CARD) { /* Else nobody can tell. */
            portal_json_key(&w, "agreed");
            portal_json_bool(&w, a.word == ACCESS_ALLOWED || (have > 0 && rules_agreed(file, a.digest)));
        }
        if (have != ACCESS_NO_CARD)
            count(&w, &a, have, l);
        portal_json_close(&w);
    }
    vault_wipe(l, sizeof *l);
    portal_json_close(&w);
    portal_json_close(&w);
    size_t n = portal_json_end(&w);
    return n ? (int)n : OS_TOO_LARGE;
}

/* The strings of a section, which the page takes apart. */
static void parts(portal_json_t *w, const char *key, const char *section)
{
    portal_json_key(w, key);
    portal_json_array(w);
    for (const char *p = section; *p; p += strlen(p) + 1)
        portal_json_string(w, p);
    portal_json_close(w);
}

static size_t describe(const account_t *a, const char *state, const char *file, const char *before,
                       uint8_t *out, size_t room)
{
    portal_json_t w;
    portal_json_start(&w, out, room);
    portal_json_object(&w);
    portal_json_key(&w, "digest");
    portal_json_string(&w, a->digest);
    portal_json_key(&w, "state");
    portal_json_string(&w, state);
    parts(&w, "section", a->section);
    if (before)
        parts(&w, "before", before);
    /* First the values that may be shown, then the names of the others. */
    for (int hidden = 0; hidden < 2; ++hidden) {
        portal_json_key(&w, hidden ? "stored" : "values");
        if (hidden)
            portal_json_array(&w);
        else
            portal_json_object(&w);
        for (const char *p = a->section; *p == 'f'; p += strlen(p) + 1) {
            char name[RULES_FIELD + 1];
            size_t length = strcspn(p + 1, "?!*"), size;
            bool secret;
            const char *value = rules_value(file, p + 1, length, &size, &secret);
            if (!value || (secret || rules_field(a->section, p + 1, length) & RULES_SECRET) != hidden)
                continue;
            memcpy(name, p + 1, length);
            name[length] = 0;
            if (hidden) {
                portal_json_string(&w, name);
            } else {
                portal_json_key(&w, name);
                portal_json_bytes(&w, value, size);
            }
        }
        portal_json_close(&w);
    }
    portal_json_close(&w);
    return portal_json_end(&w);
}

static int show(const account_t *a, uint8_t *memory, size_t room, size_t at)
{
    char *before = (char *)memory + room - (RULES_SECTION + 1);
    char *file = before - RULES_ACCOUNT;
    int n = a->word == ACCESS_ORDINARY ? access_load(a->package->id, file, RULES_ACCOUNT) : -1;
    if (n < 0)
        file[0] = 0;
    const char *state = a->word == ACCESS_ALLOWED ? "official" : n == ACCESS_BROKEN ? "broken"
                      : rules_agreed(file, a->digest) ? "agreed"
                      : !strncmp(file, "agreed ", 7) ? "changed" : "new";
    bool old = eq(state, "changed") && access_before(a->package->id, file, before);
    room = (size_t)((uint8_t *)file - memory) - at;
    size_t size = describe(a, state, file, old ? before : NULL, memory + at, room);
    /* The longest of everything may not fit with the old section. */
    if (!size && old)
        size = describe(a, state, file, NULL, memory + at, room);
    return size ? (int)size : OS_TOO_LARGE;
}

/* The values that a form may show and the names of the others, as lines for
 * the form on the device. */
static int fields(const account_t *a, uint8_t *memory, size_t room, size_t at)
{
    char *file = (char *)memory + room - RULES_ACCOUNT, *out = (char *)memory + at;
    int n = a->word == ACCESS_ORDINARY ? access_load(a->package->id, file, RULES_ACCOUNT) : -1;
    if (n < 0)
        file[0] = 0;
    if ((size_t)(file - out) < RULES_DIGEST + 8 + RULES_ACCOUNT)
        return OS_TOO_LARGE;
    size_t used = (size_t)snprintf(out, RULES_DIGEST + 9, "%s\n%s\n", a->digest, n == ACCESS_BROKEN ? "broken" : "");
    for (const char *p = a->section; *p == 'f'; p += strlen(p) + 1) {
        size_t length = strcspn(p + 1, "?!*"), size;
        bool secret;
        const char *value = rules_value(file, p + 1, length, &size, &secret);
        if (!value)
            continue;
        secret |= (rules_field(a->section, p + 1, length) & RULES_SECRET) != 0;
        memcpy(out + used, p + 1, length);
        used += length;
        out[used++] = secret ? '*' : '=';
        if (!secret) {
            memcpy(out + used, value, size);
            used += size;
        }
        out[used++] = '\n';
    }
    return (int)used;
}

/* The owner read a section with this digest, and no other counts. */
static bool read_it(const account_t *a, const char **rest)
{
    size_t n = strcspn(*rest, "\n");
    if (n != RULES_DIGEST || memcmp(*rest, a->digest, n))
        return false;
    *rest += n + ((*rest)[n] == '\n');
    return true;
}

/* What was typed goes into the account. `file` then has what was there. */
static int fill(const account_t *a, const char *lines, char *file, char *text)
{
    const char *id = a->package->id;
    int have = access_load(id, file, RULES_ACCOUNT);
    if (have < -1)
        return OS_FAILED_REQUEST;
    if (have < 0)
        file[0] = 0;
    int e = access_form(a->section, file, lines, text);
    if (e)
        return e;
    return !strcmp(file, text) || access_store(id, text) ? 0 : OS_FAILED_REQUEST;
}

static int agree(const account_t *a, const char *rest, uint8_t *memory, size_t room)
{
    char *file = (char *)memory + room - RULES_ACCOUNT, *text = file - RULES_ACCOUNT;
    const char *id = a->package->id;
    if (!read_it(a, &rest))
        return OS_CHANGED;
    if (a->word != ACCESS_ORDINARY) /* It has no fields, and needs no card. */
        return *rest ? OS_DENIED : access_allow(id) ? 0 : OS_FAILED_REQUEST;
    int e = fill(a, rest, file, text);
    if (e)
        return e;
    return rules_agreed(file, a->digest) || access_agree(id, a->section, a->size, file) ? 0 : OS_FAILED_REQUEST;
}

/* A service's own dispatcher. It takes its accounts from the room, so the
 * end of the memory is lent for this one call, which never parks. */
static int service(const char *id, const char *action, char *rest, uint8_t *memory, size_t room,
                   size_t at)
{
    bool saving = eq(action, "save");
    if (!saving && !eq(action, "settings"))
        return OS_DENIED;
    size_t used = saving ? SETTINGS_BODY : at + CONFIG_BYTES;
    used += -(uintptr_t)(memory + used) & 15;
    if (used >= room || svc_room_stats().lent)
        return OS_IN_USE;
    svc_room_lend(memory + used, (room - used) & ~(size_t)15);
    /* The text that save reads is where settings writes, and save answers
     * without a word. */
    char none[1];
    direct_t d = {.app = id, .action = action, .input = rest,
                  .out = saving ? none : (char *)memory + at,
                  .limit = saving ? 0 : CONFIG_BYTES - 1, .portal = true};
    int r = direct_run(&d);
    /* Every lease went back, so the first call is enough. */
    return svc_room_recall() ? r : OS_FAILED_REQUEST;
}

static char *word(char **rest, char *out, size_t cap)
{
    size_t n = strcspn(*rest, "\n");
    if (n >= cap)
        return NULL;
    memcpy(out, *rest, n);
    out[n] = 0;
    *rest += n + ((*rest)[n] == '\n');
    return out;
}

static const char *const kinds[DOCKER_KINDS] = {"ca", "crt", "key"};

static int keys(uint8_t *memory, size_t room, size_t at)
{
    uint32_t there;
    if (!accounts_keys(&there))
        return OS_FAILED_REQUEST;
    portal_json_t w;
    portal_json_start(&w, memory + at, room - at);
    portal_json_object(&w);
    portal_json_key(&w, "keys");
    portal_json_array(&w);
    for (unsigned n = 1; n <= PROFILES; ++n) {
        portal_json_object(&w);
        for (unsigned kind = 0; kind < DOCKER_KINDS; ++kind) {
            portal_json_key(&w, kinds[kind]);
            portal_json_bool(&w, there & docker_bit(n, kind));
        }
        portal_json_close(&w);
    }
    portal_json_close(&w);
    portal_json_close(&w);
    size_t size = portal_json_end(&w);
    return size ? (int)size : OS_TOO_LARGE;
}

/* A file that Docker's app could not use never gets to the card. The check
 * is the one of network.c, on a copy, as it decodes in place. */
static int key(char *rest, uint8_t *memory)
{
    char head[8];
    unsigned n = (unsigned char)rest[0] - '0', kind = 0;
    if (!word(&rest, head, sizeof head) || n < 1 || n > PROFILES || head[1] != ' ')
        return OS_DENIED;
    while (kind < DOCKER_KINDS && !eq(head + 2, kinds[kind]))
        ++kind;
    if (kind == DOCKER_KINDS)
        return OS_DENIED;
    size_t size = strlen(rest);
    uint8_t *copy = memory + SETTINGS_BODY;
    if (size > DOCKER_PEM)
        return OS_TOO_LARGE;
    memcpy(copy, rest, size);
    if (size && tls_pem(copy, size, kind == DOCKER_KEY ? NULL : "CERTIFICATE") <= 0)
        return OS_DENIED;
    return accounts_key(n, kind, rest, size) ? 0 : OS_FAILED_REQUEST;
}

static int drop(const char *rest, uint8_t *memory)
{
    _Static_assert(SETTINGS_BODY + 2 * CONFIG_BYTES <= (int)SETTINGS_ROOM, "both lists fit behind the request");
    unsigned n = (unsigned char)rest[0] - '0';
    if (n < 1 || n > PROFILES || rest[1])
        return OS_DENIED;
    char *text = (char *)memory + SETTINGS_BODY;
    return accounts_drop(n, text, text + CONFIG_BYTES, CONFIG_BYTES);
}

/* ---- SSH's keys ---- */

/* The text up to the end of its line is a line of the list. */
static bool has_line(const char *list, const char *line, size_t size)
{
    for (const char *p = list; *p; p += strcspn(p, "\n"), p += *p == '\n')
        if (strcspn(p, "\r\n") == size && !memcmp(p, line, size))
            return true;
    return false;
}

/* Whether every key that a new list names is there. One that the old list
 * has too may be missing: the owner has to be able to change the rest.
 * direct.c looks whose it was. */
static int ssh_named(const char *lines, char *old)
{
    int e = 0;
    if (profile_load("ssh.ini", old, CONFIG_BYTES) < 0)
        old[0] = 0;
    for (const char *p = lines; !e && *p; p += strcspn(p, "\n"), p += *p == '\n') {
        uint8_t public[32], key[SSH_KEY];
        size_t size = strcspn(p, "\r\n");
        if (size <= 4 || strncmp(p, "key=", 4) || has_line(old, p, size))
            continue;
        unsigned slot = ssh_key_named(p + 4, public);
        e = !slot ? OS_DENIED : accounts_ssh_load(slot, public, key) ? 0 : OS_CHANGED;
        vault_wipe(key, sizeof key);
    }
    vault_wipe(old, CONFIG_BYTES);
    return e;
}

static int ssh_key(char *rest, uint8_t *memory, size_t at)
{
    static const char *const words[] = {[SSH_KEY_NONE] = "none", [SSH_KEY_LOCKED] = "locked", [SSH_KEY_RSA] = "rsa",
                                        [SSH_KEY_ECDSA] = "ecdsa", [SSH_KEY_OTHER] = "other"};
    uint8_t key[SSH_KEY];
    char tail[SSH_KEY_TAIL + 1], *out = (char *)memory + at;
    int why = 0;
    if (!eq(rest, "new")) {
        why = ssh_key_read((uint8_t *)rest, strlen(rest), key);
    } else {
        if (!vault_random(key, 32))
            return OS_FAILED_REQUEST;
        ed_public(key, key + 32);
    }
    if (why)
        return snprintf(out, 32, "refused=%s\n", words[why]);
    unsigned slot = accounts_ssh_put(key);
    /* Forms that were left open may have filled the slots. */
    if (!slot && accounts_ssh_tidy((char *)memory + SETTINGS_BODY, CONFIG_BYTES))
        slot = accounts_ssh_put(key);
    vault_wipe(key, 32);
    if (!slot)
        return OS_FAILED_REQUEST;
    ssh_key_tail(key + 32, tail);
    return snprintf(out, SSH_KEY_NAME + 8, "key=%u %s\n", slot, tail);
}

static int act(const account_t *a, const char *action, char *rest, uint8_t *memory, size_t room,
               size_t at, bool *json)
{
    const char *id = a->package->id;
    if (eq(id, "docker")) {
        if (eq(action, "keys")) {
            *json = true;
            return keys(memory, room, at);
        }
        if (eq(action, "key"))
            return key(rest, memory);
        if (eq(action, "drop"))
            return drop(rest, memory);
    }
    if (eq(id, "ssh")) {
        char *list = (char *)memory + SETTINGS_BODY;
        if (eq(action, "key"))
            return ssh_key(rest, memory, at);
        if (eq(action, "tidy"))
            return accounts_ssh_tidy(list, CONFIG_BYTES) ? 0 : OS_FAILED_REQUEST;
        if (eq(action, "save")) {
            int e = ssh_named(rest, list);
            if (!e)
                e = service(id, action, rest, memory, room, at);
            /* The list is saved. A key that stays now goes with the next. */
            if (!e)
                accounts_ssh_tidy(list, CONFIG_BYTES);
            return e;
        }
    }
    if (!a->section)
        return service(id, action, rest, memory, room, at);
    if (eq(action, "access")) {
        *json = true;
        return show(a, memory, room, at);
    }
    if (eq(action, "agree"))
        return agree(a, rest, memory, room);
    if (eq(action, "fields"))
        return fields(a, memory, room, at);
    if (eq(action, "fill")) {
        char *file = (char *)memory + room - RULES_ACCOUNT;
        const char *lines = rest;
        return !read_it(a, &lines) ? OS_CHANGED : a->word != ACCESS_ORDINARY ? OS_DENIED
             : fill(a, lines, file, file - RULES_ACCOUNT);
    }
    if (eq(action, "forget"))
        return access_forget(id) ? 0 : OS_FAILED_REQUEST;
    if (eq(action, "withdraw")) {
        char *work = (char *)memory + room - RULES_ACCOUNT;
        return access_withdraw(id, a->word, work) ? 0 : OS_FAILED_REQUEST;
    }
    return OS_DENIED;
}

static int call(uint8_t *memory, size_t room, size_t size, size_t at, bool *json)
{
    char id[sizeof ((os_package_t *)0)->id], action[12], *rest = (char *)memory;
    if (room < SETTINGS_ROOM || size > SETTINGS_BODY - 1)
        return OS_TOO_LARGE;
    memory[size] = 0;
    account_t a;
    if (memchr(memory, 0, size) || !word(&rest, id, sizeof id) || !word(&rest, action, sizeof action) ||
        !find(id, &a))
        return OS_DENIED;
    /* The word on an official app with fixed servers is in flash. All else is
     * on the card, and without one a form would look empty. Asked after the
     * work, as the card may go meanwhile. */
    bool card = !a.section || a.word == ACCESS_ORDINARY || eq(action, "forget");
    int n = act(&a, action, rest, memory, room, at, json);
    return card && !s3_card_here() ? SETTINGS_NO_CARD : n;
}

int settings_call(uint8_t *memory, size_t room, size_t size, size_t at, bool *json)
{
    *json = false;
    int n = call(memory, room, size, at, json);
    size_t end = at + (n > 0 ? (size_t)n : 0);
    vault_wipe(memory, at);
    vault_wipe(memory + end, room - end);
    return n;
}

const char *settings_fault(const char *id, const char *const names[], const char *const values[], unsigned count)
{
    profile_t p = {.count = count};
    if (!direct_app(id) || count > ATTRS)
        return NULL;
    for (unsigned i = 0; i < count; ++i) {
        p.key[i] = (char *)(uintptr_t)names[i];
        p.value[i] = (char *)(uintptr_t)values[i];
    }
    return direct_fault(id, &p);
}

bool settings_account(const char *id, uint8_t *memory)
{
    char *file = (char *)memory;
    bool there;
    if (direct_app(id)) {
        char name[16];
        snprintf(name, sizeof name, "%.8s.ini", id);
        there = profile_load(name, file, RULES_ACCOUNT) != -1;
    } else {
        int n = access_load(id, file, RULES_ACCOUNT);
        there = n == ACCESS_BROKEN || (n > 0 && *typed(file));
    }
    vault_wipe(memory, RULES_ACCOUNT);
    return there;
}

bool settings_files(const char *id, const os_package_t *package)
{
    size_t room;
    return !package || direct_app(id) || s3_apps_network(package, &room);
}

bool settings_left(const char *id)
{
    return eq(id, "docker") && accounts_docker();
}

bool settings_forget(const char *id, const os_package_t *package)
{
    if (!s3_card_here())
        return !settings_files(id, package);
    return (!direct_app(id) || profile_store(id, "")) && (!eq(id, "ssh") || accounts_ssh_tidy(NULL, 0)) &&
           access_forget(id);
}

void settings_gone(const char *id)
{
    access_remove(id);
}
