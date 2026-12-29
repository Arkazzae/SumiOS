/* One installer for the Portal and the device. See install.h. */
#include "install.h"
#include "../notify.h"
#include "../svc/settings.h"
#include "sumios/system.h"
#include <stdio.h>
#include <string.h>

#define FOLDER "/apps"

/* --- What is there --- */

static void path_of(char path[LIBRARY_NAME_MAX + 7], const char *name)
{
    snprintf(path, LIBRARY_NAME_MAX + 7, FOLDER "/%s", name);
}

/* The Store's own spelling: the id and the checksum of the package. */
static void own_name(char name[LIBRARY_NAME_MAX + 1], const char *id, uint32_t crc)
{
    snprintf(name, LIBRARY_NAME_MAX + 1, "sumi-%s-%08x.app", id, (unsigned)crc);
}

const os_package_t *s3_install_flash(const char *id)
{
    const os_package_t *p;
    for (unsigned page = 0; (p = s3_apps_next(&page));)
        if (!strcmp(p->id, id))
            break;
    return p;
}

static s3_install_why_t reason(s3_apps_open_t why)
{
    switch (why) {
    case S3_APPS_READY: return S3_INSTALL_OK;
    case S3_APPS_FULL: return S3_INSTALL_NO_ROOM;
    case S3_APPS_GONE: return S3_INSTALL_DAMAGED;
    case S3_APPS_TOO_NEW: return S3_INSTALL_TOO_NEW;
    case S3_APPS_TOO_OLD: return S3_INSTALL_TOO_OLD;
    default: return S3_INSTALL_UNKNOWN;
    }
}

bool s3_install_head(s3_install_room_t *r, os_file_t *file, uint32_t size)
{
    uint32_t n = size < sizeof r->bytes ? size : sizeof r->bytes;
    return os_read(file, r->bytes, n) == n && !catalog_check(&r->head, size, n) && r->head.size == size;
}

/* A file with the Store's name that the launcher has not seen yet, as after
 * an install. */
static void look_for(s3_install_room_t *r, const char *id, s3_installed_t *it)
{
    char own[24];
    const size_t n = snprintf(own, sizeof own, "sumi-%s-", id);
    os_folder_t *folder = os_folder_open(FOLDER);
    while (folder && !it->file.name[0] && os_folder_next(folder, &r->entry)) {
        const char *name = r->entry.name;
        if (r->entry.folder || strlen(name) != n + 12 || strncmp(name, own, n) ||
            strspn(name + n, "0123456789abcdef") != 8 || strcmp(name + n + 8, ".app"))
            continue;
        memcpy(it->file.name, name, n + 13);
        it->file.size = r->entry.size;
    }
    if (folder)
        os_folder_close(folder);
}

/* Reads the start of its file, `known` with the checksum it had. As in the
 * release, the Store takes away only a file with its own spelling and the
 * checksum of the package in its name. */
static void inspect(s3_install_room_t *r, const char *id, s3_installed_t *it, bool known)
{
    char path[LIBRARY_NAME_MAX + 7], own[LIBRARY_NAME_MAX + 1];
    path_of(path, it->file.name);
    os_file_t *file = os_open(path, OS_READ);
    if (!file) {
        it->error = os_error() != OS_NOT_FOUND;
        if (!it->error)
            it->file.name[0] = 0;
        return;
    }
    bool same = s3_install_head(r, file, it->file.size) && !strcmp(r->head.id, id) &&
                (!known || r->head.crc == it->file.crc);
    os_close(file);
    if (same)
        it->file.crc = r->head.crc;
    own_name(own, id, it->file.crc);
    it->foreign = !same || strcmp(own, it->file.name);
    if (!same)
        return;
    if (!it->flash || catalog_compare(r->head.version, it->version) > 0) { /* The one that opens. */
        it->api = r->head.api;
        it->size = r->head.size;
        memcpy(it->version, r->head.version, sizeof it->version);
    }
    if (!it->name) {
        snprintf(r->name, sizeof r->name, "%s", catalog_name(&r->head, os_language()));
        it->name = r->name;
    }
}

/* The list knows the card as it was when the launcher last looked, so the
 * file is read again. */
bool s3_install_find(s3_install_room_t *r, const char *id, s3_installed_t *it)
{
    *it = (s3_installed_t){.flash = s3_install_flash(id)};
    s3_apps_lend(r->library);
    int k = s3_apps_find(id);
    if (k >= 0) {
        it->name = s3_apps_app(k, os_language()).name;
        if (!s3_apps_file(k, &it->file))
            it->file.name[0] = 0;
    }
    s3_apps_lend(NULL);
    if (it->flash) {
        it->outside = s3_apps_outside(it->flash);
        it->api = it->flash->api;
        it->size = it->flash->size;
        memcpy(it->version, it->flash->version, sizeof it->version);
    }
    if (it->file.name[0])
        inspect(r, id, it, true);
    if (!it->file.name[0]) {
        look_for(r, id, it);
        if (it->file.name[0])
            inspect(r, id, it, false);
    }
    return it->flash || it->file.name[0];
}

/* --- Removing --- */

bool s3_install_absent(const char *id, const s3_installed_t *it)
{
    return (it->error || settings_files(id, it->flash)) && !s3_card_here() && os_error() == OS_NO_CARD;
}

/* Until it is gone it may not connect if the owner took that back. */
s3_install_why_t s3_install_remove(const char *id, const s3_installed_t *it)
{
    if (!settings_forget(id, it->flash))
        return S3_INSTALL_CARD_ERROR;
    if (it->file.name[0]) {
        char path[LIBRARY_NAME_MAX + 7];
        os_entry_t e;
        path_of(path, it->file.name);
        if (!os_remove(path) && (os_look(path, &e) || os_error() != OS_NOT_FOUND))
            return S3_INSTALL_CARD_ERROR;
    }
    if (it->flash && !s3_apps_remove(id))
        return S3_INSTALL_WRITE;
    settings_gone(id);
    s3_notify_gone(id);
    return S3_INSTALL_OK;
}

/* --- A package in pieces --- */

s3_install_why_t s3_install_begin(s3_install_room_t *r, s3_install_t *in, os_file_t **file,
                                  const official_entry_t *e, const s3_installed_t *it, bool card)
{
    *file = NULL;
    *in = (s3_install_t){.size = e->size};
    memcpy(in->sha256, e->sha256, sizeof in->sha256);
    memcpy(in->id, e->id, sizeof in->id);
    memcpy(in->version, e->version, sizeof in->version);
    if (!card) {
        s3_apps_lend(r->library);
        s3_apps_open_t why = s3_apps_add_begin(&in->add, in->id, in->size);
        s3_apps_lend(NULL);
        return reason(why);
    }
    uint32_t free, total;
    if (volume_space(&free, &total) && in->size > (uint64_t)free * 1024)
        return S3_INSTALL_CARD_FULL;
    if (!(*file = s3_temp_open()))
        return S3_INSTALL_CARD_ERROR;
    in->old = it->file.name[0] ? it->file.crc : 0;
    s3_sha256_begin(&in->add.hash);
    return S3_INSTALL_OK;
}

/* Whether the package names itself as the list does and can run here. The
 * SHA-256 would tell in the end, but a new interface is no damage, and what is
 * wrong from the start need not come whole. */
static s3_install_why_t begins(const os_package_t *p, const s3_install_t *in)
{
    if (p->magic != OS_PACKAGE_MAGIC || p->format != OS_PACKAGE_FORMAT || p->size != in->size ||
        strncmp(p->id, in->id, sizeof p->id) || strncmp(p->version, in->version, sizeof p->version))
        return S3_INSTALL_DAMAGED;
    return reason(s3_apps_runs(p));
}

s3_install_why_t s3_install_piece(s3_install_room_t *r, s3_install_t *in, os_file_t *file, uint32_t n)
{
    if (n > in->size - in->done || (!in->done && n < sizeof r->head))
        return S3_INSTALL_DAMAGED;
    s3_install_why_t why = in->done ? S3_INSTALL_OK : begins(&r->head, in);
    if (why)
        return why;
    if (file) {
        s3_sha256_add(&in->add.hash, r->bytes, n);
        if (!os_write(file, r->bytes, n))
            return S3_INSTALL_CARD_ERROR;
    } else if (!s3_apps_add(&in->add, r->bytes, n)) {
        return S3_INSTALL_WRITE;
    }
    in->done += n;
    return S3_INSTALL_OK;
}

/* The file gets its name, and the one it replaces goes. In between the card
 * has both, and the newer one opens. */
static s3_install_why_t publish(s3_install_room_t *r, const s3_install_t *in, os_file_t **file,
                                char path[LIBRARY_NAME_MAX + 7])
{
    char name[LIBRARY_NAME_MAX + 1];
    uint32_t n = in->size < sizeof r->bytes ? in->size : sizeof r->bytes;
    if (!s3_temp_read(*file, 0, r->bytes, n))
        return S3_INSTALL_CARD_ERROR;
    if (catalog_check(&r->head, in->size, n))
        return S3_INSTALL_DAMAGED;
    if (!os_look(FOLDER, &r->entry) && (os_error() != OS_NOT_FOUND || !os_make_folder(FOLDER)))
        return S3_INSTALL_CARD_ERROR;
    own_name(name, in->id, r->head.crc);
    path_of(path, name);
    os_file_t *whole = *file;
    *file = NULL;
    if (!s3_temp_replace(whole, path)) {
        path[0] = 0;
        return S3_INSTALL_CARD_ERROR;
    }
    if (in->old && in->old != r->head.crc) {
        char before[LIBRARY_NAME_MAX + 7];
        own_name(name, in->id, in->old);
        path_of(before, name);
        os_remove(before);
    }
    return S3_INSTALL_OK;
}

s3_install_why_t s3_install_end(s3_install_room_t *r, s3_install_t *in, os_file_t **file,
                                char path[LIBRARY_NAME_MAX + 7])
{
    path[0] = 0;
    /* Exactly the package that was offered, not another one on the list. */
    uint8_t sha[32];
    s3_sha256_t all = in->add.hash;
    s3_sha256_end(&all, sha);
    if (in->done != in->size || memcmp(sha, in->sha256, sizeof sha))
        return S3_INSTALL_DAMAGED;
    if (*file) {
        s3_install_why_t why = publish(r, in, file, path);
        /* A build from outside would go on opening if its version is newer,
         * or if flash has no room for both. */
        const os_package_t *old = why ? NULL : s3_install_flash(in->id);
        if (old && s3_apps_outside(old))
            s3_apps_remove(in->id);
        return why;
    }
    s3_apps_lend(r->library);
    s3_apps_open_t why = s3_apps_add_end(&in->add);
    s3_apps_lend(NULL);
    return reason(why);
}

/* --- A copy of a file in flash --- */

s3_install_why_t s3_install_copy(s3_install_room_t *r, uint32_t size)
{
    r->size = size;
    r->done = 0;
    s3_apps_lend(r->library);
    s3_apps_open_t why = s3_apps_add_start(&r->add, &r->head, size < sizeof r->bytes ? size : sizeof r->bytes, size);
    s3_apps_lend(NULL);
    return reason(why);
}

uint32_t s3_install_read(s3_install_room_t *r, os_file_t *file)
{
    uint32_t n = r->size - r->done < sizeof r->bytes ? r->size - r->done : sizeof r->bytes;
    return !r->done || os_read(file, r->bytes, n) == n ? n : 0;
}

s3_install_why_t s3_install_step(s3_install_room_t *r, os_file_t *file)
{
    uint32_t n = s3_install_read(r, file);
    if (!n)
        return S3_INSTALL_CARD_ERROR;
    if (!s3_apps_add(&r->add, r->bytes, n))
        return S3_INSTALL_WRITE;
    r->done += n;
    if (r->done < r->size)
        return S3_INSTALL_OK;
    s3_apps_lend(r->library);
    s3_apps_open_t why = s3_apps_add_end(&r->add);
    s3_apps_lend(NULL);
    return reason(why);
}
