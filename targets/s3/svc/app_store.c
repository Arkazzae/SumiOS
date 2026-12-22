/* The network part of the release's Store on a fiber, for the native image.
 *
 * The index is read as it downloads with components/update's JSON reader
 * and the release's rules: format 1; an app needs a valid id and a name; of
 * its versions, newest first, the first one whose interface this system
 * runs is kept, else the first one; a version needs all of version, api,
 * size, sha256 and a file that is relative or https. A second offer of the
 * same id makes it ambiguous, and it is not installed.
 *
 * An install reads the index again for that one id, as the release does for
 * the Portal, so the list itself keeps no addresses. */
#include "app_store.h"
#include <string.h>
#include "net.h"
#include "svc.h"
#include "system_update.h"
#include "tasks.h"
#include "../fiber.h"
#include "../boot/loader/sha256.h"
#include "../../../sdk/package.h"
#include "board/keyboard.h"
#include "freertos/task.h"
#include "radio/radio.h"
#include "sumios/app.h"
#include "system/settings.h"
#include "update/json.h"

enum { JOB_LOOK, JOB_INSTALL };
enum { ONLINE_MS = 20000, OFFLINE_MS = 1000, INDEX_MAX = 4 * 1024 * 1024, INDEX_SECONDS = 120,
       PACKAGE_SECONDS = 5 * 60 };
/* What a version has to say, as in the release. */
enum { VERSION = 1, API = 2, SIZE = 4, SHA256 = 8, FILE_ = 16, ALL = 31 };
/* Where os_package_t keeps what is checked. */
_Static_assert(offsetof(os_package_t, size) == 8 && offsetof(os_package_t, id) == 36 &&
               offsetof(os_package_t, version) == 84, "package header");

static const svc_store_board_t *board;
static link_store_t facts;
static uint32_t version, copied, generation;
static svc_store_offer_t offers[SVC_STORE_PACKAGES];
static uint32_t twice; /* bit i: package i is offered more than once */
static char source[SVC_STORE_SOURCE_MAX + 1];
static bool busy, stop, closing;
static unsigned selected;
static TaskHandle_t worker;

/* ---- Facts ------------------------------------------------------------------ */

static void publish(void)
{
    version++;
    keyboard_wake();
}

static void set(link_store_state_t state, link_store_why_t why)
{
    facts.state = (uint8_t)state;
    facts.why = (uint8_t)why;
    publish();
}

static void progress(uint32_t done, uint32_t size)
{
    bool shown = done / 1024 == facts.done / 1024 && done != size;
    facts.done = done;
    if (!shown)
        publish();
}

/* ---- The index ------------------------------------------------------------------ */

typedef struct {
    char version[16];
    uint32_t api, size;
    uint8_t sha256[32];
    char file[LINK_APP_FILE_MAX + 1];
} version_t;

typedef struct {
    json_t json;
    const char *wanted; /* one id for an install, NULL for the whole list */
    uint32_t bytes, total;
    unsigned matches;
    bool format, active;
    /* The app being read. */
    char id[16];
    bool valid_id, has_name, app_ok, seen, chosen;
    /* Its version being read, and the one kept. */
    uint8_t fields;
    bool good;
    version_t now, kept;
    version_t match; /* the kept version of the wanted id */
} reader_t;

static bool copy(char *out, size_t size, const char *text, size_t n)
{
    if (n >= size)
        return false;
    memcpy(out, text, n + 1);
    return true;
}

static bool id_ok(const char *id)
{
    if (!*id)
        return false;
    for (; *id; id++)
        if (!((*id >= 'a' && *id <= 'z') || (*id >= '0' && *id <= '9') || *id == '-'))
            return false;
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

/* Relative to the index, or https. The native string functions have no strstr. */
static bool file_ok(const char *file)
{
    if (!strncmp(file, "https://", 8))
        return file[8] != 0;
    for (const char *p = file; *p; ++p)
        if (p[0] == ':' && p[1] == '/' && p[2] == '/')
            return false;
    return *file != 0;
}

static int package_of(const char *id)
{
    for (unsigned i = 0; i < board->count; ++i)
        if (!strcmp(board->names[i], id))
            return (int)i;
    return -1;
}

/* The pin as bytes: the loader keeps it as eight big-endian words. */
static bool pinned(const image_t *pin, uint32_t size, const uint8_t sha256[32])
{
    if (!pin || pin->size != size)
        return false;
    for (unsigned j = 0; j < 32; ++j)
        if (sha256[j] != (uint8_t)(pin->digest[j / 4] >> (24 - 8 * (j % 4))))
            return false;
    return true;
}

static void version_end(reader_t *r)
{
    bool runs = r->now.api >= 1 && r->now.api <= SUMIOS_API;
    if (!r->good || r->fields != ALL)
        return;
    if (!r->chosen && (runs || !r->seen))
        r->kept = r->now;
    r->seen = true;
    r->chosen |= runs;
}

static void app_end(reader_t *r)
{
    if (!r->app_ok || !r->seen || !r->valid_id || !r->has_name)
        return;
    r->total++;
    if (r->wanted) {
        if (!strcmp(r->wanted, r->id)) {
            r->matches++;
            r->match = r->kept;
        }
        return;
    }
    int i = package_of(r->id);
    if (i < 0)
        return;
    svc_store_offer_t *o = &offers[i];
    if ((twice >> i & 1) || o->version[0]) {
        /* Twice in one index: neither is installed. */
        twice |= 1u << i;
        *o = (svc_store_offer_t){.state = LINK_APP_TOO_NEW};
        return;
    }
    memcpy(o->version, r->kept.version, sizeof o->version);
    bool runs = r->kept.api >= 1 && r->kept.api <= SUMIOS_API;
    if (!runs || !pinned(board->pin((unsigned)i), r->kept.size, r->kept.sha256))
        o->state = LINK_APP_TOO_NEW;
    else
        o->state = board->present && board->present((unsigned)i) ? LINK_APP_INSTALLED
                                                                   : LINK_APP_NEW;
}

static void version_field(reader_t *r, const char *key, json_kind_t kind, const char *text,
                          size_t n)
{
    static const char *const keys[] = {"version", "api", "size", "sha256", "file"};
    int f = 0;
    while (f < 5 && strcmp(key, keys[f]))
        f++;
    if (f == 5)
        return;
    bool ok = kind == (f == 1 || f == 2 ? JSON_NUMBER : JSON_STRING);
    if (ok && f == 0)
        ok = copy(r->now.version, sizeof r->now.version, text, n) && n;
    else if (ok && f == 1)
        ok = json_whole(text, 0xffff, &r->now.api);
    else if (ok && f == 2)
        ok = json_whole(text, OS_APP_PAGE, &r->now.size) && r->now.size;
    else if (ok && f == 3)
        ok = hex(r->now.sha256, text, n);
    else if (ok)
        ok = copy(r->now.file, sizeof r->now.file, text, n) && file_ok(r->now.file);
    r->good &= ok;
    r->fields |= (uint8_t)(1 << f);
}

static bool event(void *context, const json_t *j, json_kind_t kind, const char *text, size_t n)
{
    reader_t *r = context;
    uint32_t format;
    if (j->depth == 1 && !strcmp(json_key(j), "format"))
        r->format = kind == JSON_NUMBER && json_whole(text, 255, &format) && format == 1;
    if (j->depth < 2 || strcmp(j->key[1], "apps") || (j->depth > 2 && !r->active))
        return !stop;
    const char *key = json_key(j), *above = j->key[j->depth - 1];
    switch (j->depth) {
    case 2:
        if (kind == JSON_OBJECT) {
            r->active = true;
            r->id[0] = 0;
            r->valid_id = r->has_name = r->seen = r->chosen = false;
            r->app_ok = true;
        } else if (kind == JSON_CLOSE && r->active) {
            r->active = false;
            app_end(r);
        }
        break;
    case 3:
        if (kind != JSON_STRING)
            break;
        if (!strcmp(key, "id")) {
            r->valid_id = copy(r->id, sizeof r->id, text, n) && id_ok(r->id);
            r->app_ok &= r->valid_id;
        } else if (!strcmp(key, "name")) {
            r->has_name |= n && *text;
            r->app_ok &= n < 32;
        }
        break;
    case 4:
        if (!strcmp(above, "versions") && kind == JSON_OBJECT) {
            r->fields = 0;
            r->good = true;
            r->now = (version_t){0};
        } else if (!strcmp(above, "versions") && kind == JSON_CLOSE) {
            version_end(r);
        }
        break;
    case 5:
        if (!strcmp(j->key[3], "versions"))
            version_field(r, key, kind, text, n);
        break;
    }
    return !stop;
}

static bool feed(void *context, const uint8_t *bytes, size_t size)
{
    reader_t *r = context;
    if (stop || size > INDEX_MAX - r->bytes)
        return false;
    r->bytes += (uint32_t)size;
    return json_feed(&r->json, bytes, size);
}

/* A whole index of this format, read into the offers or, with wanted,
 * into r->match. */
static bool read_index(reader_t *r, const char *wanted)
{
    *r = (reader_t){.wanted = wanted};
    json_start(&r->json, event, r);
    char url[SVC_STORE_SOURCE_MAX + sizeof "sumios.json"];
    size_t n = strlen(source);
    memcpy(url, source, n);
    memcpy(url + n, "sumios.json", sizeof "sumios.json");
    download_result_t d = download(url, INDEX_MAX, INDEX_SECONDS, feed, r);
    return d == DOWNLOAD_DONE && r->format && json_end(&r->json);
}

/* ---- Jobs ------------------------------------------------------------------------- */

/* Holds Wi-Fi and waits until it is online. The caller releases it. */
static bool online(void)
{
    wifi_hold();
    if (!settings_current()->wifi)
        return false;
    for (uint32_t ms = 0; !stop && ms < ONLINE_MS; ms += 100) {
        if (svc_net_online())
            return true;
        if (ms > OFFLINE_MS)
            return false;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return false;
}

/* A system update and the store do not download at once. */
static void wait_for_update(void)
{
    while (svc_update_busy() && !stop)
        vTaskDelay(pdMS_TO_TICKS(100));
}

static void look(void)
{
    wait_for_update();
    if (stop)
        return;
    twice = 0;
    for (unsigned i = 0; i < SVC_STORE_PACKAGES; ++i)
        offers[i] = (svc_store_offer_t){.state = LINK_APP_TOO_NEW};
    if (!online()) {
        wifi_release();
        set(stop ? LINK_STORE_CLOSED : LINK_STORE_OFFLINE, 0);
        return;
    }
    set(LINK_STORE_CHECKING, 0);
    reader_t r;
    bool ok = read_index(&r, NULL);
    wifi_release();
    if (stop || closing)
        return;
    if (!ok) {
        set(LINK_STORE_UNREACHABLE, 0);
        return;
    }
    unsigned count = 0;
    for (unsigned i = 0; i < board->count; ++i)
        count += offers[i].version[0] != 0;
    if (!++generation)
        generation++;
    facts.token = generation;
    facts.total = r.total;
    facts.count = (uint8_t)count;
    set(LINK_STORE_READY, 0);
}

typedef struct {
    uint8_t *to;
    uint32_t size, got;
    s3_sha256_t hash;
} package_t;

static bool piece(void *context, const uint8_t *bytes, size_t n)
{
    package_t *p = context;
    if (stop || n > p->size - p->got)
        return false;
    memcpy(p->to + p->got, bytes, n);
    s3_sha256_add(&p->hash, bytes, n);
    p->got += (uint32_t)n;
    progress(p->got, p->size);
    return true;
}

/* The header names what the index named. */
static bool header_ok(const uint8_t *bytes, uint32_t size, const char *id, const char *v)
{
    os_package_t h;
    if (size < sizeof h)
        return false;
    memcpy(&h, bytes, sizeof h);
    return h.magic == OS_PACKAGE_MAGIC && h.size == size && !strncmp(h.id, id, sizeof h.id) &&
           !strncmp(h.version, v, sizeof h.version);
}

static link_store_why_t fetch(unsigned i, const image_t *pin, uint8_t *buffer, bool *done)
{
    reader_t r;
    const char *id = board->names[i];
    if (!read_index(&r, id))
        return stop ? LINK_STORE_STOPPED : LINK_STORE_CUT;
    bool runs = r.match.api >= 1 && r.match.api <= SUMIOS_API;
    if (r.matches != 1 || !runs || !pinned(pin, r.match.size, r.match.sha256) ||
        strcmp(r.match.version, offers[i].version))
        return LINK_STORE_DAMAGED;
    char url[SVC_URL_MAX + 1];
    bool absolute = !strncmp(r.match.file, "https://", 8);
    size_t a = absolute ? 0 : strlen(source), b = strlen(r.match.file);
    if (a + b >= sizeof url)
        return LINK_STORE_DAMAGED;
    memcpy(url, source, a);
    memcpy(url + a, r.match.file, b + 1);
    package_t p = {.to = buffer, .size = pin->size};
    s3_sha256_begin(&p.hash);
    download_result_t d = download(url, pin->size, PACKAGE_SECONDS, piece, &p);
    uint8_t digest[32];
    s3_sha256_end(&p.hash, digest);
    if (stop)
        return LINK_STORE_STOPPED;
    if (d == DOWNLOAD_STOPPED || d == DOWNLOAD_TOO_LARGE || d == DOWNLOAD_NOT_FOUND)
        return LINK_STORE_DAMAGED;
    if (d != DOWNLOAD_DONE || p.got != pin->size)
        return LINK_STORE_CUT;
    if (memcmp(digest, r.match.sha256, sizeof digest) || !pinned(pin, p.got, digest) ||
        !header_ok(buffer, p.got, id, r.match.version))
        return LINK_STORE_DAMAGED;
    set(LINK_STORE_WRITING, 0);
    if (!board->stage(i, buffer)) {
        facts.need_kb = (pin->size + 1023) / 1024;
        facts.most_kb = 0;
        return LINK_STORE_NO_ROOM;
    }
    *done = true;
    return 0;
}

static void install(unsigned i)
{
    wait_for_update();
    const image_t *pin = board->pin(i);
    uint8_t *buffer = pin && !stop ? board->buffer(pin->size) : NULL;
    link_store_why_t why = LINK_STORE_STOPPED;
    bool done = false;
    if (stop) {
        why = LINK_STORE_STOPPED;
    } else if (!buffer) {
        facts.need_kb = pin ? (pin->size + 1023) / 1024 : 0;
        facts.most_kb = 0;
        why = LINK_STORE_NO_ROOM;
    } else {
        if (!online())
            why = stop ? LINK_STORE_STOPPED : LINK_STORE_CUT;
        else
            why = fetch(i, pin, buffer, &done);
        wifi_release();
    }
    if (closing)
        return;
    if (done) {
        offers[i].state = LINK_APP_INSTALLED;
        set(LINK_STORE_DONE, 0);
    } else {
        set(LINK_STORE_FAILED, why);
    }
}

static void work(void *arg)
{
    int job = (int)(intptr_t)arg;
    if (job == JOB_LOOK)
        look();
    else
        install(selected);
    if (closing) {
        facts = (link_store_t){.state = LINK_STORE_CLOSED};
        publish();
    }
    closing = false;
    busy = false;
    worker = NULL;
}

static bool begin(int job)
{
    if (busy || !board)
        return false;
    busy = true;
    stop = closing = false;
    if (xTaskCreatePinnedToCore(work, "store", SVC_TASK_STACK, (void *)(intptr_t)job, 3, &worker,
                                0) == pdPASS)
        return true;
    busy = false;
    worker = NULL;
    return false;
}

/* ---- Calls ----------------------------------------------------------------------------- */

void svc_store_bind(const svc_store_board_t *b)
{
    board = b && b->count <= SVC_STORE_PACKAGES && b->names && b->pin && b->buffer && b->stage
                ? b
                : NULL;
}

bool svc_store_facts(link_store_t *out)
{
    bool fresh = copied != version;
    if (fresh)
        *out = facts;
    copied = version;
    return fresh;
}

const svc_store_offer_t *svc_store_offer(unsigned i)
{
    return board && i < board->count && facts.token ? &offers[i] : NULL;
}

bool svc_store_look(const char *from)
{
    const char *s = from ? from : SVC_STORE_SOURCE;
    size_t n = strlen(s);
    if (busy || !board || n > SVC_STORE_SOURCE_MAX || n < 9 || strncmp(s, "https://", 8) ||
        s[n - 1] != '/')
        return false;
    memcpy(source, s, n + 1);
    facts = (link_store_t){.state = LINK_STORE_CONNECTING};
    publish();
    if (begin(JOB_LOOK))
        return true;
    set(LINK_STORE_UNREACHABLE, 0);
    return false;
}

bool svc_store_install(unsigned i, uint32_t token)
{
    if (busy || !board || !token || token != facts.token || i >= board->count ||
        offers[i].state != LINK_APP_NEW)
        return false;
    selected = i;
    facts.app = (uint8_t)i;
    facts.done = 0;
    facts.need_kb = facts.most_kb = 0;
    set(LINK_STORE_DOWNLOADING, 0);
    if (begin(JOB_INSTALL))
        return true;
    set(LINK_STORE_FAILED, LINK_STORE_STOPPED);
    return false;
}

void svc_store_stop(void)
{
    stop = true;
    /* Its next wait fails, so a stalled download ends now. */
    if (busy && worker && !s3_fiber_self())
        vTaskDelete(worker);
}

void svc_store_close(void)
{
    closing = busy;
    svc_store_stop();
    facts = (link_store_t){.state = LINK_STORE_CLOSED};
    if (!busy)
        for (unsigned i = 0; i < SVC_STORE_PACKAGES; ++i)
            offers[i] = (svc_store_offer_t){0};
    publish();
}

bool svc_store_busy(void)
{
    return busy;
}
