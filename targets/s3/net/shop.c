/* The Portal's Store. See shop.h. */
#include "shop.h"
#include "../svc/rules.h"
#include "../vault.h"
#include "portal/json.h"
#include "portal/store.h"
#include "sumios/system.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define FOLDER "/apps"

/* The room. The text comes last and takes what is left. */
typedef struct {
    _Alignas(16) uint8_t library[S3_APPS_STATE];
    portal_store_request_t request;
    official_entry_t offer; /* From the signed list, */
    bool newer;             /* when it is newer than what is here. */
    os_entry_t entry;
    s3_apps_add_t add;
    char id[16], name[32], version[16], have[16];
    uint32_t token, api, size, done; /* Bytes of the package. */
    uint32_t next;                   /* The answer to the last piece. */
    bool adding;                     /* Or only checked. */
    bool cut;                        /* See shop_cut. */
    uint32_t length;                 /* Of the text. */
    union {
        os_package_t head;
        uint8_t bytes[CATALOG_SECTOR];
        uint8_t account[RULES_ACCOUNT];
    };
    char text[6656];
} shop_room_t;
_Static_assert(sizeof(shop_room_t) <= SHOP_ROOM, "the Store works in the room");
_Static_assert((int)SHOP_BODY == (int)PORTAL_STORE_BODY, "a command of the Store");
_Static_assert((int)PORTAL_STORE_PIECE_MAX <= (int)CATALOG_SECTOR, "a piece of a package");

/* An app of the answer. */
typedef struct {
    const char *state, *why, *id; /* The Store's state, and what it is about. */
    uint32_t token, done, total; /* The last two while a package comes. */
    const char *offer; /* What can be done with the app, or NULL. */
    const char *name, *version, *have;
    uint32_t size, api;             /* 0 when the list does not say. */
    const official_entry_t *listed; /* The package that the browser has to send. */
    bool to_card, card, card_error, card_foreign, account, left;
} answer_t;

const uint8_t *shop_text(const uint8_t room[SHOP_ROOM], uint32_t *size)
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

/* Where the browser finds the package, and what it has to be. */
static void package(portal_json_t *w, const official_entry_t *e)
{
    static const char digits[] = "0123456789abcdef";
    char file[48], sha[65];
    snprintf(file, sizeof file, "store/%s/%s.app", e->id, e->version);
    for (unsigned i = 0; i < 64; ++i)
        sha[i] = digits[e->sha256[i / 2] >> (i % 2 ? 0 : 4) & 15];
    sha[64] = 0;
    text(w, "file", file);
    text(w, "sha256", sha);
}

/* `usb` says that the browser sends the packages. */
static size_t write_answer(void *out, size_t size, answer_t a)
{
    portal_json_t w;
    portal_json_start(&w, out, size);
    portal_json_object(&w);
    flag(&w, "usb", true);
    number(&w, "api", SUMIOS_API);
    text(&w, "state", a.state);
    text(&w, "why", a.why);
    text(&w, "id", a.id);
    number(&w, "token", a.token);
    if (a.total) {
        number(&w, "done", a.done);
        number(&w, "total", a.total);
    }
    portal_json_key(&w, "apps");
    portal_json_array(&w);
    if (a.offer) {
        portal_json_object(&w);
        text(&w, "state", a.offer);
        text(&w, "id", a.id);
        text(&w, "name", a.name);
        text(&w, "version", a.version);
        text(&w, "have", a.have);
        if (a.api)
            number(&w, "api", a.api);
        number(&w, "size", a.size);
        if (a.listed) {
            package(&w, a.listed);
            flag(&w, "to_card", a.to_card);
        }
        flag(&w, "card", a.card);
        flag(&w, "card_error", a.card_error);
        flag(&w, "card_foreign", a.card_foreign);
        flag(&w, "account", a.account);
        flag(&w, "left", a.left);
        portal_json_close(&w);
    }
    portal_json_close(&w);
    portal_json_close(&w);
    return portal_json_end(&w);
}

/* The last piece is answered like the others, whatever its copy in flash
 * came to: the app is on the card. */
static shop_t next(shop_room_t *r)
{
    portal_json_t w;
    portal_json_start(&w, r->text, sizeof r->text);
    portal_json_object(&w);
    number(&w, "next", r->next);
    portal_json_close(&w);
    r->length = portal_json_end(&w);
    return SHOP_ANSWER;
}

static shop_t answer(shop_room_t *r, answer_t a)
{
    if (r->next)
        return next(r);
    r->length = write_answer(r->text, sizeof r->text, a);
    return SHOP_ANSWER;
}

static shop_t failed(shop_room_t *r, const char *why)
{
    return answer(r, (answer_t){.state = "failed", .why = why, .id = r->id, .token = r->token});
}

size_t shop_status(void *out, size_t size, const shop_send_t *s, const uint8_t session[32])
{
    static const char *const states[] = {"idle", "downloading", "done", "failed"};
    if (s->state != SEND_NONE && memcmp(s->session, session, sizeof s->session))
        return write_answer(out, size, (answer_t){.state = shop_sending(s) ? "busy" : "idle"});
    return write_answer(out, size, (answer_t){.state = states[s->state], .why = s->why, .id = s->id,
                                              .token = s->token, .done = s->done, .total = s->size});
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
    snprintf(path, LIBRARY_NAME_MAX + 7, FOLDER "/%s", name);
}

/* The Store's own spelling: the id and the checksum of the package. */
static void own_name(char name[LIBRARY_NAME_MAX + 1], const char *id, uint32_t crc)
{
    snprintf(name, LIBRARY_NAME_MAX + 1, "sumi-%s-%08x.app", id, (unsigned)crc);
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

/* A file with the Store's name that the launcher has not seen yet, as after
 * an install. */
static void look_for(shop_room_t *r, const char *id, item_t *it)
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
static void inspect(shop_room_t *r, const char *id, item_t *it, bool known)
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
    bool same = head(r, file, it->file.size) && !strcmp(r->head.id, id) &&
                (!known || r->head.crc == it->file.crc);
    os_close(file);
    if (same)
        it->file.crc = r->head.crc;
    own_name(own, id, it->file.crc);
    it->foreign = !same || strcmp(own, it->file.name);
    if (!same)
        return;
    if (!it->flash || catalog_compare(r->head.version, r->version) > 0) { /* The one that opens. */
        r->api = r->head.api;
        r->size = r->head.size;
        memcpy(r->version, r->head.version, sizeof r->version);
    }
    if (!it->name) {
        snprintf(r->name, sizeof r->name, "%s", catalog_name(&r->head, os_language()));
        it->name = r->name;
    }
}

/* The app with this id. The list knows the card as it was when the
 * launcher last looked, so the file is read again. */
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
    if (it->file.name[0])
        inspect(r, id, it, true);
    if (!it->file.name[0]) {
        look_for(r, id, it);
        if (it->file.name[0])
            inspect(r, id, it, false);
    }
    return it->flash || it->file.name[0];
}

/* What the signed list has for the app, if that is newer. */
static void look_up(shop_room_t *r, bool there)
{
    r->newer = s3_apps_newest(r->id, &r->offer) && r->offer.size >= sizeof(os_package_t) &&
               r->offer.size <= CATALOG_PAGES_MAX * OS_APP_PAGE &&
               (!there || catalog_compare(r->offer.version, r->version) > 0);
}

/* Stands for both packages and the one that is offered, and is never 0. */
static uint32_t token(const shop_room_t *r, const item_t *it)
{
    uint32_t t = (it->flash ? it->flash->crc : 0) + 3 * (it->file.name[0] ? it->file.crc : 0);
    if (r->newer) {
        uint32_t sha;
        memcpy(&sha, r->offer.sha256, sizeof sha);
        t += 5 * sha + s3_card_here(); /* Where it goes counts too. */
    }
    return t ? t : 1;
}

shop_t shop_apps(uint8_t room[SHOP_ROOM], uint32_t offset)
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

/* --- Commands --- */

static void send_end(shop_send_t *s, const char *why)
{
    if (s->file)
        os_close(s->file); /* Without a name it is gone with that. */
    s->file = NULL;
    s->why = why;
    s->state = why ? SEND_FAILED : SEND_DONE;
}

void shop_stop(shop_send_t *s, const char *why)
{
    if (shop_sending(s))
        send_end(s, why);
}

static const char *word(s3_apps_open_t why)
{
    switch (why) {
    case S3_APPS_READY: return NULL;
    case S3_APPS_FULL: return "no_room";
    case S3_APPS_GONE: return "damaged";
    case S3_APPS_TOO_NEW: return "too_new";
    case S3_APPS_TOO_OLD: return "too_old";
    default: return "unknown";
    }
}

static const char *send_begin(shop_room_t *r, shop_send_t *s, const item_t *it, bool card)
{
    if (!card) {
        s3_apps_lend(r->library);
        s3_apps_open_t why = s3_apps_add_begin(&s->add, s->id, s->size);
        s3_apps_lend(NULL);
        return word(why);
    }
    uint32_t free, total;
    if (volume_space(&free, &total) && s->size > (uint64_t)free * 1024)
        return "card_error";
    if (!(s->file = s3_temp_open()))
        return "card_error";
    s->old = it->file.name[0] ? it->file.crc : 0;
    s3_sha256_begin(&s->add.hash);
    return NULL;
}

static shop_t status(shop_room_t *r, const shop_send_t *s)
{
    r->length = shop_status(r->text, sizeof r->text, s, s->session);
    return SHOP_ANSWER;
}

static shop_t install(shop_room_t *r, shop_send_t *s, const item_t *it, shop_by_t by)
{
    const official_entry_t *e = &r->offer;
    bool card = s3_card_here();
    if (card && !by.file)
        return SHOP_BUSY;
    *s = (shop_send_t){.state = SEND_COMES, .size = e->size, .token = r->token, .since = by.now};
    memcpy(s->session, by.session, sizeof s->session);
    memcpy(s->sha256, e->sha256, sizeof s->sha256);
    memcpy(s->id, e->id, sizeof s->id);
    memcpy(s->version, e->version, sizeof s->version);
    const char *why = send_begin(r, s, it, card);
    if (why)
        send_end(s, why);
    return status(r, s);
}

shop_t shop_command(uint8_t room[SHOP_ROOM], size_t size, shop_send_t *s, shop_by_t by)
{
    shop_room_t *r = (void *)room;
    char body[SHOP_BODY];
    if (!size || size > sizeof body)
        return SHOP_INVALID;
    memcpy(body, room, size);
    memset(r, 0, sizeof *r);
    if (!portal_store_command(&r->request, body, size))
        return SHOP_INVALID;
    const portal_store_command_t command = r->request.command;
    const char *id = r->request.id;
    memcpy(r->id, id, sizeof r->id);
    r->token = r->request.token;
    if (command == WEB_STORE_STOP) {
        if (s->token != r->token || memcmp(s->session, by.session, sizeof s->session))
            return SHOP_CONFLICT;
        shop_stop(s, "stopped");
        return status(r, s);
    }
    if (command != WEB_STORE_SELECT && by.app)
        return SHOP_APP;
    if (command != WEB_STORE_SELECT && shop_sending(s))
        return SHOP_BUSY; /* It has free pages that nothing else may write to. */
    item_t it;
    bool there = find(r, id, &it);
    look_up(r, there);
    const uint32_t now = token(r, &it);
    if (command == WEB_STORE_SELECT)
        r->token = now;
    else if (r->token != now || !(command == WEB_STORE_INSTALL ? r->newer : there))
        return SHOP_CONFLICT;
    if (there && absent(id, &it))
        return failed(r, "no_card");
    if (command == WEB_STORE_SELECT) {
        if (!there && !r->newer)
            return failed(r, "unknown");
        const official_entry_t *e = r->newer ? &r->offer : NULL;
        return answer(r, (answer_t){
            .state = "ready", .id = id, .token = r->token, .name = it.name, .have = r->version,
            .offer = !there ? "new" : e ? "update" : "installed", .version = e ? e->version : r->version,
            .size = e ? e->size : r->size, .api = e ? 0 : r->api, .listed = e, .to_card = e && s3_card_here(),
            .card = it.file.name[0], .card_error = it.error, .card_foreign = it.foreign,
            .account = there && settings_account(id, r->account), .left = there && settings_left(id),
        });
    }
    if (it.error || it.foreign)
        return SHOP_CONFLICT;
    if (command == WEB_STORE_INSTALL)
        return install(r, s, &it, by);
    const char *why = take_away(id, &it);
    return why ? failed(r, why) : answer(r, (answer_t){.state = "done", .id = id, .token = r->token});
}

/* --- Adding from a file --- */

static shop_t refused(shop_room_t *r, s3_apps_open_t why)
{
    return failed(r, word(why));
}

static shop_t offered(shop_room_t *r, const char *offer)
{
    return answer(r, (answer_t){.state = "ready", .id = r->id, .token = r->token, .offer = offer, .name = r->name,
                                .version = r->version, .have = r->have, .size = r->size, .api = r->api});
}

shop_t shop_file(uint8_t room[SHOP_ROOM], os_file_t *file, uint32_t size, uint32_t token)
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

void shop_cut(uint8_t room[SHOP_ROOM])
{
    shop_room_t *r = (void *)room;
    r->cut = r->adding;
}

shop_t shop_step(uint8_t room[SHOP_ROOM], os_file_t *file)
{
    shop_room_t *r = (void *)room;
    if (r->cut)
        return failed(r, "app");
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

/* --- Adding what the browser sends --- */

bool shop_takes(const shop_send_t *s, const uint8_t session[32], const char *id, uint32_t token,
                uint32_t offset, uint32_t size)
{
    return shop_sending(s) && s->token == token && s->done == offset && size && size <= s->size - s->done &&
           !strcmp(s->id, id) && !memcmp(s->session, session, sizeof s->session);
}

/* Whether the package names itself as the list does and can run here. The
 * SHA-256 would tell in the end, but a new interface is no damage, and what is
 * wrong from the start need not come whole. */
static const char *begins(const os_package_t *p, const shop_send_t *s)
{
    if (p->magic != OS_PACKAGE_MAGIC || p->format != OS_PACKAGE_FORMAT || p->size != s->size ||
        strncmp(p->id, s->id, sizeof p->id) || strncmp(p->version, s->version, sizeof p->version))
        return "damaged";
    return word(s3_apps_runs(p));
}

/* The file gets its name, and the one it replaces goes. In between the card
 * has both, and the newer one opens. */
static const char *publish(shop_room_t *r, shop_send_t *s, char path[LIBRARY_NAME_MAX + 7])
{
    char name[LIBRARY_NAME_MAX + 1];
    uint32_t n = s->size < sizeof r->bytes ? s->size : sizeof r->bytes;
    if (!s3_temp_read(s->file, 0, r->bytes, n))
        return "card_error";
    if (catalog_check(&r->head, s->size, n))
        return "damaged";
    if (!os_look(FOLDER, &r->entry) && (os_error() != OS_NOT_FOUND || !os_make_folder(FOLDER)))
        return "card_error";
    own_name(name, s->id, r->head.crc);
    path_of(path, name);
    os_file_t *file = s->file;
    s->file = NULL;
    if (!s3_temp_replace(file, path))
        return "card_error";
    if (s->old && s->old != r->head.crc) {
        char before[LIBRARY_NAME_MAX + 7];
        own_name(name, s->id, s->old);
        path_of(before, name);
        os_remove(before);
    }
    return NULL;
}

static const char *finish(shop_room_t *r, shop_send_t *s, char path[LIBRARY_NAME_MAX + 7])
{
    /* Exactly the package that was offered, not another one on the list. */
    uint8_t sha[32];
    s3_sha256_t all = s->add.hash;
    s3_sha256_end(&all, sha);
    if (memcmp(sha, s->sha256, sizeof sha))
        return "damaged";
    if (s->file)
        return publish(r, s, path);
    s3_apps_lend(r->library);
    s3_apps_open_t why = s3_apps_add_end(&s->add);
    s3_apps_lend(NULL);
    return word(why);
}

shop_t shop_piece(uint8_t room[SHOP_ROOM], uint32_t size, shop_send_t *s, uint32_t now, os_file_t **file)
{
    shop_room_t *r = (void *)room;
    memmove(r->bytes, room, size);
    memset(r, 0, offsetof(shop_room_t, bytes));
    const char *why = NULL;
    if (!s->done) {
        if (size < sizeof r->head)
            return SHOP_INVALID;
        why = begins(&r->head, s);
    }
    if (!why && s->file) {
        s3_sha256_add(&s->add.hash, r->bytes, size);
        why = os_write(s->file, r->bytes, size) ? NULL : "card_error";
    } else if (!why) {
        why = s3_apps_add(&s->add, r->bytes, size) ? NULL : "write";
    }
    if (why) {
        send_end(s, why);
        return SHOP_CONFLICT;
    }
    s->done += size;
    s->since = now;
    const uint32_t total = s->done;
    if (total < s->size) {
        r->next = total;
        return next(r);
    }
    char path[LIBRARY_NAME_MAX + 7];
    const bool card = s->file;
    send_end(s, finish(r, s, path));
    if (s->state == SEND_FAILED)
        return SHOP_CONFLICT;
    if (card && (*file = os_open(path, OS_READ))) {
        shop_t copy = shop_file(room, *file, total, r->head.crc ? r->head.crc : 1);
        r->next = total;
        if (copy == SHOP_MORE)
            return copy;
    }
    r->next = total;
    return next(r);
}
