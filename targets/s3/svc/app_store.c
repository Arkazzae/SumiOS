/* The Store on the device. See app_store.h.
 *
 * A job parks only between steps that stand alone. A stop makes its next wait
 * fail, so each write to the card or to flash is whole and the job comes to its
 * end within a few steps of its fiber. */
#include "app_store.h"
#include <stdio.h>
#include <string.h>
#include "room.h"
#include "svc.h"
#include "tasks.h"
#include "../card/install.h"
#include "../fiber.h"
#include "../update/official.h"
#include "board/keyboard.h"
#include "freertos/task.h"
#include "radio/radio.h"
#include "shell/shell.h"
#include "update/json.h"
#include "store_summaries.h"

int network_ready(void); /* jobs.c */

enum {
    INDEX_MAX = 4 * 1024 * 1024, INDEX_SECONDS = 120, LIST_SECONDS = 30, PACKAGE_SECONDS = 5 * 60,
    LINES = OFFICIAL_MAX / 75 + 1, /* A line of the list has 75 bytes or more. */
    FILE_MAX = 63,
    SHOWN = 60, /* ms for a picture before the last step. */
};
/* Older indexes omit needs. The installer always checks the header. */
enum { VERSION = 1, API = 2, SIZE = 4, SHA256 = 8, FILE_ = 16, REQUIRED = 31 };
enum { WELL = -1 }; /* Or a link_store_why_t. */

typedef struct {
    char version[16], file[FILE_MAX + 1];
    uint32_t api, size, needs;
    uint8_t sha256[32];
    uint8_t fields;
    bool good, icon_ok;
    uint16_t icon_size;
    uint8_t icon[LINK_APP_ICON_MAX];
} version_t;

/* The app being read, with its best version so far. */
typedef struct {
    char id[16], name[32], author[32], summary[LINK_APP_SUMMARY_MAX + 1];
    char version[16];
    char requires[16]; /* Newest version for a newer system. */
    enum { NONE, OTHER, RUNS } best;
    bool ok, named, localized;
    uint8_t category;
    uint16_t api, icon_size;
    uint32_t size;
    uint8_t icon[LINK_APP_ICON_MAX];
} offer_t;

typedef struct {
    json_t json;
#ifdef SVC_STORE_REF
    os_file_t *file;
    s3_sha256_t hash;
    uint8_t block[2048];
#endif
    bool format, active;
    bool featured, fresh; /* The index has these shelves. */
    uint8_t shelved;      /* Apps on the first of them so far. */
    offer_t app;
    version_t now;
} reader_t;

enum { THERE = 1, OUTSIDE = 2, SEEN = 4, VALID = 8 };

/* One job at a time works in the union. What follows it stays: a record for each app on the signed
 * list, then their texts and icons. */
typedef struct {
    char language[4];
    uint8_t count;
    uint32_t used; /* Of `rest`. */
#ifdef SVC_STORE_REF
    char commit[41]; /* Shared by the signed list, the index and their packages. */
#endif
    union {
        struct {
            uint32_t size;
            uint8_t bytes[OFFICIAL_MAX + OFFICIAL_SIGNATURE];
        } list;
        struct {
            _Alignas(16) uint8_t library[S3_APPS_STATE], work[S3_APPS_WORK];
        } look;
        struct {
            official_entry_t lines[LINES];
            uint8_t line_count;
            uint8_t known[LINES]; /* THERE and so on, of each record. */
            union {
                s3_install_room_t find;
                reader_t reader;
            };
        } index;
        struct {
            s3_install_room_t room;
            s3_install_t in;
            os_file_t *file;
            uint32_t have; /* Bytes in the room for the next piece. */
            s3_install_why_t why;
        } install;
    };
    _Alignas(link_app_t) uint8_t rest[];
} room_t;
enum { REST = SVC_STORE_ROOM - (int)sizeof(room_t) };
_Static_assert((int)LINES <= LINK_APPS_MAX && LINK_APPS_MAX <= UINT8_MAX, "a record for each app on the list");
_Static_assert(REST >= LINES * (sizeof(link_app_t) + 64), "with 64 bytes of text for each of them");

static room_t *r;
static link_store_t facts;
static uint32_t version, copied, generation;
static TaskHandle_t worker;
static uint8_t selected;
static bool short_on_card; /* What the last install had no room on. */

static link_app_t *record(unsigned i)
{
    return (link_app_t *)(void *)r->rest + i;
}

/* ---- Facts ---- */

static void publish(void)
{
    version++;
    keyboard_wake();
}

static void set(link_store_state_t state)
{
    facts.state = (uint8_t)state;
    publish();
}

static void failed(link_store_why_t why)
{
    facts.why = (uint8_t)why;
    set(LINK_STORE_FAILED);
}

/* ---- The source ---- */

#ifdef SVC_STORE_REF
static bool json_piece(void *context, const uint8_t *bytes, size_t n)
{
    return json_feed(context, bytes, n);
}

typedef struct {
    bool dev, commit;
    char sha[41];
} ref_t;

static bool ref_event(void *context, const json_t *j, json_kind_t kind, const char *text, size_t n)
{
    ref_t *ref = context;
    if (j->depth == 1 && !strcmp(json_key(j), "ref")) {
        ref->dev = kind == JSON_STRING && !strcmp(text, "refs/heads/dev");
        return ref->dev;
    }
    if (j->depth != 2 || strcmp(j->key[1], "object"))
        return true;
    if (!strcmp(json_key(j), "type")) {
        ref->commit = kind == JSON_STRING && !strcmp(text, "commit");
        return ref->commit;
    }
    if (!strcmp(json_key(j), "sha")) {
        if (ref->sha[0] || kind != JSON_STRING || n != 40 || strspn(text, "0123456789abcdef") != n)
            return false;
        memcpy(ref->sha, text, n + 1);
    }
    return true;
}

/* Raw can cache each branch path separately. Resolve once per refresh, before
 * accepting any file. If the API is unavailable, keep using the branch. */
static void resolve_dev(void)
{
    char url[sizeof SVC_STORE_REF "?refresh=00000000"];
    uint32_t nonce;
    svc_random(&nonce, sizeof nonce);
    snprintf(url, sizeof url, SVC_STORE_REF "?refresh=%08x", (unsigned)nonce);
    ref_t ref = {0};
    json_t *json = &r->index.reader.json;
    json_start(json, ref_event, &ref);
    r->commit[0] = 0;
    if (download(url, 2048, 8, json_piece, json) == DOWNLOAD_DONE && json_end(json) &&
        ref.dev && ref.commit && ref.sha[0])
        memcpy(r->commit, ref.sha, sizeof ref.sha);
}
#endif

static download_result_t store_file(const char *file, uint32_t limit, uint32_t seconds,
                                    download_piece_t *piece, void *context)
{
#ifdef SVC_STORE_REF
    char url[sizeof SVC_STORE_REPO + 41 + FILE_MAX];
    int n = r->commit[0] ? snprintf(url, sizeof url, SVC_STORE_REPO "%s/%s", r->commit, file)
                         : snprintf(url, sizeof url, SVC_STORE_SOURCE "%s", file);
#else
    char url[sizeof SVC_STORE_SOURCE + FILE_MAX];
    int n = snprintf(url, sizeof url, "%s%s", SVC_STORE_SOURCE, file);
#endif
    if (n < 0 || (size_t)n >= sizeof url)
        return DOWNLOAD_FAILED;
    return download(url, limit, seconds, piece, context);
}

/* ---- The list ---- */

static bool list_piece(void *context, const uint8_t *bytes, size_t n)
{
    (void)context;
    if (n > sizeof r->list.bytes - r->list.size)
        return false;
    memcpy(r->list.bytes + r->list.size, bytes, n);
    r->list.size += (uint32_t)n;
    return true;
}

/* One that is newer than the kept one takes its place. An older one can come
 * from a cache on the way, and then the kept one counts. */
static bool get_list(void)
{
#ifdef SVC_STORE_REF
    resolve_dev();
    if (s3_fiber_cancelled())
        return false;
#endif
    r->list.size = 0;
    if (store_file(SVC_STORE_LIST, OFFICIAL_MAX, LIST_SECONDS, list_piece, NULL) != DOWNLOAD_DONE)
        return false;
    const uint32_t size = r->list.size;
    if (store_file(SVC_STORE_LIST ".sig", OFFICIAL_SIGNATURE, LIST_SECONDS, list_piece, NULL) != DOWNLOAD_DONE)
        return false;
    official_result_t result = s3_official_offer(r->list.bytes, size, r->list.bytes + size, r->list.size - size);
    return result == OFFICIAL_OK || result == OFFICIAL_SAME || result == OFFICIAL_OLDER;
}

static link_app_t *find(const char *id)
{
    for (unsigned i = 0; i < r->count; ++i)
        if (!strcmp(record(i)->id, id))
            return record(i);
    return NULL;
}

static void line(void *context, const official_entry_t *e)
{
    (void)context;
    if (e->kind != OFFICIAL_APP || r->index.line_count == LINES)
        return;
    r->index.lines[r->index.line_count++] = *e;
    if (!find(e->id)) {
        link_app_t *a = record(r->count++);
        *a = (link_app_t){.summary = "", .author = ""};
        memcpy(a->id, e->id, sizeof a->id);
    }
}

/* The launcher's list with what is on the card now. */
static void look_again(void)
{
    s3_apps_lend(r->look.library);
    s3_apps_look(r->look.work, false);
    s3_apps_lend(NULL);
}

/* A record for each app on the list with what is here of it, also after a change in its folder on
 * the card. */
static bool get_known(void)
{
    const bool card = s3_card_here();
    if (card)
        look_again();
    r->index.line_count = r->count = 0;
    if (!s3_apps_offers(line, NULL))
        return false;
    r->used = r->count * sizeof(link_app_t);
    for (unsigned i = 0; i < r->count; ++i) {
        link_app_t *a = record(i);
        s3_installed_t it;
        const bool there = s3_install_find(&r->index.find, a->id, &it);
        r->index.known[i] = (uint8_t)(there * THERE | it.outside * OUTSIDE);
        a->card = there ? it.file.name[0] != 0 : card;
        a->card_error = it.error;
        a->card_foreign = it.foreign;
        memcpy(a->have, it.version, sizeof a->have);
        if (!s3_fiber_yield())
            return false;
    }
    return true;
}

/* Keeps bytes behind the records, or gives NULL when they do not fit with `spare` more. */
static const void *keep(const void *bytes, size_t n, size_t spare)
{
    if (r->used + n + spare > REST)
        return NULL;
    uint8_t *to = r->rest + r->used;
    memcpy(to, bytes, n);
    r->used += (uint32_t)n;
    return to;
}

static const char *keep_text(const char *text)
{
    const char *kept = *text ? keep(text, strlen(text) + 1, 0) : NULL;
    return kept ? kept : "";
}

/* ---- The index ---- */

static bool copy(char *out, size_t size, const char *text, size_t n)
{
    if (n >= size)
        return false;
    memcpy(out, text, n + 1);
    return true;
}

static int nibble(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool hex(uint8_t out[32], const char *text, size_t n)
{
    if (n != 64)
        return false;
    for (int i = 0; i < 32; i++) {
        int hi = nibble(text[2 * i]), lo = nibble(text[2 * i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return true;
}

static int sextet(char c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 :
           c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
}

/* Adds the bytes of one piece of base64 to the icon. Padding only at its end. */
static bool base64(version_t *v, const char *text, size_t n)
{
    if (n % 4)
        return false;
    for (size_t i = 0; i < n; i += 4) {
        uint32_t bits = 0;
        unsigned pad = 0;
        for (unsigned k = 0; k < 4; k++) {
            int s = sextet(text[i + k]);
            if (text[i + k] == '=' && i + 4 == n && k >= 2) {
                pad++;
                s = 0;
            } else if (s < 0 || pad) {
                return false;
            }
            bits = bits << 6 | (uint32_t)s;
        }
        if (v->icon_size + 3 - pad > LINK_APP_ICON_MAX)
            return false;
        for (unsigned k = 0; k < 3 - pad; k++)
            v->icon[v->icon_size++] = (uint8_t)(bits >> (16 - 8 * k));
    }
    return true;
}

/* The one name that a package has below the source: no other host, and no way up. */
static void file_of(char out[FILE_MAX + 1], const char *id, const char *v)
{
    snprintf(out, FILE_MAX + 1, "store/%s/%s.app", id, v);
}

/* The version is exactly one on the list. */
static bool listed(const char *id, const version_t *v)
{
    for (const official_entry_t *e = r->index.lines; e < r->index.lines + r->index.line_count; ++e)
        if (!strcmp(e->id, id) && !strcmp(e->version, v->version) && e->size == v->size &&
            !memcmp(e->sha256, v->sha256, sizeof e->sha256))
            return true;
    return false;
}

/* The newest one that runs here, or the newest one if none does. */
static void version_end(reader_t *in)
{
    version_t *v = &in->now;
    offer_t *a = &in->app;
    char file[FILE_MAX + 1];
    file_of(file, a->id, v->version);
    if (!v->good || (v->fields & REQUIRED) != REQUIRED || strcmp(v->file, file) || !listed(a->id, v))
        return;
    bool runs = v->api == SUMIOS_API && v->needs <= s3_apps_services();
    if (!runs && v->api >= SUMIOS_API &&
        (!a->requires[0] || catalog_compare(v->version, a->requires) > 0))
        memcpy(a->requires, v->version, sizeof a->requires);
    if (a->best > (runs ? RUNS : OTHER) ||
        (a->best == (runs ? RUNS : OTHER) && catalog_compare(v->version, a->version) <= 0))
        return;
    a->best = runs ? RUNS : OTHER;
    memcpy(a->version, v->version, sizeof a->version);
    a->size = v->size;
    a->api = (uint16_t)v->api;
    a->icon_size = 0;
    if (v->icon_ok && v->icon_size && catalog_icon_end(v->icon, v->icon + v->icon_size) == v->icon + v->icon_size) {
        memcpy(a->icon, v->icon, v->icon_size);
        a->icon_size = v->icon_size;
    }
}

/* The published index has English summaries. Those of the other languages are
 * known for each that has not changed since this system was built. */
static uint32_t hash_of(const char *text)
{
    uint32_t h = 2166136261u;
    for (; *text; ++text)
        h = (h ^ (uint8_t)*text) * 16777619u;
    return h;
}

static void translate(offer_t *a, const char *const text[STORE_LANGUAGES], uint32_t english)
{
    unsigned l = 0;
    while (l < STORE_LANGUAGES && strcmp(r->language, store_languages[l]))
        ++l;
    if (!a->localized && l < STORE_LANGUAGES && text[l] && english == hash_of(a->summary))
        copy(a->summary, sizeof a->summary, text[l], strlen(text[l]));
}

/* The place in the built-in table, or -1. */
static int builtin(const char *id)
{
    for (unsigned i = 0; i < sizeof store_summaries / sizeof *store_summaries; ++i)
        if (!strcmp(store_summaries[i].id, id))
            return (int)i;
    return -1;
}

static void app_end(reader_t *in)
{
    offer_t *o = &in->app;
    link_app_t *a = find(o->id);
    if (!a)
        return;
    const unsigned i = (unsigned)(a - record(0));
    uint8_t *known = &r->index.known[i];
    if (*known & SEEN) { /* Twice, so which one counts is not known. */
        *known &= (uint8_t)~VALID;
        return;
    }
    *known |= SEEN;
    if (!o->ok || !o->name[0] || o->best == NONE)
        return;
    *known |= VALID;
    const int row = builtin(o->id);
    if (row >= 0)
        translate(o, store_summaries[row].text, store_summaries[row].english);
    if (o->category == LINK_CATEGORIES)
        o->category = row >= 0 ? store_summaries[row].category : LINK_TOOLS;
    memcpy(a->name, o->name, sizeof a->name);
    memcpy(a->version, o->version, sizeof a->version);
    a->size = o->size;
    a->api = o->api;
    a->category = o->category;
    a->summary = keep_text(o->summary);
    a->author = keep_text(o->author);
    /* An icon only while a summary of any length still fits for each of the others. */
    a->icon = o->icon_size ? keep(o->icon, o->icon_size, (r->count - 1u - i) * (LINK_APP_SUMMARY_MAX + 1u)) : NULL;
    const bool there = *known & THERE, runs = o->best == RUNS;
    a->state = !there ? (runs ? LINK_APP_NEW : LINK_APP_TOO_NEW) :
               runs && (*known & OUTSIDE || (a->have[0] && catalog_compare(a->version, a->have) > 0)) ?
               LINK_APP_UPDATE : LINK_APP_INSTALLED;
    a->incompatible = !runs;
    a->newer_system = o->requires[0] && catalog_compare(o->requires, a->version) > 0;
}

/* The category by its name in the index, or LINK_CATEGORIES for one that is not known. */
static uint8_t category(const char *name)
{
    unsigned c = 0;
    while (c < LINK_CATEGORIES && strcmp(name, store_categories[c]))
        ++c;
    return (uint8_t)c;
}

static void version_field(version_t *v, const char *key, json_kind_t kind, const char *text, size_t n)
{
    static const char *const keys[] = {"version", "api", "size", "sha256", "file", "needs"};
    unsigned f = 0;
    while (f < 6 && strcmp(key, keys[f]))
        f++;
    if (f == 6)
        return;
    bool ok = kind == (f == 1 || f == 2 || f == 5 ? JSON_NUMBER : JSON_STRING) && !(v->fields >> f & 1);
    if (ok && f == 0)
        ok = copy(v->version, sizeof v->version, text, n) && n;
    else if (ok && f == 1)
        ok = json_whole(text, UINT16_MAX, &v->api);
    else if (ok && f == 2)
        ok = json_whole(text, CATALOG_PAGES_MAX * OS_APP_PAGE, &v->size) && v->size;
    else if (ok && f == 3)
        ok = hex(v->sha256, text, n);
    else if (ok && f == 5)
        ok = json_whole(text, UINT16_MAX, &v->needs);
    else if (ok)
        ok = copy(v->file, sizeof v->file, text, n);
    v->good &= ok;
    v->fields |= (uint8_t)(1u << f);
}

/* The shelves at the root of the index: "featured", a list, and "new" with "apps". */
static void shelf(reader_t *in, const json_t *j, json_kind_t kind, const char *text)
{
    const bool first = !strcmp(j->key[1], "featured");
    if (!first && strcmp(j->key[1], "new"))
        return;
    if (j->depth == 1) {
        in->featured |= first && kind == JSON_ARRAY;
        in->fresh |= !first && kind == JSON_OBJECT;
    } else if (kind == JSON_STRING && j->depth == (first ? 2 : 3) && (first || !strcmp(j->key[2], "apps"))) {
        link_app_t *a = find(text);
        if (a && !first)
            a->fresh = true;
        else if (a && !a->featured && in->shelved < LINK_FEATURED_MAX)
            a->featured = ++in->shelved;
    }
}

static bool event(void *context, const json_t *j, json_kind_t kind, const char *text, size_t n)
{
    reader_t *in = context;
    offer_t *a = &in->app;
    uint32_t format;
    if (!j->depth)
        return true;
    if (j->depth == 1 && !strcmp(json_key(j), "format"))
        in->format = kind == JSON_NUMBER && json_whole(text, 255, &format) && format == 1;
    if (strcmp(j->key[1], "apps")) {
        shelf(in, j, kind, text);
        return true;
    }
    if (j->depth < 2 || (j->depth > 2 && !in->active))
        return true;
    const char *key = json_key(j), *above = j->key[j->depth - 1];
    switch (j->depth) {
    case 2:
        if (kind == JSON_OBJECT) {
            in->active = true;
            memset(a, 0, sizeof *a);
            a->ok = true;
            a->category = LINK_CATEGORIES;
        } else if (kind == JSON_CLOSE && in->active) {
            in->active = false;
            app_end(in);
        }
        break;
    case 3:
        /* The shell calls an app without an author official, so one that is there and cannot be
         * shown leaves no offer. */
        if (!strcmp(key, "author"))
            a->ok &= kind == JSON_STRING && n && !a->author[0] && copy(a->author, sizeof a->author, text, n);
        if (kind != JSON_STRING)
            break;
        if (!strcmp(key, "id"))
            a->ok &= !a->id[0] && copy(a->id, sizeof a->id, text, n);
        else if (!strcmp(key, "summary") && !a->localized)
            a->ok &= copy(a->summary, sizeof a->summary, text, n);
        else if (!strcmp(key, "name") && !a->named)
            a->ok &= copy(a->name, sizeof a->name, text, n);
        else if (!strcmp(key, "category") || (!strcmp(key, "group") && a->category == LINK_CATEGORIES))
            a->category = category(text);
        break;
    case 4:
        if (!strcmp(above, "names") && kind == JSON_STRING && !strcmp(key, r->language)) {
            a->named = true;
            a->ok &= copy(a->name, sizeof a->name, text, n);
        } else if (!strcmp(above, "summaries") && kind == JSON_STRING && !strcmp(key, r->language)) {
            a->localized |= copy(a->summary, sizeof a->summary, text, n);
        } else if (!strcmp(above, "versions") && kind == JSON_OBJECT) {
            memset(&in->now, 0, sizeof in->now);
            in->now.good = in->now.icon_ok = true;
        } else if (!strcmp(above, "versions") && kind == JSON_CLOSE) {
            version_end(in);
        }
        break;
    case 5:
        if (!strcmp(j->key[3], "versions"))
            version_field(&in->now, key, kind, text, n);
        break;
    case 6:
        if (!strcmp(j->key[3], "versions") && !strcmp(above, "icon"))
            in->now.icon_ok = in->now.icon_ok && kind == JSON_STRING && base64(&in->now, text, n);
        break;
    }
    return true;
}

/* What the index leaves out of the shelves is as it was when this system was built, so that they
 * are there with an index from before them too. */
static void shelves(const reader_t *in)
{
    for (unsigned i = 0; i < r->count; ++i) {
        const int row = builtin(record(i)->id);
        if (row >= 0 && !in->featured)
            record(i)->featured = store_summaries[row].featured;
        if (row >= 0 && !in->fresh)
            record(i)->fresh = store_summaries[row].fresh;
    }
}

static void start_index(reader_t *in)
{
    memset(in, 0, sizeof *in);
    json_start(&in->json, event, in);
    r->used = r->count * sizeof(link_app_t);
    for (unsigned i = 0; i < r->count; ++i) {
        r->index.known[i] &= THERE | OUTSIDE;
        record(i)->fresh = false;
        record(i)->featured = 0;
    }
}

#ifdef SVC_STORE_REF
/* A pinned commit names one index for good, so the one read last is kept on the card, unmodified,
 * never an install decision. The card supplies no authority: both paths run the same parser and
 * listed() checks every offer against the signed list. A digest catches interrupted or damaged
 * reads. */
#define CACHE_DIR "/SumiOS"
#define CACHE_FILE CACHE_DIR "/store-dev.idx"

typedef struct {
    char magic[16];
    uint32_t sequence;
    char commit[40];
} cache_key_t;

static bool replay(reader_t *in, os_file_t *file, uint32_t size)
{
    uint8_t expected[32], digest[32];
    if (size <= sizeof expected || size - sizeof expected > INDEX_MAX)
        return false;
    size -= sizeof expected;
    s3_sha256_begin(&in->hash);
    while (size) {
        size_t n = size < sizeof in->block ? size : sizeof in->block;
        if (os_read(file, in->block, n) != n || !json_feed(&in->json, in->block, n))
            return false;
        s3_sha256_add(&in->hash, in->block, n);
        size -= (uint32_t)n;
        if (size && !s3_fiber_yield())
            return false;
    }
    s3_sha256_end(&in->hash, digest);
    return os_read(file, expected, sizeof expected) == sizeof expected &&
           !memcmp(expected, digest, sizeof digest) && in->format && json_end(&in->json);
}
#endif

static bool index_piece(void *context, const uint8_t *bytes, size_t n)
{
    reader_t *in = context;
    if (!json_feed(&in->json, bytes, n))
        return false;
#ifdef SVC_STORE_REF
    if (in->file) {
        if (os_write(in->file, bytes, n))
            s3_sha256_add(&in->hash, bytes, n);
        else {
            os_close(in->file);
            in->file = NULL;
        }
    }
#endif
    return true;
}

static bool download_index(reader_t *in)
{
    return store_file("sumios.json", INDEX_MAX, INDEX_SECONDS, index_piece, in) == DOWNLOAD_DONE &&
           in->format && json_end(&in->json) && !s3_fiber_cancelled();
}

static bool read_index(void)
{
    reader_t *in = &r->index.reader;
    start_index(in);
#ifdef SVC_STORE_REF
    cache_key_t key = {.magic = "SumiOS Store 1", .sequence = s3_official_sequence()};
    memcpy(key.commit, r->commit, sizeof key.commit);
    bool write = false, replace = false;
    os_entry_t entry;
    if (key.sequence && os_look(CACHE_FILE, &entry)) {
        os_file_t *file = os_open(CACHE_FILE, OS_READ);
        if (file) {
            cache_key_t old;
            replace = os_read(file, &old, sizeof old) == sizeof old &&
                      !memcmp(old.magic, key.magic, sizeof key.magic);
            bool match = replace && key.commit[0] && !memcmp(&old, &key, sizeof key);
            bool ok = match && replay(in, file, entry.size - sizeof old);
            os_close(file);
            if (ok)
                return true;
            if (match)
                start_index(in);
            write = replace;
        }
    } else if (key.sequence && os_error() == OS_NOT_FOUND)
        write = true;
    if (s3_fiber_cancelled())
        return false;

    /* Only publish a whole response. SD errors must not break an online look. */
    if (write && (replace || os_look(CACHE_DIR, &entry) || os_make_folder(CACHE_DIR))) {
        in->file = s3_temp_open();
        if (in->file) {
            s3_sha256_begin(&in->hash);
            if (!os_write(in->file, &key, sizeof key)) {
                os_close(in->file);
                in->file = NULL;
            }
        }
    }
    bool ok = download_index(in);
    if (in->file) {
        uint8_t digest[32];
        s3_sha256_end(&in->hash, digest);
        if (!ok || !os_write(in->file, digest, sizeof digest))
            os_close(in->file);
        else if (replace)
            s3_temp_replace(in->file, CACHE_FILE);
        else
            s3_temp_finish(in->file, CACHE_FILE);
        in->file = NULL;
    }
    return ok;
#else
    return download_index(in);
#endif
}

/* Every offer of the index, in the order of the list. An app without one has no record after this. */
static bool get_offers(void)
{
    if (!read_index())
        return false;
    shelves(&r->index.reader);
    unsigned n = 0;
    for (unsigned i = 0; i < r->count; ++i)
        if (r->index.known[i] & VALID) {
            if (n != i)
                *record(n) = *record(i);
            ++n;
        }
    r->count = (uint8_t)n;
    return true;
}

/* ---- Jobs ---- */

static bool online(void)
{
    return !network_ready() && !s3_fiber_cancelled();
}

static void look(void)
{
    set(LINK_STORE_CONNECTING);
    wifi_hold();
    if (!online()) {
        wifi_release();
        s3_files_release();
        if (!s3_fiber_cancelled())
            set(LINK_STORE_OFFLINE);
        return;
    }
    set(LINK_STORE_CHECKING);
    bool ok = get_list() && get_known() && get_offers();
    wifi_release();
    s3_files_release();
    if (s3_fiber_cancelled())
        return;
    if (!ok) {
        set(LINK_STORE_UNREACHABLE);
        return;
    }
    if (!++generation)
        ++generation;
    facts.token = generation;
    facts.count = r->count;
    facts.apps = record(0);
    set(LINK_STORE_READY);
}

/* A sector at a time, so flash is erased and written whole sectors. */
static bool package_piece(void *context, const uint8_t *bytes, size_t n)
{
    (void)context;
    s3_install_room_t *room = &r->install.room;
    s3_install_t *in = &r->install.in;
    if (n > in->size - in->done - r->install.have) {
        r->install.why = S3_INSTALL_DAMAGED;
        return false;
    }
    while (n) {
        uint32_t part = sizeof room->bytes - r->install.have;
        part = part < n ? part : (uint32_t)n;
        memcpy(room->bytes + r->install.have, bytes, part);
        r->install.have += part;
        bytes += part;
        n -= part;
        if (r->install.have < sizeof room->bytes && in->done + r->install.have < in->size)
            continue;
        r->install.why = s3_install_piece(room, in, r->install.file, r->install.have);
        r->install.have = 0;
        if (r->install.why)
            return false;
        facts.done = in->done;
        publish();
    }
    return true;
}

/* The same package in flash, so it opens at once. The app is there without it
 * too, so whatever this comes to is no failure of the install. */
static void copy_to_flash(const char *path, uint32_t size)
{
    s3_install_room_t *room = &r->install.room;
    os_file_t *file = os_open(path, OS_READ);
    if (!file)
        return;
    if (s3_install_head(room, file, size) && !s3_install_copy(room, size))
        while (s3_fiber_yield() && !s3_install_step(room, file) && room->done < room->size) {
        }
    os_close(file);
}

/* The most KB that a package can have now, on the card or in flash. */
static uint32_t most_room(s3_install_room_t *room, bool card)
{
    uint32_t most = 0, all;
    if (card) {
        volume_space(&most, &all);
        return most;
    }
    s3_apps_lend(room->library);
    most = s3_apps_room() / 1024;
    s3_apps_lend(NULL);
    return most;
}

static link_store_why_t no_room(uint32_t need, bool card)
{
    facts.on_card = short_on_card = card;
    facts.need_kb = (need + 1023) / 1024;
    facts.most_kb = most_room(&r->install.room, card);
    return LINK_STORE_NO_ROOM;
}

/* Why the installer failed, in the shell's words. Flash that does not take a
 * write leaves everything as it was, which "damaged" says as well. */
static link_store_why_t reason(link_app_t *a, s3_install_why_t why)
{
    switch (why) {
    case S3_INSTALL_NO_ROOM:
        return no_room(a->size, false);
    case S3_INSTALL_CARD_FULL:
        return no_room(a->size, true);
    case S3_INSTALL_CARD_ERROR:
        return LINK_STORE_CARD_ERROR;
    case S3_INSTALL_TOO_NEW:
    case S3_INSTALL_TOO_OLD: /* It calls what this system has not. */
        a->incompatible = true;
        a->state = a->state == LINK_APP_UPDATE ? LINK_APP_INSTALLED : LINK_APP_TOO_NEW;
        return LINK_STORE_NEEDS_SYSTEM;
    default:
        return LINK_STORE_DAMAGED;
    }
}

/* The line of the signed list that an offer came from, for its SHA-256. */
typedef struct {
    const link_app_t *app;
    bool found;
    official_entry_t entry;
} pick_t;

static void pick(void *context, const official_entry_t *e)
{
    pick_t *p = context;
    if (e->kind != OFFICIAL_APP || e->size != p->app->size || strcmp(e->id, p->app->id) ||
        strcmp(e->version, p->app->version))
        return;
    p->entry = *e;
    p->found = true;
}

static int fetch_package(link_app_t *a, const s3_installed_t *it, char path[LIBRARY_NAME_MAX + 7])
{
    pick_t p = {.app = a};
    if (!s3_apps_offers(pick, &p) || !p.found)
        return LINK_STORE_DAMAGED; /* Another list has come since this one was shown. */
    r->install.have = 0;
    r->install.why = s3_install_begin(&r->install.room, &r->install.in, &r->install.file, &p.entry, it, s3_card_here());
    if (r->install.why)
        return reason(a, r->install.why);
    char file[FILE_MAX + 1];
    file_of(file, a->id, a->version);
    download_result_t d = store_file(file, a->size, PACKAGE_SECONDS, package_piece, NULL);
    if (s3_fiber_cancelled())
        return LINK_STORE_STOPPED;
    if (r->install.why)
        return reason(a, r->install.why);
    if (d == DOWNLOAD_NOT_FOUND || d == DOWNLOAD_TOO_LARGE)
        return LINK_STORE_DAMAGED;
    if (d != DOWNLOAD_DONE || r->install.in.done != a->size)
        return LINK_STORE_CUT;
    set(LINK_STORE_WRITING);
    if (!s3_fiber_sleep(SHOWN))
        return LINK_STORE_STOPPED;
    r->install.why = s3_install_end(&r->install.room, &r->install.in, &r->install.file, path);
    return r->install.why ? (int)reason(a, r->install.why) : WELL;
}

/* What the owner saw may be old: the Portal and the card can change meanwhile. */
static int install_app(link_app_t *a)
{
    s3_installed_t it;
    bool there = s3_install_find(&r->install.room, a->id, &it);
    if (it.error)
        return LINK_STORE_CARD_ERROR;
    if (it.foreign)
        return LINK_STORE_CARD_FOREIGN;
    if (!there) {
        s3_apps_lend(r->install.room.library);
        int count = s3_apps_count();
        s3_apps_lend(NULL);
        if (count >= SHELL_APPS_MAX)
            return LINK_STORE_LIBRARY_FULL;
    } else if (!it.outside && catalog_compare(a->version, it.version) <= 0) {
        memcpy(a->have, it.version, sizeof a->have);
        return WELL;
    }
    if (!online())
        return s3_fiber_cancelled() ? LINK_STORE_STOPPED : LINK_STORE_CUT;
    char path[LIBRARY_NAME_MAX + 7] = "";
    int why = fetch_package(a, &it, path);
    if (r->install.file) {
        os_close(r->install.file); /* Without a name it is gone with that. */
        r->install.file = NULL;
    }
    if (why != WELL)
        return why;
    memcpy(a->have, a->version, sizeof a->have);
    a->card = path[0];
    if (path[0]) {
        copy_to_flash(path, a->size);
        look_again();
    }
    return why;
}

static void install(void)
{
    link_app_t *a = record(selected);
    wifi_hold();
    int why = s3_fiber_cancelled() ? LINK_STORE_STOPPED : install_app(a);
    wifi_release();
    s3_files_release();
    if (why == WELL) {
        a->state = LINK_APP_INSTALLED;
        set(LINK_STORE_DONE);
    } else {
        failed((link_store_why_t)why);
    }
}

static int remove_app(link_app_t *a)
{
    s3_installed_t it;
    if (s3_install_find(&r->install.room, a->id, &it)) {
        if (it.error || s3_install_absent(a->id, &it))
            return LINK_STORE_CARD_ERROR;
        if (it.foreign)
            return LINK_STORE_CARD_FOREIGN;
        bool card = it.file.name[0];
        s3_install_why_t why = s3_install_remove(a->id, &it);
        if (card)
            look_again();
        if (why)
            return reason(a, why);
    }
    a->have[0] = 0;
    a->card = s3_card_here();
    a->state = a->incompatible ? LINK_APP_TOO_NEW : LINK_APP_NEW;
    return WELL;
}

static void take_away(void)
{
    int why = remove_app(record(selected));
    if (why == WELL)
        facts.most_kb = most_room(&r->install.room, short_on_card);
    s3_files_release();
    if (why == WELL)
        set(LINK_STORE_DONE);
    else
        failed((link_store_why_t)why);
}

/* ---- Tasks ---- */

enum { JOB_LOOK, JOB_INSTALL, JOB_REMOVE };

static void work(void *arg)
{
    int job = (int)(intptr_t)arg;
    if (job == JOB_INSTALL)
        install();
    else if (job == JOB_REMOVE && s3_fiber_sleep(SHOWN))
        take_away();
    else if (job == JOB_REMOVE)
        failed(LINK_STORE_STOPPED);
    else
        look();
    worker = NULL;
}

static bool begin(int job)
{
    return xTaskCreatePinnedToCore(work, "store", SVC_TASK_STACK, (void *)(intptr_t)job, 3, &worker, 0) == pdPASS;
}

/* Cancels the job and steps it to its end. */
static bool finish(void)
{
    s3_fiber_t *f = svc_task_fiber(worker);
    if (!f)
        return true;
    s3_fiber_cancel(f);
    for (unsigned i = 0; i < SVC_ROOM_RECALL_STEPS && worker && !s3_fiber_self(); ++i)
        s3_fiber_step(f, f->now);
    return !worker;
}

/* ---- Calls ---- */

bool svc_store_facts(link_store_t *out)
{
    bool fresh = copied != version;
    if (fresh)
        *out = facts;
    copied = version;
    return fresh;
}

void svc_store_look(void *room, const char *language)
{
    if (!finish())
        return;
    r = room;
    memset(r->language, 0, sizeof r->language);
    memcpy(r->language, language, strnlen(language, sizeof r->language - 1));
    facts = (link_store_t){.state = LINK_STORE_CONNECTING};
    publish();
    if (!begin(JOB_LOOK))
        set(LINK_STORE_UNREACHABLE);
}

/* The app of a request, if that was chosen from the list that shows. */
static link_app_t *chosen(unsigned i, uint32_t token)
{
    if (!r || worker || !facts.apps || token != facts.token || i >= facts.count)
        return NULL;
    selected = facts.app = (uint8_t)i;
    facts.done = facts.need_kb = facts.most_kb = 0;
    return record(i);
}

void svc_store_install(unsigned i, uint32_t token)
{
    const link_app_t *a = chosen(i, token);
    if (!a || a->card_error || a->card_foreign || (a->state != LINK_APP_NEW && a->state != LINK_APP_UPDATE)) {
        svc_store_refuse();
        return;
    }
    set(LINK_STORE_DOWNLOADING);
    if (!begin(JOB_INSTALL))
        failed(LINK_STORE_STOPPED);
}

void svc_store_remove(unsigned i, uint32_t token)
{
    const link_app_t *a = chosen(i, token);
    if (!a || a->card_error || a->card_foreign || (a->state != LINK_APP_INSTALLED && a->state != LINK_APP_UPDATE)) {
        svc_store_refuse();
        return;
    }
    if (!a->card) {
        take_away();
        return;
    }
    set(LINK_STORE_WRITING);
    if (!begin(JOB_REMOVE))
        failed(LINK_STORE_STOPPED);
}

void svc_store_refuse(void)
{
    if (r && !worker && facts.apps)
        failed(LINK_STORE_STOPPED);
}

void svc_store_stop(void)
{
    if (facts.state >= LINK_STORE_READY)
        finish();
}

bool svc_store_close(void)
{
    if (!finish())
        return false;
    r = NULL;
    if (facts.state != LINK_STORE_CLOSED) {
        facts = (link_store_t){.state = LINK_STORE_CLOSED};
        publish();
    }
    return true;
}

bool svc_store_open(void)
{
    return r;
}

bool svc_store_busy(void)
{
    return worker;
}
