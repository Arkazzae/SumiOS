/* The system's private files on the card, as the release keeps them
 * (components/system/src/direct/card.c and files.c), on the native FAT:
 *
 * - /accounts/<app>.ini and Docker's dockN.* for the direct services,
 *   read by profile_load and replaced whole by profile_store;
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

static void leave(void)
{
    volume_private = false;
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

int profile_load(const char *file, char *out, size_t cap)
{
    return load(file, out, cap, true);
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

/* Docker's CA, client certificate and key of each profile. The owner puts
 * them here, and the system only reads them (network.c). */
bool accounts_docker(void)
{
    bool found = false;
    os_entry_t e;
    enter();
    os_folder_t *f = folder(false) ? os_folder_open("/accounts") : NULL;
    while (f && !found && os_folder_next(f, &e))
        found = !e.folder && !strncasecmp(e.name, "dock", 4) && e.name[4] > '0' && e.name[4] <= '0' + PROFILES &&
                (!strcasecmp(e.name + 5, ".ca") || !strcasecmp(e.name + 5, ".crt") || !strcasecmp(e.name + 5, ".key"));
    if (f)
        os_folder_close(f);
    leave();
    return found;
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
