/* The system's private files on the card, as the release keeps them
 * (components/system/src/direct/card.c and files.c), on the native FAT:
 *
 * - /accounts/<app>.ini and Docker's dockN.* for the direct services,
 *   read by profile_load and replaced whole by profile_store;
 * - /chat.txt for Chat, read by files_chat.
 *
 * App file calls never reach these paths (card/volume.c hides them). The
 * calls here open the card's private mode for their own synchronous work
 * only and never park, so no app call runs in between. A file is found
 * only under its exact name, ignoring case, as the release requires. Each
 * call uses one of the four file handles the open app shares and leaves
 * os_error() as it was. */
#include "direct.h"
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

/* A whole file of fewer than cap bytes with no NUL, terminated. -2 when
 * it is there under that name but unusable, -1 when it is not. */
static int read_whole(const char *path, const char *name, char *out, size_t cap)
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
    bool ok = os_close(f) && n == e.size && !memchr(out, 0, n);
    if (!ok) {
        wipe(out, cap);
        return -2;
    }
    out[n] = 0;
    return (int)n;
}

int profile_load(const char *file, char *out, size_t cap)
{
    if (!file || !out || !cap || strpbrk(file, "/\\:") || strlen(file) > 20)
        return -1;
    char path[40];
    snprintf(path, sizeof path, "/accounts/%s", file);
    enter();
    int r = folder(false) ? read_whole(path, file, out, cap) : -1;
    leave();
    return r;
}

static bool write_whole(const char *path, const char *contents)
{
    os_file_t *f = os_open(path, OS_WRITE);
    if (!f)
        return false;
    bool ok = os_write(f, contents, strlen(contents));
    return os_close(f) && ok;
}

/* Commit a complete profile or keep the old one, in the release's order:
 * a leftover .bak from a cut save comes back first, the new text goes
 * into .tmp, the old file steps aside to .bak, .tmp takes its name and
 * only then .bak goes. An empty text removes the profile. */
bool profile_store(const char *id, const char *contents)
{
    if (!direct_app(id) || !contents)
        return false;
    char final[40], tmp[40], old[40];
    snprintf(final, sizeof final, "/accounts/%.8s.ini", id);
    snprintf(tmp, sizeof tmp, "/accounts/%.8s.tmp", id);
    snprintf(old, sizeof old, "/accounts/%.8s.bak", id);
    enter();
    bool ok = folder(true);
    if (ok && exists(old) && !exists(final))
        ok = os_rename(old, final);
    if (ok && exists(old))
        ok = os_remove(old);
    if (ok && exists(tmp))
        ok = os_remove(tmp);
    if (ok && *contents)
        ok = write_whole(tmp, contents);
    bool existed = ok && exists(final);
    if (existed)
        ok = os_rename(final, old);
    if (ok && *contents) {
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
        r = read_whole(path, path + 5, out, (size_t)limit + 1);
    leave();
    return r == -1 ? 0 : r == -2 ? -1 : r;
}

bool files_chat(char *out, size_t capacity)
{
    if (!out || !capacity)
        return false;
    enter();
    int n = read_whole("/chat.txt", "chat.txt", out, capacity);
    leave();
    return n > 0;
}
