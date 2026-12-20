#include "../files.h"
#include "direct.h"
#include "portal/fat_private.h"

static bool folder(const char *path, bool create)
{
    FILINFO info;
    FRESULT r = f_stat(path, &info);
    if (r == FR_NO_FILE && create)
        return f_mkdir(path) == FR_OK;
    return r == FR_OK && (info.fattrib & AM_DIR) && !strcasecmp(info.fname, path + 1);
}

int profile_load(const char *file, char *out, size_t cap)
{
    if (strpbrk(file, "/\\:") || strlen(file) > 20 || !files_portal_enter())
        return -1;
    char path[40];
    snprintf(path, sizeof path, "/accounts/%s", file);
    FILINFO info;
    FIL f;
    UINT n = 0;
    int r = -1;
    if (folder("/accounts", false) && f_stat(path, &info) == FR_OK &&
        !strcasecmp(info.fname, file)) {
        r = -2;
        if (info.fsize && info.fsize < cap && f_open(&f, path, FA_READ) == FR_OK) {
            bool ok =
                f_read(&f, out, info.fsize, &n) == FR_OK && n == info.fsize && !memchr(out, 0, n);
            if (f_close(&f) == FR_OK && ok) {
                out[n] = 0;
                r = (int)n;
            }
            erase_bytes(&f, sizeof f);
        }
    }
    files_portal_leave();
    return r;
}

/* Commit a complete profile or restore the old one. Never expose a temporary
 * account file under a public path, even after a power failure. */
bool profile_store(const char *id, const char *contents)
{
    if (!direct_app(id) || !files_portal_enter())
        return false;
    char final[40], tmp[40], old[40];
    snprintf(final, sizeof final, "/accounts/%.8s.ini", id);
    snprintf(tmp, sizeof tmp, "/accounts/%.8s.tmp", id);
    snprintf(old, sizeof old, "/accounts/%.8s.bak", id);
    bool ok = folder("/accounts", true);
    if (ok && files_store_exists(old) && !files_store_exists(final))
        ok = f_rename(old, final) == FR_OK;
    if (ok && files_store_exists(old))
        ok = f_unlink(old) == FR_OK;
    if (ok && files_store_exists(tmp))
        ok = f_unlink(tmp) == FR_OK;
    if (ok && *contents) {
        FIL f;
        ok = f_open(&f, tmp, FA_WRITE | FA_CREATE_NEW) == FR_OK;
        if (ok) {
            ok = files_store_write(&f, contents, strlen(contents));
            ok = f_close(&f) == FR_OK && ok;
            erase_bytes(&f, sizeof f);
        }
    }
    bool existed = ok && files_store_exists(final);
    if (existed)
        ok = f_rename(final, old) == FR_OK;
    if (ok && *contents) {
        ok = f_rename(tmp, final) == FR_OK;
        if (!ok && existed)
            f_rename(old, final);
    }
    if (ok && existed)
        ok = f_unlink(old) == FR_OK;
    if (!ok)
        f_unlink(tmp);
    files_portal_leave();
    return ok;
}

struct transfer {
    FIL f;
    char dest[144], temp[48];
    uint32_t mount, card;
    bool upload;
};
transfer_t *file_start(const char *name, bool upload, uint32_t size)
{
    transfer_t *t = calloc(1, sizeof *t);
    if (!t)
        return NULL;
    if (files_store_enter(&t->mount, &t->card) != OS_OK) {
        free(t);
        return NULL;
    }
    snprintf(t->dest, sizeof t->dest, "/ftp/%s", name);
    snprintf(t->temp, sizeof t->temp, "/accounts/ftp.part");
    t->upload = upload;
    bool ok = folder("/ftp", true) && public_root(t->dest) == FR_OK;
    if (upload) {
        FILINFO info;
        ok = ok && f_stat(t->dest, &info) == FR_OK && !strcmp(name, info.fname) &&
             info.fsize == size && f_open(&t->f, t->dest, FA_READ) == FR_OK;
    } else {
        ok = ok && !files_store_exists(t->dest) && folder("/accounts", true) &&
             f_open(&t->f, t->temp, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK;
    }
    if (ok)
        files_transferring(true);
    files_store_leave();
    if (!ok) {
        free(t);
        return NULL;
    }
    return t;
}
bool file_piece(transfer_t *t, void *bytes, size_t n)
{
    if (files_store_enter(&t->mount, &t->card) != OS_OK)
        return false;
    bool ok = t->upload ? files_store_read(&t->f, bytes, n) : files_store_write(&t->f, bytes, n);
    files_store_leave();
    return ok;
}
bool file_end(transfer_t *t, bool commit)
{
    if (!t)
        return false;
    bool ok = false;
    if (files_store_enter(&t->mount, &t->card) == OS_OK) {
        ok = f_close(&t->f) == FR_OK && commit;
        if (!t->upload) {
            ok = ok && folder("/ftp", false) && public_root(t->dest) == FR_OK &&
                 files_store_move(t->temp, t->dest);
            if (!ok)
                f_unlink(t->temp);
        }
        files_transferring(false);
        files_store_leave();
    }
    free(t);
    return ok;
}
