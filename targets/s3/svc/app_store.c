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
    SHOWN = 60, /* ms for a picture before the last step. */
};
/* Older indexes omit needs. The installer always checks the header. */
enum { VERSION = 1, API = 2, SIZE = 4, SHA256 = 8, FILE_ = 16, REQUIRED = 31 };
enum { UPDATES, NEW, REST, GROUPS };
enum { WELL = -1 }; /* Or a link_store_why_t. */

/* An app on the list, and what is here of it. */
typedef struct {
    char id[16], have[16];
    char newest[16];               /* On the list, whatever its interface. */
    bool there, card, error, foreign, outside; /* As in s3_installed_t. */
    bool seen, valid;              /* In the index, and as an offer. */
    uint8_t group, rank;           /* The rank is among all that show. */
} known_t;

typedef struct {
    char version[16], file[LINK_APP_FILE_MAX + 1];
    uint32_t api, size, needs;
    uint8_t sha256[32];
    uint8_t fields;
    bool good, icon_ok;
    uint16_t icon_size;
    uint8_t icon[LINK_APP_ICON_MAX];
} version_t;

typedef struct {
    json_t json;
    os_file_t *file;
    s3_sha256_t hash;
    uint8_t block[2048];
    bool format, active;
    /* The app being read, with its best version so far. */
    bool ok, named, localized;
    enum { NONE, OTHER, RUNS } best;
    char requires[16]; /* Newest version for a newer system. */
    link_app_t app;
    version_t now;
} reader_t;

/* The offers stay, the rest is one job's at a time. */
typedef struct {
    link_app_t apps[LINK_APPS_MAX];
    link_store_item_t directory[LINES];
    char language[4];
    bool cached, indexed;
    uint32_t library_generation, list_sequence;
#ifdef SVC_STORE_REF
    char commit[41]; /* Shared by the signed list, all pages and their packages. */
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
            known_t known[LINES];
            uint8_t line_count, count;
            uint16_t filled; /* Bit i: apps[i] has its offer. */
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
} room_t;
_Static_assert(sizeof(room_t) <= SVC_STORE_ROOM, "the Store works in the room");
_Static_assert((int)LINES <= UINT8_MAX && LINK_APPS_MAX <= 16, "a rank, and a bit for each offer");

static room_t *r;
static link_store_t facts;
static uint32_t version, copied, generation, page;
static TaskHandle_t worker;
static uint8_t selected;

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
    char url[sizeof SVC_STORE_REPO + 41 + LINK_APP_FILE_MAX];
    int n = r->commit[0] ? snprintf(url, sizeof url, SVC_STORE_REPO "%s/%s", r->commit, file)
                         : snprintf(url, sizeof url, SVC_STORE_SOURCE "%s", file);
#else
    char url[sizeof SVC_STORE_SOURCE + LINK_APP_FILE_MAX];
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

static void line(void *context, const official_entry_t *e)
{
    (void)context;
    if (e->kind != OFFICIAL_APP || r->index.line_count == LINES)
        return;
    r->index.lines[r->index.line_count++] = *e;
    known_t *k = r->index.known;
    unsigned i = 0;
    while (i < r->index.count && strcmp(k[i].id, e->id))
        ++i;
    if (i == r->index.count) {
        k[r->index.count++] = (known_t){0};
        memcpy(k[i].id, e->id, sizeof k[i].id);
    }
    if (!k[i].newest[0] || catalog_compare(e->version, k[i].newest) > 0)
        memcpy(k[i].newest, e->version, sizeof k[i].newest);
}

static uint8_t group(const known_t *k, const char *offered)
{
    return !k->there ? NEW :
           k->outside || (k->have[0] && catalog_compare(offered, k->have) > 0) ? UPDATES : REST;
}

/* The launcher's list with what is on the card now. */
static void look_again(void)
{
    s3_apps_lend(r->look.library);
    s3_apps_look(r->look.work, false);
    s3_apps_lend(NULL);
}

/* What is here of each app on the list, also after a change in its folder on
 * the card. The version tells its group unless sumios.json says otherwise. */
static bool get_known(bool look)
{
    if (look && s3_card_here())
        look_again();
    const bool card = s3_card_here();
    r->index.line_count = r->index.count = 0;
    if (!s3_apps_offers(line, NULL))
        return false;
    for (known_t *k = r->index.known; k < r->index.known + r->index.count; ++k) {
        s3_installed_t it;
        k->there = s3_install_find(&r->index.find, k->id, &it);
        k->card = k->there ? it.file.name[0] != 0 : card;
        k->error = it.error;
        k->foreign = it.foreign;
        k->outside = it.outside;
        memcpy(k->have, it.version, sizeof k->have);
        k->group = group(k, k->newest);
        if (!s3_fiber_yield())
            return false;
    }
    return true;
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

/* Only a path below the source: no other host, and no way up. */
static bool file_ok(const char *file)
{
    if (*file == '/')
        return false;
    for (const char *p = file; *p; ++p)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
              *p == '-' || *p == '_' || *p == '/' || (*p == '.' && p[1] != '.')))
            return false;
    return *file != 0;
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
    link_app_t *a = &in->app;
    if (!v->good || (v->fields & REQUIRED) != REQUIRED || !listed(a->id, v))
        return;
    bool runs = v->api == SUMIOS_API && v->needs <= s3_apps_services();
    if (!runs && v->api >= SUMIOS_API &&
        (!in->requires[0] || catalog_compare(v->version, in->requires) > 0))
        memcpy(in->requires, v->version, sizeof in->requires);
    if (in->best > (runs ? RUNS : OTHER) ||
        (in->best == (runs ? RUNS : OTHER) && catalog_compare(v->version, a->version) <= 0))
        return;
    in->best = runs ? RUNS : OTHER;
    memcpy(a->version, v->version, sizeof a->version);
    memcpy(a->file, v->file, sizeof a->file);
    memcpy(a->sha256, v->sha256, sizeof a->sha256);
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

static void translate(reader_t *in)
{
    unsigned l = 0;
    while (l < STORE_LANGUAGES && strcmp(r->language, store_languages[l]))
        ++l;
    if (in->localized || l == STORE_LANGUAGES)
        return;
    uint32_t h = hash_of(in->app.summary);
    for (unsigned i = 0; i < sizeof store_summaries / sizeof *store_summaries; ++i) {
        const char *text = store_summaries[i].text[l];
        if (text && store_summaries[i].english == h && !strcmp(store_summaries[i].id, in->app.id)) {
            copy(in->app.summary, sizeof in->app.summary, text, strlen(text));
            return;
        }
    }
}

static void app_end(reader_t *in)
{
    link_app_t *a = &in->app;
    known_t *k = r->index.known, *end = k + r->index.count;
    while (k < end && strcmp(k->id, a->id))
        ++k;
    if (k == end)
        return;
    unsigned slot = k->rank % LINK_APPS_MAX;
    bool here = k->rank / LINK_APPS_MAX == page;
    if (k->seen) { /* Twice, so which one counts is not known. */
        k->valid = false;
        if (here)
            r->index.filled &= (uint16_t)~(1u << slot);
        return;
    }
    k->seen = true;
    if (!in->ok || !a->name[0] || in->best == NONE)
        return;
    k->valid = true;
    k->group = in->best == RUNS ? group(k, a->version) : k->there ? REST : NEW;
    a->state = k->group == UPDATES ? LINK_APP_UPDATE : k->there ? LINK_APP_INSTALLED :
               in->best == RUNS ? LINK_APP_NEW : LINK_APP_TOO_NEW;
    link_store_item_t *item = &r->directory[k - r->index.known];
    memcpy(item->id, a->id, sizeof item->id);
    memcpy(item->name, a->name, sizeof item->name);
    item->state = a->state;
    if (!here)
        return;
    translate(in);
    memcpy(a->have, k->have, sizeof a->have);
    a->incompatible = in->best != RUNS;
    a->newer_system = in->requires[0] && catalog_compare(in->requires, a->version) > 0;
    a->card = k->card;
    a->card_error = k->error;
    a->card_foreign = k->foreign;
    r->apps[slot] = *a;
    r->index.filled |= (uint16_t)(1u << slot);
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
        ok = copy(v->file, sizeof v->file, text, n) && file_ok(v->file);
    v->good &= ok;
    v->fields |= (uint8_t)(1u << f);
}

static bool event(void *context, const json_t *j, json_kind_t kind, const char *text, size_t n)
{
    reader_t *in = context;
    link_app_t *a = &in->app;
    uint32_t format;
    if (j->depth == 1 && !strcmp(json_key(j), "format"))
        in->format = kind == JSON_NUMBER && json_whole(text, 255, &format) && format == 1;
    if (j->depth < 2 || strcmp(j->key[1], "apps") || (j->depth > 2 && !in->active))
        return true;
    const char *key = json_key(j), *above = j->key[j->depth - 1];
    switch (j->depth) {
    case 2:
        if (kind == JSON_OBJECT) {
            in->active = in->ok = true;
            in->named = in->localized = false;
            in->best = NONE;
            in->requires[0] = 0;
            memset(a, 0, sizeof *a);
        } else if (kind == JSON_CLOSE && in->active) {
            in->active = false;
            app_end(in);
        }
        break;
    case 3:
        /* The shell calls an app without an author official, so one that is there and cannot be
         * shown leaves no offer. */
        if (!strcmp(key, "author"))
            in->ok &= kind == JSON_STRING && n && !a->author[0] && copy(a->author, sizeof a->author, text, n);
        if (kind != JSON_STRING)
            break;
        if (!strcmp(key, "id"))
            in->ok &= !a->id[0] && copy(a->id, sizeof a->id, text, n);
        else if (!strcmp(key, "summary") && !in->localized)
            in->ok &= copy(a->summary, sizeof a->summary, text, n);
        else if (!strcmp(key, "name") && !in->named)
            in->ok &= copy(a->name, sizeof a->name, text, n);
        break;
    case 4:
        if (!strcmp(above, "names") && kind == JSON_STRING && !strcmp(key, r->language)) {
            in->named = true;
            in->ok &= copy(a->name, sizeof a->name, text, n);
        } else if (!strcmp(above, "summaries") && kind == JSON_STRING && !strcmp(key, r->language)) {
            in->localized |= copy(a->summary, sizeof a->summary, text, n);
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

/* Gives every app its place: by group, then as on the list. With `sure` only
 * the offers that the index has. Returns how many there are. */
static uint32_t place(bool sure)
{
    uint32_t rank = 0;
    for (unsigned g = 0; g < GROUPS; ++g)
        for (known_t *k = r->index.known; k < r->index.known + r->index.count; ++k)
            if (k->group == g && (k->valid || !sure))
                k->rank = (uint8_t)rank++;
    return rank;
}

/* Cache the unmodified index, never an install decision. The card supplies no
 * authority: both paths run the same parser and listed() checks every offer
 * against the signed list. A digest catches interrupted or damaged reads. */
#define CACHE_DIR "/SumiOS"
#ifdef S3_STORE_DEV
#define CACHE_FILE CACHE_DIR "/store-dev.idx"
#else
#define CACHE_FILE CACHE_DIR "/store.idx"
#endif

typedef struct {
    char magic[16];
    uint32_t sequence;
    char commit[40];
} cache_key_t;

static void start_index(reader_t *in)
{
    memset(in, 0, sizeof *in);
    json_start(&in->json, event, in);
    r->index.filled = 0;
    for (known_t *k = r->index.known; k < r->index.known + r->index.count; ++k)
        k->seen = k->valid = false;
}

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

static bool index_piece(void *context, const uint8_t *bytes, size_t n)
{
    reader_t *in = context;
    if (!json_feed(&in->json, bytes, n))
        return false;
    if (in->file) {
        if (os_write(in->file, bytes, n))
            s3_sha256_add(&in->hash, bytes, n);
        else {
            os_close(in->file);
            in->file = NULL;
        }
    }
    return true;
}

/* Without a resolved revision, refresh the index once each time the Store
 * opens. A pinned commit can also reuse the previous session's complete file. */
static bool read_index(bool local_only)
{
    reader_t *in = &r->index.reader;
    cache_key_t key = {.magic = "SumiOS Store 1", .sequence = s3_official_sequence()};
#ifdef SVC_STORE_REF
    if (r->commit[0])
        memcpy(key.commit, r->commit, sizeof key.commit);
#endif
    start_index(in);
    bool write = false, replace = false;
    os_entry_t entry;
    if (key.sequence && os_look(CACHE_FILE, &entry)) {
        os_file_t *file = os_open(CACHE_FILE, OS_READ);
        if (file) {
            cache_key_t old;
            replace = os_read(file, &old, sizeof old) == sizeof old &&
                      !memcmp(old.magic, key.magic, sizeof key.magic);
            bool match = replace && (r->cached || key.commit[0]) && !memcmp(&old, &key, sizeof key);
            bool ok = match && replay(in, file, entry.size - sizeof old);
            os_close(file);
            if (ok) {
                r->cached = true;
                return true;
            }
            if (match)
                start_index(in);
            write = replace;
        }
    } else if (key.sequence && os_error() == OS_NOT_FOUND)
        write = true;
    if (local_only || s3_fiber_cancelled())
        return false;

    /* Only publish a whole response. SD errors must not break an online look. */
    r->cached = false;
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
    bool ok = store_file("sumios.json", INDEX_MAX, INDEX_SECONDS, index_piece, in) == DOWNLOAD_DONE &&
              in->format && json_end(&in->json) && !s3_fiber_cancelled();
    if (in->file) {
        uint8_t digest[32];
        s3_sha256_end(&in->hash, digest);
        if (!ok || !os_write(in->file, digest, sizeof digest))
            os_close(in->file);
        else
            r->cached = replace ? s3_temp_replace(in->file, CACHE_FILE) : s3_temp_finish(in->file, CACHE_FILE);
        in->file = NULL;
    }
    return ok;
}

/* What belongs on the page is known for sure only after the index. Up to then
 * the versions on the list say it, and they are nearly always right. */
static bool get_page(uint32_t *total, bool local_only)
{
    place(false);
    if (!read_index(local_only))
        return false;
    bool same = true;
    known_t *k = r->index.known, *end = k + r->index.count;
    for (; k < end; ++k)
        k->seen = k->valid && k->rank / LINK_APPS_MAX == page; /* It has its place. */
    *total = place(true);
    for (k = r->index.known; k < end; ++k)
        if (k->valid)
            same &= k->seen == (k->rank / LINK_APPS_MAX == page);
    if (!same) {
        /* Those that are hidden have no place on any page. */
        for (k = r->index.known; k < end; ++k)
            if (!k->valid)
                k->rank = UINT8_MAX;
        if (!read_index(local_only))
            return false;
        for (*total = 0, k = r->index.known; k < end; ++k)
            *total += k->valid;
    }
    unsigned n = 0;
    for (unsigned i = 0; i < LINK_APPS_MAX; ++i)
        if (r->index.filled >> i & 1) {
            if (n != i)
                r->apps[n] = r->apps[i];
            ++n;
        }
    facts.count = (uint8_t)n;
    /* Compact in list order after resolving hidden, duplicate and incompatible versions. */
    n = 0;
    for (unsigned i = 0; i < r->index.count; ++i) {
        const known_t *entry = &r->index.known[i];
        if (!entry->valid)
            continue;
        r->directory[n] = r->directory[i];
        r->directory[n++].page = entry->rank / LINK_APPS_MAX;
    }
    return true;
}

/* ---- Jobs ---- */

static bool online(void)
{
    return !network_ready() && !s3_fiber_cancelled();
}

static void look(bool fetch)
{
    uint32_t total = 0;
    bool ok = false;
    if (!fetch && r->cached) {
        /* Keeping the last scan avoids opening every installed package again.
         * Installs/removals reuse its storage and invalidate it in chosen(). */
        bool reuse = r->indexed && r->library_generation == s3_apps_generation() &&
                     r->list_sequence == s3_official_sequence();
        r->indexed = false;
        ok = (reuse || get_known(false)) && get_page(&total, true);
    }
    if (!ok && !s3_fiber_cancelled()) {
        r->cached = false;
        if (!fetch)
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
        ok = (!fetch || get_list()) && get_known(fetch) && get_page(&total, false);
        wifi_release();
    }
    s3_files_release();
    if (s3_fiber_cancelled())
        return;
    if (!ok) {
        set(LINK_STORE_UNREACHABLE);
        return;
    }
    r->indexed = true;
    r->library_generation = s3_apps_generation();
    r->list_sequence = s3_official_sequence();
    if (!++generation)
        ++generation;
    facts.token = generation;
    facts.page = page;
    facts.total = total;
    facts.apps = r->apps;
    facts.directory = r->directory;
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

static void no_room(uint32_t need, uint32_t most)
{
    facts.need_kb = (need + 1023) / 1024;
    facts.most_kb = most;
}

/* Why the installer failed, in the shell's words. Flash that does not take a
 * write leaves everything as it was, which "damaged" says as well. */
static link_store_why_t reason(link_app_t *a, s3_install_why_t why)
{
    uint32_t most = 0, all;
    switch (why) {
    case S3_INSTALL_NO_ROOM:
        s3_apps_lend(r->install.room.library);
        most = s3_apps_room() / 1024;
        s3_apps_lend(NULL);
        no_room(a->size, most);
        return LINK_STORE_NO_ROOM;
    case S3_INSTALL_CARD_FULL:
        volume_space(&most, &all);
        no_room(a->size, most);
        return LINK_STORE_NO_ROOM;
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

static int fetch_package(link_app_t *a, const s3_installed_t *it, char path[LIBRARY_NAME_MAX + 7])
{
    official_entry_t e = {.kind = OFFICIAL_APP, .size = a->size};
    memcpy(e.id, a->id, sizeof e.id);
    memcpy(e.version, a->version, sizeof e.version);
    memcpy(e.sha256, a->sha256, sizeof e.sha256);
    r->install.have = 0;
    r->install.why = s3_install_begin(&r->install.room, &r->install.in, &r->install.file, &e, it, s3_card_here());
    if (r->install.why)
        return reason(a, r->install.why);
    download_result_t d = store_file(a->file, a->size, PACKAGE_SECONDS, package_piece, NULL);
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
    link_app_t *a = &r->apps[selected];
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
    int why = remove_app(&r->apps[selected]);
    s3_files_release();
    if (why == WELL)
        set(LINK_STORE_DONE);
    else
        failed((link_store_why_t)why);
}

/* ---- Tasks ---- */

enum { JOB_FETCH, JOB_PAGE, JOB_INSTALL, JOB_REMOVE };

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
        look(job == JOB_FETCH);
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

void svc_store_look(void *room, const char *language, uint32_t at, bool fetch)
{
    if (!finish())
        return;
    bool fresh = fetch || r != room;
    r = room;
    if (fresh) {
        r->cached = r->indexed = false;
#ifdef SVC_STORE_REF
        r->commit[0] = 0;
#endif
    }
    page = at;
    memset(r->language, 0, sizeof r->language);
    memcpy(r->language, language, strnlen(language, sizeof r->language - 1));
    facts = (link_store_t){.state = r->cached ? LINK_STORE_READING : LINK_STORE_CONNECTING, .page = at};
    publish();
    if (!begin(fetch ? JOB_FETCH : JOB_PAGE))
        set(LINK_STORE_UNREACHABLE);
}

/* The app of a request, if that was chosen from the page that shows. */
static link_app_t *chosen(unsigned i, uint32_t token)
{
    if (!r || worker || !facts.apps || token != facts.token || i >= facts.count)
        return NULL;
    r->indexed = false;
    selected = facts.app = (uint8_t)i;
    facts.done = facts.need_kb = facts.most_kb = 0;
    return &r->apps[i];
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
