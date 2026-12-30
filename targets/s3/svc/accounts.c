/* The system's private files on the card, as the release keeps them,
 * on the native FAT:
 *
 * - /accounts/<app>.ini, Docker's dockN.* and SSH's sshN.key for the
 *   direct services, read by profile_load and replaced whole by
 *   profile_store;
 * - /accounts/<id>.net, what the owner agreed to and typed for an app that
 *   declares `network` (rules.h), for app_http.c, and beside it <id>.had,
 *   the section agreed to (access.h);
 * - /chat.txt for Chat, read by files_chat.
 *
 * App file calls never reach these paths (card/volume.c hides them). The
 * calls here open the card's private mode for their own synchronous work
 * only and never park, so no app call runs in between. A file is found
 * only under its exact name, ignoring case, as the release requires. Each
 * call uses one of the four file handles the open app shares and leaves
 * os_error() as it was. */
#include "direct.h"
#include "access.h"
#include "rules.h"
#include "settings.h"
#include "../card/files.h"
#include "../card/volume.h"
#include "../../../components/system/src/files.h"
#include "system/services.h"
#include "../../../components/vpn/include/vpn/vpn.h"

static os_error_t before;

static void enter(void)
{
    before = file_error;
    volume_private = true;
}

/* No buffer of the card keeps what was read or written here. */
static void leave(void)
{
    volume_private = false;
    s3_files_wipe();
    file_error = before;
}

static void wipe(void *memory, size_t count)
{
    volatile unsigned char *p = memory;
    while (count--)
        *p++ = 0;
}

static bool folder(bool create)
{
    os_entry_t e;
    if (os_look("/accounts", &e))
        return e.folder && !strcasecmp(e.name, "accounts");
    return create && os_error() == OS_NOT_FOUND && os_make_folder("/accounts");
}

static bool exists(const char *path)
{
    os_entry_t e;
    return os_look(path, &e) && !e.folder;
}

/* A whole file of fewer than cap bytes, terminated. A text has no NUL. -2
 * when it is there under that name but unusable, -1 when it is not. */
static int read_whole(const char *path, const char *name, char *out, size_t cap, bool text)
{
    os_entry_t e;
    if (!os_look(path, &e) || e.folder || strcasecmp(e.name, name))
        return -1;
    if (!e.size || e.size >= cap)
        return -2;
    os_file_t *f = os_open(path, OS_READ);
    if (!f)
        return -2;
    size_t n = os_read(f, out, e.size);
    bool ok = os_close(f) && n == e.size && !(text && memchr(out, 0, n));
    if (!ok) {
        wipe(out, cap);
        return -2;
    }
    out[n] = 0;
    return (int)n;
}

static int load(const char *file, char *out, size_t cap, bool text)
{
    if (!file || !out || !cap || strpbrk(file, "/\\:") || strlen(file) > 20)
        return -1;
    char path[40];
    snprintf(path, sizeof path, "/accounts/%s", file);
    enter();
    int r = folder(false) ? read_whole(path, file, out, cap, text) : -1;
    leave();
    return r;
}

/* A save cut between its two renames leaves the text only in the .bak, and
 * the next save brings it back first. */
int profile_load(const char *file, char *out, size_t cap)
{
    int n = load(file, out, cap, true);
    size_t name = n == -1 && volume_live() ? strcspn(file, ".") : 0;
    if (name && !strcmp(file + name, ".ini") && name <= 15) {
        char old[20];
        snprintf(old, sizeof old, "%.*s.bak", (int)name, file);
        n = load(old, out, cap, true);
    }
    return n;
}

static bool write_whole(const char *path, const char *contents, size_t size)
{
    os_file_t *f = os_open(path, OS_WRITE);
    if (!f)
        return false;
    bool ok = os_write(f, contents, size);
    return os_close(f) && ok;
}

/* Commit a complete profile or keep the old one, in the release's order:
 * a leftover .bak from a cut save comes back first, the new text goes
 * into .tmp, the old file steps aside to .bak, .tmp takes its name and
 * only then .bak goes. No bytes remove the profile. */
static bool replace(const char *name, const char *const ends[3], const char *contents, size_t size)
{
    char final[40], tmp[40], old[40];
    snprintf(final, sizeof final, "/accounts/%.15s.%s", name, ends[0]);
    snprintf(tmp, sizeof tmp, "/accounts/%.15s.%s", name, ends[1]);
    snprintf(old, sizeof old, "/accounts/%.15s.%s", name, ends[2]);
    enter();
    bool ok = folder(size);
    if (!ok && !size && os_error() == OS_NOT_FOUND) {
        leave();
        return true; /* Not even a folder with something to take away. */
    }
    if (ok && exists(old) && !exists(final))
        ok = os_rename(old, final);
    if (ok && exists(old))
        ok = os_remove(old);
    if (ok && exists(tmp))
        ok = os_remove(tmp);
    if (ok && size)
        ok = write_whole(tmp, contents, size);
    bool existed = ok && exists(final);
    if (existed)
        ok = os_rename(final, old);
    if (ok && size) {
        ok = os_rename(tmp, final);
        if (!ok && existed)
            os_rename(old, final);
    }
    if (ok && existed)
        ok = os_remove(old);
    if (!ok)
        os_remove(tmp);
    leave();
    return ok;
}

bool profile_store(const char *id, const char *contents)
{
    static const char *const ends[3] = {"ini", "tmp", "bak"};
    if (!direct_app(id) || !contents)
        return false;
    char name[9];
    snprintf(name, sizeof name, "%.8s", id);
    return replace(name, ends, contents, strlen(contents));
}

/* ---- Docker's CA, client certificate and key of each profile ---- */

/* dockN.ca, .crt and .key go with place N of the list. The owner copies them
 * here or sends them through the Portal, and network.c reads them. A file is
 * written as replace() does, with two endings of its own. Only accounts_drop
 * has awayN.*. */
enum { NOW, NEXT, OLD, AWAY, STAGES };
static const char *const ends_of[DOCKER_KINDS][3] = {{"ca", "can", "cao"}, {"crt", "crn", "cro"}, {"key", "ken", "keo"}};

typedef struct {
    uint32_t there[STAGES], fits; /* A bit for each file, see docker_bit. */
} docker_files_t;

static void docker_path(char path[40], int stage, unsigned n, unsigned kind)
{
    snprintf(path, 40, "/accounts/%s%u.%s", stage == AWAY ? "away" : "dock", n, ends_of[kind][stage == AWAY ? 0 : stage]);
}

/* What there is, in one look through the folder. False when that failed. */
static bool docker_look(docker_files_t *files)
{
    os_entry_t e;
    *files = (docker_files_t){0};
    if (!folder(false))
        return os_error() == OS_NOT_FOUND;
    os_folder_t *f = os_folder_open("/accounts");
    while (f && os_folder_next(f, &e)) {
        bool away = !strncasecmp(e.name, "away", 4);
        if (e.folder || (!away && strncasecmp(e.name, "dock", 4)) || e.name[4] < '1' || e.name[4] > '0' + PROFILES ||
            e.name[5] != '.')
            continue;
        for (unsigned kind = 0; kind < DOCKER_KINDS; ++kind)
            for (int stage = NOW; stage <= (away ? NOW : OLD); ++stage) {
                if (strcasecmp(e.name + 6, ends_of[kind][stage]))
                    continue;
                uint32_t bit = docker_bit(e.name[4] - '0', kind);
                files->there[away ? AWAY : stage] |= bit;
                if (!away && stage == NOW && e.size && e.size <= DOCKER_PEM)
                    files->fits |= bit;
            }
    }
    bool ok = f && os_error() == OS_OK;
    if (f)
        os_folder_close(f);
    return ok;
}

/* What a power cut left. A file on its way out of a list goes, since nobody
 * knows any more whether the list was saved. An old file comes back when no
 * other took its place. */
static bool docker_tidy(docker_files_t *files)
{
    bool ok = docker_look(files);
    for (unsigned n = 1; ok && n <= PROFILES; ++n)
        for (unsigned kind = 0; ok && kind < DOCKER_KINDS; ++kind) {
            uint32_t bit = docker_bit(n, kind);
            char path[40], now[40];
            docker_path(now, NOW, n, kind);
            for (int stage = NEXT; ok && stage <= AWAY; ++stage) {
                if (!(files->there[stage] & bit))
                    continue;
                docker_path(path, stage, n, kind);
                ok = stage == OLD && !(files->there[NOW] & bit) ? os_rename(path, now) : os_remove(path);
            }
        }
    return ok && docker_look(files);
}

bool accounts_docker(void)
{
    docker_files_t files;
    enter();
    docker_look(&files);
    leave();
    return files.there[NOW];
}

bool accounts_keys(uint32_t *there)
{
    docker_files_t files;
    enter();
    bool ok = docker_tidy(&files) || docker_look(&files);
    leave();
    *there = files.fits;
    return ok;
}

bool accounts_key(unsigned n, unsigned kind, const char *pem, size_t size)
{
    char name[6];
    docker_files_t files;
    snprintf(name, sizeof name, "dock%u", n);
    enter();
    bool ok = docker_tidy(&files);
    leave();
    return ok && replace(name, ends_of[kind], pem, size);
}

/* Profile `n` and all after it leave their places in the list. */
static bool docker_aside(const docker_files_t *files, unsigned n, bool back)
{
    bool ok = true;
    for (unsigned q = n; q <= PROFILES && (ok || back); ++q)
        for (unsigned kind = 0; kind < DOCKER_KINDS && (ok || back); ++kind) {
            char place[40], away[40];
            if (!(files->there[back ? AWAY : NOW] & docker_bit(q, kind)))
                continue;
            docker_path(place, NOW, q, kind);
            docker_path(away, AWAY, q, kind);
            ok &= back ? os_rename(away, place) : os_rename(place, away);
        }
    return ok;
}

/* The start of the n-th profile in the text, or its end. */
static char *docker_block(char *text, unsigned n)
{
    char *p = text;
    while (*p) {
        size_t size = strcspn(p, "\n"), bare = size - (size && p[size - 1] == '\r');
        if (bare == 9 && !memcmp(p, "[profile]", 9) && !--n)
            break;
        p += size + (p[size] == '\n');
    }
    return p;
}

int accounts_drop(unsigned n, char *text, char *check, size_t cap)
{
    docker_files_t files;
    if (profile_load("docker.ini", text, cap) < 0)
        return OS_DENIED;
    char *from = docker_block(text, n), *to = docker_block(text, n + 1);
    if (!*from)
        return OS_DENIED;
    bool last = n == 1 && !*to;
    memmove(from, to, strlen(to) + 1);
    if (last)
        *text = 0; /* Not even a comment stays of an empty list. */

    enter();
    bool ok = docker_tidy(&files);
    bool aside = ok && docker_aside(&files, n, false);
    leave();
    if (!ok)
        return OS_FAILED_REQUEST;
    bool saved = aside && profile_store("docker", text);
    if (!saved) {
        /* The new list may be there all the same. When nobody can tell, the
         * files stay out of the way of both. */
        int have = aside ? profile_load("docker.ini", check, cap) : 0;
        if (aside && have >= 0)
            saved = !strcmp(check, text);
        else if (aside)
            saved = have == -1 && last && volume_live();
        if (!saved) {
            enter();
            if ((!aside || have >= 0) && docker_look(&files))
                docker_aside(&files, n, true);
            leave();
            return OS_FAILED_REQUEST;
        }
    }
    /* The list is new, and what cannot move now is only missing. */
    enter();
    if (docker_look(&files))
        for (unsigned q = n; q <= PROFILES; ++q)
            for (unsigned kind = 0; kind < DOCKER_KINDS; ++kind) {
                char place[40], away[40];
                if (!(files.there[AWAY] & docker_bit(q, kind)))
                    continue;
                docker_path(away, AWAY, q, kind);
                docker_path(place, NOW, q - 1, kind);
                if (q == n)
                    os_remove(away);
                else
                    os_rename(away, place);
            }
    leave();
    return 0;
}

/* ---- The keys for SSH logins ---- */

/* sshN.key has the 32 bytes of the private key and the public one after
 * them. N is no place in the list, as Docker's is: an account says
 * "key=N <public key>", and a file with another public key is not its own.
 * So no change of the list can lead an account to the key of another. A new
 * key gets a free N, and the list that names it comes after, in one piece. */
static const char *const ssh_ends[3] = {"key", "ken", "keo"};

static bool ssh_path(char path[40], unsigned n)
{
    snprintf(path, 40, "/accounts/ssh%u.key", n);
    return n >= 1 && n <= SSH_KEY_SLOTS;
}

/* The slot that a name such as ssh12.key has, with its ending, or 0. */
static unsigned ssh_slot(const char *name, int *end)
{
    unsigned n = 0;
    if (strncasecmp(name, "ssh", 3) || name[3] < '1' || name[3] > '9')
        return 0;
    for (name += 3; *name >= '0' && *name <= '9' && n <= SSH_KEY_SLOTS; ++name)
        n = n * 10 + (unsigned)(*name - '0');
    for (*end = 0; *end < 3; ++*end)
        if (n <= SSH_KEY_SLOTS && *name == '.' && !strcasecmp(name + 1, ssh_ends[*end]))
            return n;
    return 0;
}

/* The files that are there by their ending, a bit for each slot. */
static bool ssh_look(uint32_t there[3])
{
    os_entry_t e;
    memset(there, 0, 3 * sizeof *there);
    if (!folder(false))
        return os_error() == OS_NOT_FOUND;
    os_folder_t *f = os_folder_open("/accounts");
    while (f && os_folder_next(f, &e)) {
        int end;
        unsigned n = e.folder ? 0 : ssh_slot(e.name, &end);
        if (n)
            there[end] |= 1u << n;
    }
    bool ok = f && os_error() == OS_OK;
    if (f)
        os_folder_close(f);
    return ok;
}

unsigned accounts_ssh_put(const uint8_t key[SSH_KEY])
{
    uint32_t there[3];
    enter();
    bool ok = ssh_look(there);
    leave();
    for (unsigned n = 1; ok && n <= SSH_KEY_SLOTS; ++n)
        if (!((there[0] | there[1] | there[2]) & 1u << n)) {
            char name[6];
            snprintf(name, sizeof name, "ssh%u", n);
            return replace(name, ssh_ends, (const char *)key, SSH_KEY) ? n : 0;
        }
    return 0;
}

bool accounts_ssh_load(unsigned n, const uint8_t public[32], uint8_t key[SSH_KEY])
{
    char path[40];
    enter();
    os_entry_t e;
    os_file_t *f = ssh_path(path, n) && folder(false) && os_look(path, &e) && !e.folder && e.size == SSH_KEY ? os_open(path, OS_READ) : NULL;
    bool ok = f && os_read(f, key, SSH_KEY) == SSH_KEY;
    if (f)
        ok = os_close(f) && ok;
    leave();
    ok = ok && !memcmp(key + 32, public, 32);
    if (!ok)
        wipe(key, SSH_KEY);
    return ok;
}

bool accounts_ssh_tidy(char *text, size_t cap)
{
    uint32_t named = 0, there[3];
    int n = text ? profile_load("ssh.ini", text, cap) : 0;
    /* Without the list nobody knows whose they are. */
    if (n < 0 && (n != -1 || !volume_live()))
        return false;
    for (const char *p = n > 0 ? text : ""; *p; p += strcspn(p, "\n"), p += *p == '\n')
        if (!strncmp(p, "key=", 4)) {
            uint8_t public[32];
            named |= 1u << ssh_key_named(p + 4, public);
        }
    if (text)
        wipe(text, cap);
    enter();
    bool ok = ssh_look(there);
    for (unsigned slot = 1; ok && slot <= SSH_KEY_SLOTS; ++slot)
        for (int end = 0; ok && end < 3; ++end) {
            char path[40];
            if (!(there[end] & 1u << slot) || (!end && named & 1u << slot))
                continue;
            snprintf(path, sizeof path, "/accounts/ssh%u.%s", slot, ssh_ends[end]);
            ok = os_remove(path);
        }
    leave();
    return ok;
}

/* ---- What the owner gave an app that declares its hosts (access.h) ---- */

/* The name of an app's file. The id alone is enough while the launch gate
 * lets only official packages run, whose ids are unique. A package from
 * another source needs its source in this name before it may run. */
static bool named(const char *id, const char *end, char file[20])
{
    size_t n = id ? strlen(id) : 0;
    if (!n || n > 15 || strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-") != n)
        return false;
    snprintf(file, 20, "%s.%s", id, end);
    return true;
}

int access_load(const char *id, char *out, size_t cap)
{
    char file[20];
    if (!named(id, "net", file))
        return -1;
    int n = load(file, out, cap, true);
    /* A save cut between its two renames leaves the text only here, and the
     * next save brings it back first. */
    if (n == -1 && volume_live() && named(id, "old", file))
        n = load(file, out, cap, true);
    /* A failed read lets go of the card. */
    return n < 0 && !volume_live() ? ACCESS_NO_CARD : n;
}

bool access_store(const char *id, const char *contents)
{
    static const char *const ends[3] = {"net", "new", "old"};
    char file[20];
    return named(id, "net", file) && contents && strlen(contents) < RULES_ACCOUNT &&
           replace(id, ends, contents, strlen(contents));
}

int access_had(const char *id, char *out, size_t cap)
{
    char file[20];
    return named(id, "had", file) ? load(file, out, cap, false) : -1;
}

bool access_keep(const char *id, const char *section, size_t size)
{
    static const char *const ends[3] = {"had", "hnw", "hol"};
    char file[20];
    return named(id, "had", file) && size <= RULES_SECTION && replace(id, ends, section, size);
}

/* Line by line, so that it needs no part of the page: a job may have it. */
bool access_field(const char *id, const char *digest, const char *field, char *out, size_t cap)
{
    char file[20], path[40], line[RULES_FIELD + 2 + RULES_VALUE + 1];
    if (!named(id, "net", file))
        return false;
    snprintf(path, sizeof path, "/accounts/%s", file);
    enter();
    bool there = folder(false);
    /* As in access_load, after a save that was cut. */
    if (there && !exists(path) && named(id, "old", file))
        snprintf(path, sizeof path, "/accounts/%s", file);
    os_file_t *f = there && exists(path) ? os_open(path, OS_READ) : NULL;
    bool found = false;
    size_t have = 0, got = 0;
    for (bool agreed = false; f;) {
        char *end = memchr(line, '\n', have);
        if (!end) {
            got = have < sizeof line ? os_read(f, line + have, sizeof line - have) : 0;
            if (!got)
                break;
            have += got;
            continue;
        }
        size_t n = (size_t)(end - line), size = 0;
        bool secret = false;
        if (!agreed && !(agreed = rules_agreed_line(line, n, digest)))
            break;
        const char *value = rules_line(line, n, field, strlen(field), &size, &secret);
        if (value) {
            found = !secret && size < cap && !memchr(value, 0, size);
            if (found) {
                memcpy(out, value, size);
                out[size] = 0;
            }
            break;
        }
        have -= n + 1;
        memmove(line, end + 1, have);
    }
    if (f)
        os_close(f);
    leave();
    wipe(line, sizeof line);
    return found;
}

/* The release's fixed VPN profiles (components/vpn/vpn.h): the byte
 * count, 0 when missing, -1 when unusable or longer than limit. */
int vpn_read_profile(vpn_mode_t mode, char *out, unsigned limit)
{
    if (!out || !limit || mode == VPN_TAILSCALE)
        return -1;
    const char *path = mode == VPN_WIREGUARD ? "/vpn/wg0.conf" : "/vpn/client.ovpn";
    enter();
    os_entry_t e;
    int r = -1;
    if (os_look("/vpn", &e) && e.folder && !strcasecmp(e.name, "vpn"))
        r = read_whole(path, path + 5, out, (size_t)limit + 1, true);
    leave();
    return r == -1 ? 0 : r == -2 ? -1 : r;
}

bool files_chat(char *out, size_t capacity)
{
    if (!out || !capacity)
        return false;
    enter();
    int n = read_whole("/chat.txt", "chat.txt", out, capacity, true);
    leave();
    return n > 0;
}
