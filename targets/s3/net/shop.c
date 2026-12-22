/* The Portal's Store without a network. See shop.h. */
#include "shop.h"
#include "../card/apps.h"
#include "../card/files.h"
#include "../svc/rules.h"
#include "../vault.h"
#include "portal/store.h"
#include "sumios/system.h"
#include <stdio.h>

/* The room. The text comes last and takes what is left. */
typedef struct {
    _Alignas(16) uint8_t library[S3_APPS_STATE];
    portal_store_request_t request;
    os_entry_t entry;
    s3_apps_add_t add;
    char id[16], name[32], version[16], have[16];
    uint32_t token, api, size, done; /* Bytes of the package. */
    bool adding;                     /* Or only checked. */
    uint32_t length;                 /* Of the text. */
    union {
        os_package_t head;
        uint8_t bytes[CATALOG_SECTOR];
        uint8_t account[RULES_ACCOUNT];
    };
    char text[6656];
} shop_room_t;
_Static_assert(sizeof(shop_room_t) <= ROOM, "the Store works in the room");
_Static_assert((int)SHOP_BODY == (int)PORTAL_STORE_BODY, "a command of the Store");

/* An app of the answer. */
typedef struct {
    const char *state, *why, *id; /* The Store's state, and what it is about. */
    uint32_t token;
    const char *offer; /* What can be done with the app, or NULL. */
    const char *name, *version, *have;
    uint32_t size, api;
    bool card, card_error, card_foreign, account, left;
} answer_t;

const uint8_t *shop_text(const uint8_t room[ROOM], uint32_t *size)
{
    const shop_room_t *r = (const void *)room;
    *size = r->length;
    return (const uint8_t *)r->text;
}

static void text(portal_json_t *w, const char *key, const char *value)
{
    portal_json_key(w, key);
    portal_json_string(w, value ? value : "");
}

static void number(portal_json_t *w, const char *key, uint32_t value)
{
    portal_json_key(w, key);
    portal_json_int(w, value);
}

static void flag(portal_json_t *w, const char *key, bool value)
{
    portal_json_key(w, key);
    portal_json_bool(w, value);
}

/* As the full Portal's Store answers. `local` says that what is here can
 * change and that nothing comes from a catalogue. */
static shop_t answer(shop_room_t *r, answer_t a)
{
    portal_json_t w;
    portal_json_start(&w, r->text, sizeof r->text);
    portal_json_object(&w);
    flag(&w, "local", true);
    number(&w, "api", SUMIOS_API);
    text(&w, "state", a.state);
    text(&w, "why", a.why);
    text(&w, "id", a.id);
    number(&w, "token", a.token);
    portal_json_key(&w, "apps");
    portal_json_array(&w);
    if (a.offer) {
        portal_json_object(&w);
        text(&w, "state", a.offer);
        text(&w, "id", a.id);
        text(&w, "name", a.name);
        text(&w, "version", a.version);
        text(&w, "have", a.have);
        number(&w, "api", a.api);
        number(&w, "size", a.size);
        flag(&w, "card", a.card);
        flag(&w, "card_error", a.card_error);
        flag(&w, "card_foreign", a.card_foreign);
        flag(&w, "account", a.account);
        flag(&w, "left", a.left);
        portal_json_close(&w);
    }
    portal_json_close(&w);
    portal_json_close(&w);
    r->length = portal_json_end(&w);
    return SHOP_ANSWER;
}

static shop_t failed(shop_room_t *r, const char *why)
{
    return answer(r, (answer_t){.state = "failed", .why = why, .id = r->id, .token = r->token});
}

/* --- What is there --- */

typedef struct {
    const os_package_t *flash; /* Or NULL. */
    library_cover_file_t file; /* On the card, with no name when there is none. */
    const char *name;
    bool error, foreign; /* The card did not answer, or the file is not the Store's. */
} item_t;

static void path_of(char path[LIBRARY_NAME_MAX + 7], const char *name)
{
    snprintf(path, LIBRARY_NAME_MAX + 7, "/apps/%s", name);
}

static const os_package_t *in_flash(const char *id)
{
    const os_package_t *p;
    for (unsigned page = 0; (p = s3_apps_next(&page));)
        if (!strcmp(p->id, id))
            break;
    return p;
}

/* Reads the start of a package, which has its header, names and icon. */
static bool head(shop_room_t *r, os_file_t *file, uint32_t size)
{
    uint32_t n = size < sizeof r->bytes ? size : sizeof r->bytes;
    return os_read(file, r->bytes, n) == n && !catalog_check(&r->head, size, n) && r->head.size == size;
}

/* The app with this id. The list knows the card as it was when the
 * launcher last looked, so the file is read again. As in the release, the
 * Store takes away only a file with its own spelling and the checksum of
 * the package in its name. */
static bool find(shop_room_t *r, const char *id, item_t *it)
{
    *it = (item_t){.flash = in_flash(id)};
    s3_apps_lend(r->library);
    int k = s3_apps_find(id);
    if (k >= 0) {
        it->name = s3_apps_app(k, os_language()).name;
        if (!s3_apps_file(k, &it->file))
            it->file.name[0] = 0;
    }
    s3_apps_lend(NULL);
    if (it->flash) {
        r->api = it->flash->api;
        r->size = it->flash->size;
        memcpy(r->version, it->flash->version, sizeof r->version);
    }
    if (!it->file.name[0])
        return it->flash;
    char path[LIBRARY_NAME_MAX + 7], own[40];
    path_of(path, it->file.name);
    os_file_t *file = os_open(path, OS_READ);
    if (!file) {
        it->error = os_error() != OS_NOT_FOUND;
        if (!it->error)
            it->file.name[0] = 0;
        return it->flash || it->error;
    }
    bool same = head(r, file, it->file.size) && !strcmp(r->head.id, id) && r->head.crc == it->file.crc;
    os_close(file);
    snprintf(own, sizeof own, "sumi-%s-%08x.app", id, (unsigned)it->file.crc);
    it->foreign = !same || strcmp(own, it->file.name);
    if (same && !it->flash) {
        r->api = r->head.api;
        r->size = r->head.size;
        memcpy(r->version, r->head.version, sizeof r->version);
    }
    return true;
}

/* Stands for both packages, and is never 0. */
static uint32_t token(const item_t *it)
{
    uint32_t t = (it->flash ? it->flash->crc : 0) + 3 * (it->file.name[0] ? it->file.crc : 0);
    return t ? t : 1;
}

shop_t shop_apps(uint8_t room[ROOM], uint32_t offset)
{
    shop_room_t *r = (void *)room;
    portal_app_t apps[PORTAL_APPS_PER_PAGE];
    unsigned n = 0;
    s3_apps_lend(r->library);
    uint32_t k = offset, count = s3_apps_count();
    for (; k < count && n < PORTAL_APPS_PER_PAGE; ++k) {
        library_app_t a = s3_apps_app(k, os_language());
        library_cover_file_t f;
        if (!a.installed && s3_apps_file(k, &f)) {
            /* It may have gone since the list was made. With the card out
             * it stays in the list, as in the launcher. */
            char path[LIBRARY_NAME_MAX + 7];
            path_of(path, f.name);
            if (!os_look(path, &r->entry) && os_error() == OS_NOT_FOUND)
                continue;
        }
        const uint8_t *end = a.icon ? catalog_icon_end(a.icon, a.icon + PORTAL_APP_ICON_MAX) : NULL;
        apps[n++] = (portal_app_t){.id = a.id, .name = a.name, .icon = a.icon, .icon_size = end ? end - a.icon : 0};
    }
    s3_apps_lend(NULL);
    r->length = portal_apps_json(r->text, sizeof r->text, apps, n, k < count ? k : 0);
    return SHOP_ANSWER;
}

/* --- Removing --- */

/* No card is in, and it may have something of the app: the file, or an
 * account that would stay behind. */
static bool absent(const char *id, const item_t *it)
{
    return (it->error || settings_files(id, it->flash)) && !s3_card_here() && os_error() == OS_NO_CARD;
}

/* The account first, then the card, then flash. After a power cut the app
 * is still there and can be removed again, never an account without it.
 * Until it is gone it may not connect if the owner took that back. */
static const char *take_away(const char *id, const item_t *it)
{
    if (!settings_forget(id, it->flash))
        return "card_error";
    if (it->file.name[0]) {
        char path[LIBRARY_NAME_MAX + 7];
        os_entry_t e;
        path_of(path, it->file.name);
        if (!os_remove(path) && (os_look(path, &e) || os_error() != OS_NOT_FOUND))
            return "card_error";
    }
    if (it->flash && !s3_apps_remove(id))
        return "write";
    settings_gone(id);
    return NULL;
}

shop_t shop_command(uint8_t room[ROOM], size_t size)
{
    shop_room_t *r = (void *)room;
    char body[SHOP_BODY];
    if (!size || size > sizeof body)
        return SHOP_INVALID;
    memcpy(body, room, size);
    memset(r, 0, sizeof *r);
    if (!portal_store_command(&r->request, body, size))
        return SHOP_INVALID;
    const char *id = r->request.id;
    memcpy(r->id, id, sizeof r->id);
    r->token = r->request.token;
    item_t it;
    switch (r->request.command) {
    case WEB_STORE_SELECT:
        if (!find(r, id, &it)) /* Only the catalogue has it. */
            return answer(r, (answer_t){.state = "offline", .id = id, .token = 1});
        r->token = token(&it);
        if (absent(id, &it))
            return failed(r, "no_card");
        return answer(r, (answer_t){
            .state = "ready", .id = id, .token = r->token, .offer = "installed", .name = it.name,
            .version = r->version, .have = r->version, .size = r->size, .api = r->api, .card = it.file.name[0],
            .card_error = it.error, .card_foreign = it.foreign, .account = settings_account(id, r->account),
            .left = settings_left(id),
        });
    case WEB_STORE_REMOVE:
        if (!find(r, id, &it) || r->token != token(&it))
            return SHOP_CONFLICT;
        if (absent(id, &it))
            return failed(r, "no_card");
        if (it.error || it.foreign)
            return SHOP_CONFLICT;
        const char *why = take_away(id, &it);
        return why ? failed(r, why) : answer(r, (answer_t){.state = "done", .id = id, .token = r->token});
    case WEB_STORE_INSTALL:
        return answer(r, (answer_t){.state = "offline", .id = id, .token = r->token});
    default: /* Nothing is kept that could be stopped or closed. */
        return answer(r, (answer_t){.state = "closed"});
    }
}

/* --- Adding from a file --- */

static shop_t refused(shop_room_t *r, s3_apps_open_t why)
{
    return failed(r, why == S3_APPS_FULL ? "no_room" : why == S3_APPS_GONE ? "damaged" : "unknown");
}

static shop_t offered(shop_room_t *r, const char *offer)
{
    return answer(r, (answer_t){.state = "ready", .id = r->id, .token = r->token, .offer = offer, .name = r->name,
                                .version = r->version, .have = r->have, .size = r->size, .api = r->api});
}

shop_t shop_file(uint8_t room[ROOM], os_file_t *file, uint32_t size, uint32_t token)
{
    shop_room_t *r = (void *)room;
    memset(r, 0, sizeof *r);
    if (!head(r, file, size))
        return failed(r, os_error() == OS_OK ? "damaged" : "card_error");
    const os_package_t *p = &r->head, *old = in_flash(p->id);
    r->adding = token;
    r->token = p->crc ? p->crc : 1;
    r->size = size;
    r->api = p->api;
    snprintf(r->id, sizeof r->id, "%s", p->id);
    snprintf(r->name, sizeof r->name, "%s", catalog_name(p, os_language()));
    snprintf(r->version, sizeof r->version, "%s", p->version);
    snprintf(r->have, sizeof r->have, "%s", old ? old->version : "");
    if (token && token != r->token)
        return SHOP_CONFLICT;
    if (!token && old && old->crc == p->crc && old->size == size)
        return offered(r, "installed");
    /* This writes nothing, so a check asks the same. */
    s3_apps_lend(r->library);
    s3_apps_open_t why = s3_apps_add_start(&r->add, p, size < sizeof r->bytes ? size : sizeof r->bytes, size);
    s3_apps_lend(NULL);
    if (why == S3_APPS_TOO_NEW && !token)
        return offered(r, "too_new");
    return why ? refused(r, why) : SHOP_MORE;
}

shop_t shop_step(uint8_t room[ROOM], os_file_t *file)
{
    shop_room_t *r = (void *)room;
    uint32_t n = r->size - r->done < sizeof r->bytes ? r->size - r->done : sizeof r->bytes;
    if (r->done && os_read(file, r->bytes, n) != n) /* shop_file read the first. */
        return failed(r, "card_error");
    if (!r->adding)
        s3_sha256_add(&r->add.hash, r->bytes, n);
    else if (!s3_apps_add(&r->add, r->bytes, n))
        return failed(r, "write");
    r->done += n;
    if (r->done < r->size)
        return SHOP_MORE;
    if (!r->adding) {
        uint8_t sha[32];
        s3_sha256_end(&r->add.hash, sha);
        if (!s3_apps_official(r->id, r->size, sha))
            return refused(r, S3_APPS_FOREIGN);
        return offered(r, r->have[0] && catalog_compare(r->version, r->have) > 0 ? "update" : "new");
    }
    s3_apps_lend(r->library);
    s3_apps_open_t why = s3_apps_add_end(&r->add);
    s3_apps_lend(NULL);
    return why ? refused(r, why) : answer(r, (answer_t){.state = "done", .id = r->id, .token = r->token});
}
