/* Only a package with the Store spelling, its own id and its own checksum may
 * be replaced. The CRC in the name also makes two builds distinct to the shelf,
 * even at the same size within a FAT timestamp. */
#include "system/store_card.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "files.h"
#include "system/catalog.h"

#define ROOT "/apps/"
enum { PATH_BYTES = 48, CRC_FROM = offsetof(os_package_t, api) };

static bool valid(const char *id)
{
    return id && *id && strnlen(id, 16) < 16 &&
           !id[strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-")];
}

static void path_for(char *out, const char *id, uint32_t crc)
{
    snprintf(out, PATH_BYTES, ROOT "sumi-%.15s-%08lx.app", id, (unsigned long)crc);
}

bool store_card_name(const char *name, const char *id, uint32_t crc)
{
    char path[PATH_BYTES];
    if (!name || !valid(id))
        return false;
    path_for(path, id, crc);
    return !strcmp(name, path + sizeof ROOT - 1);
}

/* Read only the first sector of each candidate for the list. Before deleting or
 * publishing, read the whole file under the lock and check its contents. */
static store_card_info_t inspect(const char *path, const char *id, bool full,
                                 store_card_verify_t verify, void *arg, uint16_t api)
{
    store_card_info_t info = {.state = STORE_CARD_ERROR};
    uint32_t size;
    void *f = files_store_open(path, false, &size);
    if (!f)
        return info;
    os_package_t *p = malloc(CATALOG_SECTOR);
    uint32_t n = size < CATALOG_SECTOR ? size : CATALOG_SECTOR;
    if (!p || !files_store_read(f, p, n))
        goto end;
    info.state = STORE_CARD_FOREIGN;
    if (catalog_check(p, size, n) || p->size != size || strcmp(p->id, id) ||
        (verify && p->api != api))
        goto end;
    info.size = size;
    info.crc = p->crc;
    memcpy(info.version, p->version, sizeof info.version);
    if (full) {
        uint32_t crc = catalog_crc(0, (uint8_t *)p + CRC_FROM, n - CRC_FROM);
        for (uint32_t done = n;; done += n) {
            if (verify && !verify(arg, p, n))
                goto end;
            if (done == size)
                break;
            n = size - done < CATALOG_SECTOR ? size - done : CATALOG_SECTOR;
            if (!files_store_read(f, p, n)) {
                info.state = STORE_CARD_ERROR;
                goto end;
            }
            crc = catalog_crc(crc, p, n);
        }
        if (crc != info.crc || (verify && !verify(arg, NULL, 0)))
            goto end;
    }
    info.state = STORE_CARD_OWNED;
end:
    free(p);
    if (!files_store_close(f, true))
        info.state = STORE_CARD_ERROR;
    return info;
}

typedef struct {
    const link_app_t *apps;
    int count;
    store_card_info_t *out;
    const char *one; /* Recheck one id in full just before a change. */
} search_t;

static void visit(void *arg, const char *name)
{
    search_t *s = arg;
    size_t n = strlen(name);
    if (n < 19 || n > 33 || strncasecmp(name, "sumi-", 5) ||
        name[n - 13] != '-' || strcasecmp(name + n - 4, ".app"))
        return;
    for (int i = 0; i < s->count; i++) {
        const char *id = s->one ? s->one : s->apps[i].id;
        if (!valid(id) || strlen(id) != n - 18 || strncasecmp(name + 5, id, n - 18))
            continue;
        store_card_info_t *info = &s->out[i];
        if (info->state != STORE_CARD_MISSING ||
            strspn(name + n - 12, "0123456789abcdef") != 8) {
            info->state = STORE_CARD_FOREIGN; /* Ambiguous ownership. */
            return;
        }
        char path[PATH_BYTES];
        snprintf(path, sizeof path, ROOT "%.33s", name);
        *info = inspect(path, id, s->one != NULL, NULL, NULL, 0);
        if (info->state == STORE_CARD_OWNED && !store_card_name(name, id, info->crc))
            info->state = STORE_CARD_FOREIGN;
        return;
    }
}

bool store_card_list(const link_app_t *apps, int count, store_card_info_t *out)
{
    uint32_t mount = 0, card = 0;
    os_error_t status = files_store_enter(&mount, &card);
    if (status == OS_NO_CARD)
        return false;
    for (int i = 0; i < count; i++)
        out[i] = (store_card_info_t){.state = STORE_CARD_MISSING};
    search_t s = {apps, count, out, NULL};
    bool ok = status == OS_OK && files_store_list(visit, &s);
    if (status == OS_OK)
        files_store_leave();
    for (int i = 0; i < count; i++) {
        out[i].card = card;
        if (!ok || !valid(apps[i].id))
            out[i].state = STORE_CARD_ERROR;
    }
    return true;
}

static bool unchanged(const char *id, const store_card_info_t *old)
{
    store_card_info_t info = {.state = STORE_CARD_MISSING};
    search_t s = {NULL, 1, &info, id};
    return files_store_list(visit, &s) && info.state == old->state &&
           (info.state == STORE_CARD_MISSING ||
            (info.state == STORE_CARD_OWNED && info.size == old->size &&
             info.crc == old->crc && !strcmp(info.version, old->version)));
}

bool store_card_remove(const char *id, const store_card_info_t *old)
{
    uint32_t mount = 0, card;
    if (!valid(id) || !old || old->state != STORE_CARD_OWNED ||
        files_store_enter(&mount, &card) != OS_OK)
        return false;
    char path[PATH_BYTES];
    path_for(path, id, old->crc);
    bool ok = old->card == card && unchanged(id, old) && files_store_remove(path);
    files_store_leave();
    return ok;
}

bool store_card_start(store_card_t *ctx, const link_app_t *app, const store_card_info_t *old)
{
    *ctx = (store_card_t){.app = app};
    uint32_t card;
    if (!app || !valid(app->id) || !app->api || !*app->version ||
        !memchr(app->version, 0, sizeof app->version) || app->size < CATALOG_HEADER_MIN ||
        app->size > CATALOG_PAGES_MAX * OS_APP_PAGE || !old ||
        files_store_enter(&ctx->mount, &card) != OS_OK)
        return false;
    if (card == old->card && unchanged(app->id, old) && files_store_folder()) {
        ctx->old = *old;
        /* An interruption can leave a temporary file. Never reuse or tidy
         * a name that this transaction did not itself create. */
        for (unsigned i = 0; i < 16; i++) {
            snprintf(ctx->temp, sizeof ctx->temp, ROOT "sumi-%.15s-%x.tmp", app->id, i);
            ctx->file = files_store_open(ctx->temp, true, NULL);
            if (ctx->file || !files_store_exists(ctx->temp))
                break;
        }
    }
    files_store_leave();
    return ctx->file != NULL;
}

bool store_card_piece(store_card_t *ctx, const void *bytes, size_t size)
{
    if (!ctx->file)
        return false;
    uint32_t card;
    if (bytes && size <= ctx->app->size - ctx->done &&
        files_store_enter(&ctx->mount, &card) == OS_OK) {
        bool ok = files_store_write(ctx->file, bytes, size);
        files_store_leave();
        if (ok) {
            ctx->done += size;
            return true;
        }
    }
    store_card_cancel(ctx);
    return false;
}

static bool publish(store_card_t *ctx, store_card_verify_t verify, void *arg)
{
    const link_app_t *a = ctx->app;
    store_card_info_t info = inspect(ctx->temp, a->id, true, verify, arg, a->api);
    if (info.state != STORE_CARD_OWNED || info.size != a->size ||
        strcmp(info.version, a->version) || !unchanged(a->id, &ctx->old))
        return false;
    char path[PATH_BYTES];
    path_for(path, a->id, info.crc);
    if (!files_store_move(ctx->temp, path))
        return false;
    ctx->crc = info.crc;
    /* Publication has committed. If cleanup fails, keep both. A subsequent
     * lookup refuses to modify either until the ambiguity is resolved. */
    if (ctx->old.state == STORE_CARD_OWNED) {
        path_for(path, a->id, ctx->old.crc);
        files_store_remove(path);
    }
    return true;
}

bool store_card_finish(store_card_t *ctx, store_card_verify_t verify, void *arg)
{
    if (!ctx->file)
        return false;
    uint32_t card;
    bool mounted = files_store_enter(&ctx->mount, &card) == OS_OK;
    bool sealed = mounted ? files_store_seal(ctx->file, ctx->temp)
                          : files_store_close(ctx->file, false);
    ctx->file = NULL;
    if (!mounted)
        return false;
    bool ok = sealed && verify && ctx->done == ctx->app->size && publish(ctx, verify, arg);
    if (sealed && !ok)
        files_store_remove(ctx->temp);
    files_store_leave();
    return ok;
}

void store_card_cancel(store_card_t *ctx)
{
    store_card_finish(ctx, NULL, NULL);
}
