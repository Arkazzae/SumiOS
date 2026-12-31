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

/* The room. The text comes last and takes what is left. */
typedef struct {
    portal_store_request_t request;
    official_entry_t offer; /* From the device, */
    bool newer;             /* when it is for what is here, see look_up. */
    char id[16], name[32], version[16], have[16];
    uint32_t token, api;
    uint32_t next;          /* The answer to the last piece. */
    bool adding;            /* Or only checked. */
    bool cut;               /* See shop_cut. */
    uint32_t length;        /* Of the text. */
    s3_install_room_t i;
    char text[6656];
} shop_room_t;
_Static_assert(sizeof(shop_room_t) <= SHOP_ROOM, "the Store works in the room");
_Static_assert((int)SHOP_BODY == (int)PORTAL_STORE_BODY, "a command of the Store");
_Static_assert((int)PORTAL_STORE_PIECE_MAX <= (int)CATALOG_SECTOR, "a piece of a package");
_Static_assert((int)RULES_ACCOUNT <= (int)CATALOG_SECTOR, "an account in place of a piece");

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
#ifdef S3_STORE_DEV
    number(&w, "services", s3_apps_services());
#endif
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
    return write_answer(out, size, (answer_t){.state = states[s->state], .why = s->why, .id = s->in.id,
                                              .token = s->token, .done = s->in.done, .total = s->in.size});
}

static const char *word(s3_install_why_t why)
{
    static const char *const words[] = {
        [S3_INSTALL_NO_ROOM] = "no_room", [S3_INSTALL_CARD_FULL] = "card_error", [S3_INSTALL_DAMAGED] = "damaged",
        [S3_INSTALL_TOO_NEW] = "too_new", [S3_INSTALL_TOO_OLD] = "too_old", [S3_INSTALL_UNKNOWN] = "unknown",
        [S3_INSTALL_CARD_ERROR] = "card_error", [S3_INSTALL_WRITE] = "write",
    };
    return words[why];
}

/* --- What is there --- */

/* What the device offers for the app, if that is newer or takes the place of a
 * build from outside. */
static void look_up(shop_room_t *r, const s3_installed_t *it, bool there, const char *version)
{
    r->newer = s3_apps_offer(r->id, version, &r->offer) && r->offer.size >= sizeof(os_package_t) &&
               r->offer.size <= CATALOG_PAGES_MAX * OS_APP_PAGE &&
               (!there || it->outside || catalog_compare(r->offer.version, it->version) > 0);
}

/* Stands for both packages and the one that is offered, and is never 0. */
static uint32_t token(const shop_room_t *r, const s3_installed_t *it)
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
    s3_apps_lend(r->i.library);
    uint32_t k = offset, count = s3_apps_count();
    for (; k < count && n < PORTAL_APPS_PER_PAGE; ++k) {
        library_app_t a = s3_apps_app(k, os_language());
        library_cover_file_t f;
        if (!a.installed && s3_apps_file(k, &f)) {
            /* It may have gone since the list was made. With the card out
             * it stays in the list, as in the launcher. */
            char path[LIBRARY_NAME_MAX + 7];
            snprintf(path, sizeof path, "/apps/%s", f.name);
            if (!os_look(path, &r->i.entry) && os_error() == OS_NOT_FOUND)
                continue;
        }
        const uint8_t *end = a.icon ? catalog_icon_end(a.icon, a.icon + PORTAL_APP_ICON_MAX) : NULL;
        apps[n++] = (portal_app_t){.id = a.id, .name = a.name, .version = a.version,
                                   .icon = a.icon, .icon_size = end ? end - a.icon : 0};
    }
    s3_apps_lend(NULL);
    r->length = portal_apps_json(r->text, sizeof r->text, apps, n, k < count ? k : 0);
    return SHOP_ANSWER;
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

static shop_t status(shop_room_t *r, const shop_send_t *s)
{
    r->length = shop_status(r->text, sizeof r->text, s, s->session);
    return SHOP_ANSWER;
}

static shop_t install(shop_room_t *r, shop_send_t *s, const s3_installed_t *it, shop_by_t by)
{
    bool card = s3_card_here();
    if (card && !by.file)
        return SHOP_BUSY;
    *s = (shop_send_t){.state = SEND_COMES, .token = r->token, .since = by.now};
    memcpy(s->session, by.session, sizeof s->session);
    s3_install_why_t why = s3_install_begin(&r->i, &s->in, &s->file, &r->offer, it, card);
    if (why)
        send_end(s, word(why));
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
    s3_installed_t it;
    bool there = s3_install_find(&r->i, id, &it);
    look_up(r, &it, there, by.version);
    const uint32_t now = token(r, &it);
    if (command == WEB_STORE_SELECT)
        r->token = now;
    else if (r->token != now || !(command == WEB_STORE_INSTALL ? r->newer : there))
        return SHOP_CONFLICT;
    if (there && s3_install_absent(id, &it))
        return failed(r, "no_card");
    if (command == WEB_STORE_SELECT) {
        if (!there && !r->newer)
            return failed(r, "unknown");
        const official_entry_t *e = r->newer ? &r->offer : NULL;
        return answer(r, (answer_t){
            .state = "ready", .id = id, .token = r->token, .name = it.name, .have = it.version,
            .offer = !there ? "new" : e ? "update" : "installed", .version = e ? e->version : it.version,
            .size = e ? e->size : it.size, .api = e ? 0 : it.api, .listed = e, .to_card = e && s3_card_here(),
            .card = it.file.name[0], .card_error = it.error, .card_foreign = it.foreign,
            .account = there && settings_account(id, r->i.bytes), .left = there && settings_left(id),
        });
    }
    if (it.error || it.foreign)
        return SHOP_CONFLICT;
    if (command == WEB_STORE_INSTALL)
        return install(r, s, &it, by);
    s3_install_why_t why = s3_install_remove(id, &it);
    return why ? failed(r, word(why)) : answer(r, (answer_t){.state = "done", .id = id, .token = r->token});
}

/* --- Adding from a file --- */

static shop_t refused(shop_room_t *r, s3_install_why_t why)
{
    return failed(r, word(why));
}

static shop_t offered(shop_room_t *r, const char *offer)
{
    return answer(r, (answer_t){.state = "ready", .id = r->id, .token = r->token, .offer = offer, .name = r->name,
                                .version = r->version, .have = r->have, .size = r->i.size, .api = r->api});
}

shop_t shop_file(uint8_t room[SHOP_ROOM], os_file_t *file, uint32_t size, uint32_t token)
{
    shop_room_t *r = (void *)room;
    memset(r, 0, sizeof *r);
    if (!s3_install_head(&r->i, file, size))
        return failed(r, os_error() == OS_OK ? "damaged" : "card_error");
    const os_package_t *p = &r->i.head, *old = s3_install_flash(p->id);
    r->adding = token;
    r->token = p->crc ? p->crc : 1;
    r->i.size = size;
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
    s3_install_why_t why = s3_install_copy(&r->i, size);
    if (why == S3_INSTALL_TOO_NEW && !token)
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
    s3_install_room_t *i = &r->i;
    if (r->adding) {
        s3_install_why_t why = s3_install_step(i, file);
        return why ? refused(r, why) : i->done < i->size ? SHOP_MORE :
               answer(r, (answer_t){.state = "done", .id = r->id, .token = r->token});
    }
    uint32_t n = s3_install_read(i, file);
    if (!n)
        return refused(r, S3_INSTALL_CARD_ERROR);
    s3_sha256_add(&i->add.hash, i->bytes, n);
    i->done += n;
    if (i->done < i->size)
        return SHOP_MORE;
    uint8_t sha[32];
    s3_sha256_end(&i->add.hash, sha);
    if (!s3_apps_official(r->id, i->size, sha))
        return refused(r, S3_INSTALL_UNKNOWN);
    return offered(r, r->have[0] && catalog_compare(r->version, r->have) > 0 ? "update" : "new");
}

/* --- Adding what the browser sends --- */

bool shop_takes(const shop_send_t *s, const uint8_t session[32], const char *id, uint32_t token,
                uint32_t offset, uint32_t size)
{
    return shop_sending(s) && s->token == token && s->in.done == offset && size && size <= s->in.size - s->in.done &&
           !strcmp(s->in.id, id) && !memcmp(s->session, session, sizeof s->session);
}

shop_t shop_piece(uint8_t room[SHOP_ROOM], uint32_t size, shop_send_t *s, uint32_t now, os_file_t **file)
{
    shop_room_t *r = (void *)room;
    memmove(r->i.bytes, room, size);
    memset(r, 0, offsetof(shop_room_t, i.bytes));
    if (!s->in.done && size < sizeof r->i.head)
        return SHOP_INVALID;
    s3_install_why_t why = s3_install_piece(&r->i, &s->in, s->file, size);
    if (why) {
        send_end(s, word(why));
        return SHOP_CONFLICT;
    }
    s->since = now;
    const uint32_t total = s->in.done;
    if (total < s->in.size) {
        r->next = total;
        return next(r);
    }
    char path[LIBRARY_NAME_MAX + 7];
    send_end(s, word(s3_install_end(&r->i, &s->in, &s->file, path)));
    if (s->state == SEND_FAILED)
        return SHOP_CONFLICT;
    if (path[0] && (*file = os_open(path, OS_READ))) {
        shop_t copy = shop_file(room, *file, total, r->i.head.crc ? r->i.head.crc : 1);
        r->next = total;
        if (copy == SHOP_MORE)
            return copy;
    }
    r->next = total;
    return next(r);
}
