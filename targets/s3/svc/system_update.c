/* The release updater's online part on fibers. The order never changes:
 *
 * 1. The signature over the exact bytes of the channel's description,
 *    then what it says: board, size, SHA-256, address and expiry, against
 *    a clock set by the network (components/update).
 * 2. The first 256 bytes of the image are a native update header. It must
 *    carry the native signature, this board and apps partition, a newer
 *    version than the running one and the version and size the description
 *    names (../update/ota.c). Only then is the inactive slot erased.
 * 3. The rest goes into the inactive slot as it arrives. Every page is read
 *    back and hashed between network waits, so the scheduler runs between
 *    pieces.
 * 4. The whole file must match the description's SHA-256 and the image the
 *    header's. Only then does ota_finish write the header into the slot's
 *    metadata, which is what makes the loader try it. Every earlier failure
 *    leaves that metadata erased and the running slot in charge.
 *
 * The loader tries the new slot once and falls back to the old one unless
 * the runtime confirms it (ota_confirm). A version whose trial ended
 * without confirmation is offered again only when the owner asks. */
#include "system_update.h"
#include <string.h>
#include "app_store.h"
#include "net.h"
#include "svc.h"
#include "tasks.h"
#include "../fiber.h"
#include "../update/p256.h"
#include "board/keyboard.h"
#include "freertos/task.h"
#include "radio/radio.h"
#include "system/settings.h"
#include "update/update.h"

enum { JOB_LOOK, JOB_DAILY, JOB_INSTALL };
enum { TEST_UNSET, TEST_OFF, TEST_ON };
enum { ONLINE_MS = 20000, OFFLINE_MS = 1000, CLOCK_MS = 10000, DAY = 24 * 3600, RETRY = 3600 };

static const svc_update_board_t *board;
static link_update_t facts;
static uint32_t version, copied;
static bool busy, stop;
static uint8_t test;
static TaskHandle_t worker;
static int64_t daily_at, daily_now;

/* What was found: enough to fetch it and to check every byte. */
static struct {
    char version[UPDATE_VERSION_MAX + 1];
    uint32_t size;
    uint8_t sha256[32];
    char url[UPDATE_URL_MAX + 1];
} found;

/* ---- Facts ---------------------------------------------------------------- */

static void publish(void)
{
    version++;
    keyboard_wake();
}

static void set(link_update_state_t state, link_update_why_t why)
{
    facts.state = (uint8_t)state;
    facts.why = (uint8_t)why;
    publish();
}

static void progress(uint32_t done, uint32_t total)
{
    uint8_t percent = (uint8_t)((uint64_t)done * 100 / total);
    if (percent != facts.percent) {
        facts.percent = percent;
        publish();
    }
}

static bool test_on(void)
{
    return test == TEST_UNSET ? memchr(board->running->version, '-', 32) != NULL : test == TEST_ON;
}

static link_update_why_t why(update_error_t e)
{
    static const uint8_t WHY[] = {
        [UPDATE_NO_KEYS] = LINK_UPDATE_NO_KEYS,
        [UPDATE_UNKNOWN_FORMAT] = LINK_UPDATE_UNTRUSTED,
        [UPDATE_UNKNOWN_KEY] = LINK_UPDATE_UNTRUSTED,
        [UPDATE_BAD_SIGNATURE] = LINK_UPDATE_UNTRUSTED,
        [UPDATE_BAD_DESCRIPTION] = LINK_UPDATE_DAMAGED,
        [UPDATE_WRONG_BOARD] = LINK_UPDATE_OTHER_BOARD,
        [UPDATE_TOO_LARGE] = LINK_UPDATE_TOO_LARGE,
        [UPDATE_DAMAGED] = LINK_UPDATE_DAMAGED,
        [UPDATE_CUT] = LINK_UPDATE_DAMAGED,
        [UPDATE_FLASH] = LINK_UPDATE_FLASH,
        [UPDATE_STOPPED] = LINK_UPDATE_STOPPED,
        [UPDATE_EXPIRED] = LINK_UPDATE_STALE,
        [UPDATE_NO_TIME] = LINK_UPDATE_STALE,
    };
    return (unsigned)e < sizeof WHY ? (link_update_why_t)WHY[e] : LINK_UPDATE_DAMAGED;
}

/* ---- The native verifier for components/update ----------------------------- */

static bool verify(void *context, int key, const uint8_t digest[32], const uint8_t rs[64])
{
    (void)context;
    return key >= 0 && s3_signed((unsigned)key, digest, rs);
}

static void hash_start(void *context)
{
    s3_sha256_begin(context);
}

static void hash_add(void *context, const void *data, size_t size)
{
    s3_sha256_add(context, data, size);
}

static void hash_end(void *context, uint8_t digest[32])
{
    s3_sha256_end(context, digest);
}

/* ---- The other slot ---------------------------------------------------------- */

typedef struct {
    bool pending;          /* written and chosen, not tried yet */
    char failed[UPDATE_VERSION_MAX + 1]; /* tried and never confirmed, or "" */
} other_t;

static void other_slot(other_t *o)
{
    *o = (other_t){0};
    const ota_running_t *r = board->running;
    if (r->slot != OTA_A && r->slot != OTA_B)
        return;
    uint32_t at = ota_meta(r->slot == OTA_A ? OTA_B : OTA_A), tried, accepted;
    ota_header_t h;
    if (!board->io->read(at, &h, sizeof h) || !board->io->read(at + OTA_TRIED, &tried, 4) ||
        !board->io->read(at + OTA_ACCEPTED, &accepted, 4) ||
        memcmp(h.magic, "SumiOS S3 OTA 01", sizeof h.magic))
        return;
    if (tried == OTA_MARK && accepted != OTA_MARK) {
        const char *end = memchr(h.version, 0, sizeof h.version);
        if (end && (size_t)(end - h.version) < sizeof o->failed)
            memcpy(o->failed, h.version, (size_t)(end - h.version));
    } else if (tried == UINT32_MAX && accepted == UINT32_MAX) {
        /* The loader would try it on the next start. As ota.c's prepare. */
        o->pending = ota_authorize(&h, r);
    }
}

/* ota.c's own rule: a factory A, or a slot that was confirmed. */
static bool settled(void)
{
    const ota_running_t *r = board->running;
    return (r->state == OTA_FACTORY && r->slot == OTA_A) ||
           (r->state == OTA_STABLE && (r->slot == OTA_A || r->slot == OTA_B));
}

/* ---- The network -------------------------------------------------------------- */

/* Holds Wi-Fi and waits until it is online, unless it is off in Settings.
 * The caller releases it. */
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

/* UTC seconds from a clock the network set, or 0. Waits a little for it. */
static uint32_t network_time(void)
{
    for (uint32_t ms = 0;; ms += 100) {
        int64_t clock = svc_utc();
        uint32_t now = update_now(clock, svc_net_clock_set() ? clock : 0, board->built);
        if (now || stop || ms >= CLOCK_MS)
            return now;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

typedef struct {
    uint8_t *to;
    size_t size, room;
} into_t;

static bool collect(void *context, const uint8_t *bytes, size_t size)
{
    into_t *into = context;
    if (stop || size > into->room - into->size)
        return false;
    memcpy(into->to + into->size, bytes, size);
    into->size += size;
    return true;
}

/* What a look keeps on the fiber's stack. */
typedef struct {
    char text[UPDATE_TEXT_MAX];
    uint8_t signature[UPDATE_SIGNATURE];
    update_description_t d;
    s3_sha256_t hash;
} look_t;

/* The channel's description into w->d. UPDATE_OK, UPDATE_STOPPED for
 * nothing there, UPDATE_CUT for a failed download, or why it was refused. */
static update_error_t look_online(look_t *w, const update_io_t *io, bool *offline)
{
    char url[sizeof SVC_UPDATE_CHANNELS + 16];
    const char *channel = test_on() ? "test" : "stable";
    into_t text = {(uint8_t *)w->text, 0, sizeof w->text};
    into_t sig = {w->signature, 0, sizeof w->signature};
    update_error_t e = UPDATE_CUT;
    *offline = !online();
    if (!*offline) {
        memcpy(url, SVC_UPDATE_CHANNELS, sizeof SVC_UPDATE_CHANNELS - 1);
        char *tail = url + sizeof SVC_UPDATE_CHANNELS - 1;
        size_t n = strlen(channel);
        memcpy(tail, channel, n);
        memcpy(tail + n, ".json", 6);
        download_result_t r = download(url, sizeof w->text, 20, collect, &text);
        if (r == DOWNLOAD_DONE) {
            memcpy(tail + n + 5, ".sig", 5);
            r = download(url, sizeof w->signature, 20, collect, &sig);
        }
        if (stop)
            e = UPDATE_STOPPED;
        else if (r == DOWNLOAD_NOT_FOUND)
            e = UPDATE_STOPPED;
        else if (r == DOWNLOAD_DONE)
            e = update_trust(io, SVC_UPDATE_BOARD, w->text, text.size, w->signature, sig.size, &w->d);
        if (!e)
            e = update_fresh(&w->d, board->built, network_time());
    }
    wifi_release();
    return e;
}

/* ---- Jobs ------------------------------------------------------------------------ */

static void offer(const update_description_t *d, update_offer_t o)
{
    memcpy(found.version, d->version, sizeof found.version);
    found.size = d->size;
    memcpy(found.sha256, d->sha256, sizeof found.sha256);
    memcpy(found.url, d->url, sizeof found.url);
    facts.state = LINK_UPDATE_FOUND;
    facts.card = false;
    facts.failed = o == UPDATE_FAILED;
    memcpy(facts.version, d->version, sizeof facts.version);
    facts.notes = d->notes;
    memcpy(facts.note, d->note, sizeof facts.note);
    publish();
}

static void look(bool asked)
{
    look_t w;
    other_t other;
    other_slot(&other);
    uint32_t keys = s3_key_mask();
    if (!keys || !settled()) {
        if (asked)
            set(LINK_UPDATE_FAILED, keys ? LINK_UPDATE_NOT_NOW : LINK_UPDATE_NO_KEYS);
        return;
    }
    const update_io_t io = {.context = &w.hash, .keys = keys, .verify = verify,
                            .hash_start = hash_start, .hash_add = hash_add, .hash_end = hash_end,
                            .slot = OTA_PAGE + OTA_LIMIT};
    bool offline;
    update_error_t e = look_online(&w, &io, &offline);
    update_offer_t o = UPDATE_NONE;
    if (!e) {
        int order = ota_newer(w.d.version, board->running->version) ? 1 : 0;
        o = update_offer(&w.d, order, false, test_on(), other.failed);
        if (o == UPDATE_FAILED && !asked)
            o = UPDATE_NONE;
    }
    if (!asked && e == UPDATE_NO_TIME)
        daily_at = daily_now + RETRY; /* The clock may be set by then. */
    if (o != UPDATE_NONE) {
        if (asked || facts.state != LINK_UPDATE_FOUND || ota_newer(w.d.version, found.version))
            offer(&w.d, o);
    } else if (asked) {
        if (offline)
            set(LINK_UPDATE_FAILED, LINK_UPDATE_OFFLINE);
        else if (e == UPDATE_CUT)
            set(LINK_UPDATE_FAILED, LINK_UPDATE_DOWNLOAD);
        else if (e && e != UPDATE_STOPPED)
            set(LINK_UPDATE_FAILED, why(e));
        else if (stop)
            set(LINK_UPDATE_FAILED, LINK_UPDATE_STOPPED);
        else
            set(LINK_UPDATE_NEWEST, 0);
    }
}

/* What an install keeps on the fiber's stack. */
typedef struct {
    ota_stream_t ota;
    ota_header_t header; /* the first page as it came, then the approved one */
    s3_sha256_t file;
    uint32_t got;
    bool failed;
    uint8_t why;
} install_t;

static bool refuse(install_t *w, link_update_why_t why)
{
    w->failed = true;
    w->why = (uint8_t)why;
    return false;
}

/* As download_piece_t. The first page decides whether the slot is erased. */
static bool write_piece(void *context, const uint8_t *bytes, size_t n)
{
    install_t *w = context;
    if (stop)
        return refuse(w, LINK_UPDATE_STOPPED);
    if (n > found.size - w->got)
        return refuse(w, LINK_UPDATE_DAMAGED);
    s3_sha256_add(&w->file, bytes, n);
    if (w->got < OTA_PAGE) {
        size_t take = OTA_PAGE - w->got < n ? OTA_PAGE - w->got : n;
        memcpy((uint8_t *)&w->header + w->got, bytes, take);
        w->got += (uint32_t)take;
        bytes += take;
        n -= take;
        if (w->got < OTA_PAGE)
            return true;
        if (!ota_authorize(&w->header, board->running))
            return refuse(w, LINK_UPDATE_UNTRUSTED);
        if (strncmp(w->header.version, found.version, sizeof w->header.version) ||
            w->header.size != found.size - OTA_PAGE)
            return refuse(w, LINK_UPDATE_DAMAGED);
        ota_begin(&w->ota, board->running, board->io, &w->header);
        if (!ota_feed(&w->ota, &w->header, sizeof w->header))
            return refuse(w, LINK_UPDATE_FLASH);
    }
    if (n && !ota_feed(&w->ota, bytes, n))
        return refuse(w, LINK_UPDATE_DAMAGED);
    w->got += (uint32_t)n;
    progress(w->got, found.size);
    return true;
}

/* True once the new slot is chosen. Otherwise why not in *why. */
static bool download_image(install_t *w, link_update_why_t *why)
{
    *w = (install_t){0};
    s3_sha256_begin(&w->file);
    bool on = online();
    download_result_t r = on ? download(found.url, found.size, 15 * 60, write_piece, w)
                             : DOWNLOAD_FAILED;
    wifi_release();
    if (w->failed)
        *why = (link_update_why_t)w->why;
    else if (stop)
        *why = LINK_UPDATE_STOPPED;
    else if (!on)
        *why = LINK_UPDATE_OFFLINE;
    else if (r == DOWNLOAD_TOO_LARGE)
        *why = LINK_UPDATE_DAMAGED;
    else if (r != DOWNLOAD_DONE || w->got != found.size)
        *why = LINK_UPDATE_DOWNLOAD;
    if (w->failed || stop || !on || r != DOWNLOAD_DONE || w->got != found.size)
        return false;
    uint8_t digest[32];
    s3_sha256_end(&w->file, digest);
    *why = LINK_UPDATE_DAMAGED;
    /* The switch: the header goes into the slot's metadata last. */
    return !memcmp(digest, found.sha256, sizeof digest) && ota_finish(&w->ota);
}

static void install(void)
{
    other_t other;
    other_slot(&other);
    if (!settled() || other.pending) {
        set(LINK_UPDATE_FAILED, LINK_UPDATE_NOT_NOW);
        return;
    }
    if (board->battery && board->battery() < SVC_UPDATE_BATTERY_MIN) {
        set(LINK_UPDATE_FAILED, LINK_UPDATE_BATTERY);
        return;
    }
    if (!ota_newer(found.version, board->running->version)) {
        set(LINK_UPDATE_FAILED, LINK_UPDATE_NOT_NOW);
        return;
    }
    install_t w;
    link_update_why_t e = LINK_UPDATE_STOPPED;
    /* A stop after the switch comes too late: the next start tries it. */
    bool chosen = download_image(&w, &e);
    set(chosen ? LINK_UPDATE_RESTARTING : LINK_UPDATE_FAILED, chosen ? 0 : e);
}

static void work(void *arg)
{
    int job = (int)(intptr_t)arg;
    if (job == JOB_INSTALL)
        install();
    else
        look(job == JOB_LOOK);
    busy = false;
    worker = NULL;
}

#ifdef __XTENSA__
/* An image without the home screen has no boot menu or card formatter. */
__attribute__((weak)) bool s3_home_storage_busy(void) { return false; }
#endif

static bool begin(int job, link_update_state_t state)
{
    if (!board || busy || s3_home_storage_busy() || (job == JOB_INSTALL && facts.state != LINK_UPDATE_FOUND) ||
        (job == JOB_DAILY && svc_store_busy()))
        return false;
    busy = true;
    stop = false;
    if (job != JOB_DAILY) {
        facts.percent = 0;
        set(state, 0);
    }
    if (xTaskCreatePinnedToCore(work, "update", SVC_TASK_STACK, (void *)(intptr_t)job, 3, &worker,
                                0) == pdPASS)
        return true;
    busy = false;
    worker = NULL;
    if (job != JOB_DAILY)
        set(LINK_UPDATE_FAILED, LINK_UPDATE_NOT_NOW);
    return false;
}

/* ---- Calls -------------------------------------------------------------------------- */

void svc_update_bind(const svc_update_board_t *b)
{
    board = b;
    facts.test = b && test_on();
}

bool svc_update_facts(link_update_t *out)
{
    bool fresh = copied != version;
    if (fresh)
        *out = facts;
    copied = version;
    return fresh;
}

bool svc_update_look(void)
{
    return begin(JOB_LOOK, LINK_UPDATE_LOOKING);
}

void svc_update_daily(int64_t now)
{
    if (!board || now < daily_at || busy)
        return;
    daily_now = now;
    daily_at = now + DAY;
    if (!begin(JOB_DAILY, 0))
        daily_at = now + RETRY;
}

bool svc_update_install(void)
{
    return begin(JOB_INSTALL, LINK_UPDATE_INSTALLING);
}

void svc_update_stop(void)
{
    stop = true;
    /* Its next wait fails, so a stalled download ends now. */
    if (busy && worker && !s3_fiber_self())
        vTaskDelete(worker);
}

bool svc_update_busy(void)
{
    return busy;
}

bool svc_update_holds(void)
{
    return busy || facts.state == LINK_UPDATE_RESTARTING;
}

void svc_update_test_versions(bool on)
{
    test = on ? TEST_ON : TEST_OFF;
    facts.test = on;
    publish();
}
