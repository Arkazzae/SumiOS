/* Wi-Fi on demand: known networks, search, join, address, time. The rules
 * follow components/radio/src/machine.c. That machine keeps 2.3 KB of its
 * own; this one reads the known networks from the store when it needs them,
 * collects a search straight into the shell's link_t and leaves the
 * retries of single frames to the station. */
#include "manager.h"
#include "station.h"
#include "../ip/ip.h"
#include "../store.h"
#include "../svc/net.h"
#include "../svc/svc.h"
#if S3_VENDOR_ON
#include "../vendor/log.h"
#endif
#include <string.h>

/* ---- What the release stores ---------------------------------------------- */

/* The release's NVS namespaces "radio" and "system" as ids of the native
 * store, with the same names and bytes. The list only grows at its end. */
#define RADIO_ID "!radio"
#define KNOWN_KEY "known"
#define SYNCED_KEY "synced"
#define WIFI_KEY "wifi"

typedef struct {
    link_name_t name;
    char password[LINK_PASSWORD_MAX + 1];
    uint8_t channel; /* Where it was last connected, 0 when not known. */
    uint8_t bssid[6];
} network_t;

enum { FORMAT = 1 };

typedef struct {
    uint8_t format, count;
    network_t list[LINK_KNOWN_MAX];
} known_t;
_Static_assert(sizeof(network_t) == 104 && sizeof(known_t) == 834, "the release's stored networks");
_Static_assert(LINK_KNOWN_MAX == 8, "a bit for each known network in one byte");

/* ---- State ---------------------------------------------------------------- */

typedef enum {
    PHASE_OFF,
    PHASE_STARTING,
    PHASE_IDLE,    /* On, not connected. A search may be under way. */
    PHASE_JOINING, /* The station works on `target`. */
    PHASE_ADDRESS, /* Associated, waiting for DHCP. */
    PHASE_ONLINE,
} phase_t;

/* Work that keeps the radio on until it is done. */
enum { JOB_SEARCH = 1, JOB_JOIN = 2, JOB_SYNC = 4 };

enum {
    POLL = SVC_NET_POLL, /* ms between turns while something is under way */
    WATCH = 100,         /* ms between turns while connected */
    BURST = 8,           /* received frames handled on one turn */
    DRAIN = 20,          /* ms a search may stay on a channel for what waits in the ring */
    SETTLED = 10000,     /* ms online before a lost link is not a failed one */
    TRIES = 3,           /* the station's attempts at a network that was heard */
    STALE = -128,        /* the strength of a network not heard yet in this search */
    ALIGN = 16,
};

/* About a found network, in one byte. */
typedef struct {
    uint8_t channel : 4, security : 3;
#if S3_VENDOR_ON
    uint8_t safe : 1; /* One of its access points has WPA3, not only the strongest. */
#endif
} about_t;

/* All in lent memory. The driver's part follows. */
typedef struct {
    wifi_station_t station;
    network_t target; /* What the station joins, or what somebody asked for. */
    int8_t rssi[LINK_NEAR_MAX];
    uint8_t sae; /* Known networks this search has heard with SAE. */
    /* For the facts below, in step with rssi, and by channel the strongest
     * signal of any access point, with a name or without. */
    about_t about[LINK_NEAR_MAX];
    int8_t loudest[WIFI_CHANNELS];
    uint8_t loudest_security[WIFI_CHANNELS];
    bool complete; /* What the last search heard, to its end. */
#if S3_VENDOR_ON
    /* `target` is joined with WPA3 or not at all. As in our own station, WPA3
     * goes before WPA2 at any strength, and is never given up for it. */
    bool strict;
#endif
} block_t;
enum { BLOCK = (sizeof(block_t) + ALIGN - 1) & ~(ALIGN - 1) };

static struct {
    const s3_wifi_radio_t *radio;
    link_t *links;
    block_t *block;
    const uint8_t *rx; /* An Ethernet frame the stack has not taken yet. */
    uint32_t lent, now, version;
    uint32_t deadline, dwell, linger, again, since, sync_deadline, synced_at, tried;
    uint16_t rx_size, holders, hidden; /* Channels with an unnamed network. */
    uint8_t phase, jobs, reason, why, joins, shown;
    uint8_t channel;     /* Of the first known network. */
    uint8_t secured;     /* Known networks with a password, */
    uint8_t skip, wrong; /* passed over in this round, and refused by their password. */
    uint8_t searching;   /* The channel a search listens on, 0 for none. */
    uint8_t event, failures;
    int8_t best, best_rssi;
    uint8_t best_channel;
    char country[2];
    bool allowed, automatic, awake, failed, linger_on, again_on, fast_tried, probing;
    bool joining, attached, asked, syncing, synced, was_tried, mixed, poke;
    bool dirty, changed, refused, unsaved;
#if S3_VENDOR_ON
    uint8_t safe;        /* Known networks that had WPA3 the last time, */
    uint8_t strict;      /* and took nothing else. */
    uint8_t code, looked; /* For LINK_REFUSED, and the driver's word on a search: 1 cut short, 2 whole. */
#endif
} w;

#if S3_VENDOR_ON
#define LOG(step, a, b, c) vl_add(w.now, step, (int32_t)(a), (int32_t)(b), (int32_t)(c))
#else
#define LOG(step, a, b, c) ((void)0)
#endif

static bool past(uint32_t at)
{
    return (int32_t)(w.now - at) >= 0;
}

static uint32_t left(uint32_t at, uint32_t now)
{
    return (int32_t)(at - now) > 0 ? at - now : 0;
}

static bool same(const link_name_t *a, const link_name_t *b)
{
    return a->len == b->len && !memcmp(a->bytes, b->bytes, a->len);
}

static wifi_station_t *station(void)
{
    return &w.block->station;
}

/* ---- Known networks -------------------------------------------------------- */

/* What the release's wifi_known_check accepts: drop the rest. */
static bool valid(const network_t *n, const known_t *k, unsigned before)
{
    const char *end = memchr(n->password, 0, sizeof n->password);
    size_t length = end ? (size_t)(end - n->password) : 0;
    if (!end || (length && length < 8) || !n->name.len || n->name.len > LINK_NAME_MAX ||
        n->channel > 14)
        return false;
    for (unsigned i = 0; i < before; ++i)
        if (same(&k->list[i].name, &n->name))
            return false;
    return true;
}

static void load(known_t *k)
{
    size_t size = s3_app_load(RADIO_ID, KNOWN_KEY, k, sizeof *k);
    unsigned count = size == sizeof *k && k->format == FORMAT && k->count <= LINK_KNOWN_MAX
                         ? k->count : 0;
    unsigned kept = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (!valid(&k->list[i], k, kept))
            continue;
        if (kept != i)
            k->list[kept] = k->list[i];
        ++kept;
    }
    wifi_wipe(&k->list[kept], (LINK_KNOWN_MAX - kept) * sizeof k->list[0]);
    k->format = FORMAT;
    k->count = kept;
}

#if S3_VENDOR_ON
/* What WPA3 the known networks had when they were joined last. The list itself
 * keeps the release's bytes, so this lies beside it. */
#define SAFE_KEY "wpa3"
typedef struct {
    uint32_t mark[LINK_KNOWN_MAX]; /* 0 for a free place, the lowest bit: and took nothing else */
} safe_t;

/* FNV-1a. The names are the owner's, so nobody is there to make two alike. */
static uint32_t mark(const link_name_t *name)
{
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < name->len; ++i)
        h = (h ^ (uint8_t)name->bytes[i]) * 16777619u;
    return h > 1 ? h & ~1u : 2;
}

static void safe_load(safe_t *s)
{
    if (s3_app_load(RADIO_ID, SAFE_KEY, s, sizeof *s) != sizeof *s)
        memset(s, 0, sizeof *s);
    w.safe = w.strict = 0;
    for (unsigned i = 0; i < LINK_KNOWN_MAX; ++i)
        for (unsigned j = 0; j < w.links->wifi.known_count; ++j)
            /* A network that became open has no use for its mark. */
            if (w.secured >> j & 1 && (s->mark[i] & ~1u) == mark(&w.links->wifi.known[j])) {
                w.safe |= 1u << j;
                w.strict |= (s->mark[i] & 1) << j;
            }
}

/* For the first of the known networks. Among as many places as networks there
 * is one for it: that of a network which has left the list is free. */
static void safe_put(bool safe, bool strict)
{
    safe_t s;
    safe_load(&s);
    if ((w.safe & 1) == safe && (w.strict & 1) == strict)
        return;
    uint32_t first = mark(&w.links->wifi.known[0]);
    int at = -1;
    for (unsigned i = 0; i < LINK_KNOWN_MAX; ++i) {
        bool used = false;
        for (unsigned j = 1; j < w.links->wifi.known_count; ++j)
            used |= (s.mark[i] & ~1u) == mark(&w.links->wifi.known[j]);
        if ((s.mark[i] & ~1u) == first || (at < 0 && !used))
            at = (int)i;
    }
    s.mark[at] = safe ? first | strict : 0;
    if (!s3_app_save(RADIO_ID, SAFE_KEY, &s, sizeof s))
        w.unsaved = true;
    safe_load(&s);
}

/* A network that is new to the list says nothing yet of its access points, so
 * the mark of one with this name that was forgotten goes. */
static bool safe_drop(const link_name_t *name)
{
    safe_t s;
    if (s3_app_load(RADIO_ID, SAFE_KEY, &s, sizeof s) != sizeof s)
        return true;
    for (unsigned i = 0; i < LINK_KNOWN_MAX; ++i)
        if ((s.mark[i] & ~1u) == mark(name))
            s.mark[i] = 0;
    return s3_app_save(RADIO_ID, SAFE_KEY, &s, sizeof s);
}
#endif

/* Keep only the names, and what a search has to compare. */
static void adopt(const known_t *k)
{
    w.links->wifi.known_count = k->count;
    w.secured = 0;
    w.channel = k->list[0].channel;
    for (unsigned i = 0; i < k->count; ++i) {
        w.links->wifi.known[i] = k->list[i].name;
        if (k->list[i].password[0])
            w.secured |= 1u << i;
    }
#if S3_VENDOR_ON
    safe_t safe;
    safe_load(&safe);
    if (w.block)
        w.block->sae = 0;
#endif
    /* The places have moved. */
    w.skip = w.wrong = 0;
    w.best = -1;
    w.dirty = true;
}

static int place(const link_name_t *name)
{
    for (int i = 0; i < w.links->wifi.known_count; ++i)
        if (same(&w.links->wifi.known[i], name))
            return i;
    return -1;
}

/* The list is 834 bytes with every password, so it is on the stack only
 * inside these four functions, and wiped before they return. */
static __attribute__((noinline)) void known_start(void)
{
    known_t k;
    load(&k);
    adopt(&k);
    wifi_wipe(&k, sizeof k);
}

static __attribute__((noinline)) bool known_get(const link_name_t *name, network_t *out)
{
    known_t k;
    bool found = false;
    load(&k);
    for (unsigned i = 0; i < k.count && !found; ++i) {
        found = same(&k.list[i].name, name);
        if (found)
            *out = k.list[i];
    }
    wifi_wipe(&k, sizeof k);
    return found;
}

/* Put `n` first, or with NULL take out `name`. A full list loses the
 * network that was connected longest ago. */
static __attribute__((noinline)) void known_put(const network_t *n, const link_name_t *name)
{
    known_t k;
    load(&k);
    unsigned i = 0;
    while (i < k.count && !same(&k.list[i].name, name))
        ++i;
    if (n) {
        if (i == k.count && k.count < LINK_KNOWN_MAX)
            ++k.count;
        if (i == LINK_KNOWN_MAX)
            --i;
        memmove(&k.list[1], &k.list[0], i * sizeof k.list[0]);
        k.list[0] = *n;
    } else if (i < k.count) {
        --k.count;
        memmove(&k.list[i], &k.list[i + 1], (k.count - i) * sizeof k.list[0]);
        memset(&k.list[k.count], 0, sizeof k.list[0]);
    }
    if (!s3_app_save(RADIO_ID, KNOWN_KEY, &k, sizeof k))
        w.unsaved = true;
    adopt(&k);
    wifi_wipe(&k, sizeof k);
}

/* The change in the store alone, for s3_wifi_remember and s3_wifi_forget: a new
 * password in its place, a new network at the end, or with NULL `name` out. */
static __attribute__((noinline)) s3_wifi_kept_t known_change(const link_name_t *name, const network_t *n)
{
    known_t k;
    load(&k);
    unsigned i = 0;
    while (i < k.count && !same(&k.list[i].name, name))
        ++i;
    s3_wifi_kept_t done = S3_WIFI_KEPT;
    bool changed = n || i < k.count; /* Else it never got there. */
    if (!n && i < k.count) {
        --k.count;
        memmove(&k.list[i], &k.list[i + 1], (k.count - i) * sizeof k.list[0]);
        wifi_wipe(&k.list[k.count], sizeof k.list[0]);
    } else if (n && i < k.count) {
        memcpy(k.list[i].password, n->password, sizeof n->password);
    } else if (n && i < LINK_KNOWN_MAX) {
        k.list[k.count++] = *n;
    } else if (n) {
        done = S3_WIFI_FULL;
    }
    if (!done && changed && !s3_app_save(RADIO_ID, KNOWN_KEY, &k, sizeof k))
        done = S3_WIFI_UNSAVED;
    wifi_wipe(&k, sizeof k);
    return done;
}

static bool load_switch(const char *key)
{
    uint8_t v;
    return s3_app_load(S3_SYSTEM_ID, key, &v, 1) != 1 || v;
}

static void save_switch(const char *key, bool on)
{
    uint8_t v = on;
    if (!s3_app_save(S3_SYSTEM_ID, key, &v, 1))
        w.unsaved = true;
}

/* ---- The link under the IP stack ------------------------------------------- */

static bool ready(void)
{
    return w.radio->ready(w.radio->driver.context);
}

/* The frame is built inside the station, around its payload. The stack
 * fills and submits it without polling in between. */
static uint8_t *link_buffer(void *context)
{
    (void)context;
    return w.attached && (S3_VENDOR_ON || !w.searching) && !w.event && station()->state == WIFI_CONNECTED && ready()
               ? wifi_buffer(station()) : NULL;
}

static bool link_submit(void *context, unsigned size)
{
    return link_buffer(context) && wifi_send(station(), wifi_buffer(station()), size);
}

/* Beacons and handshakes pass through here on the way to a data frame. */
static unsigned link_receive(void *context, const uint8_t **frame)
{
    for (unsigned i = 0; i < BURST && link_buffer(context); ++i) {
        w.rx_size = 0;
        if (!w.radio->poll(w.radio->driver.context, 1))
            return 0;
        if (w.rx_size) {
            *frame = w.rx;
            return w.rx_size;
        }
    }
    return 0;
}

static const ip_link_ops_t link_ops = {link_buffer, link_submit, link_receive};
static ip_link_t ip;

static void deliver(void *context, const uint8_t *ether, unsigned size)
{
    (void)context;
    w.rx = ether;
    w.rx_size = size;
}

/* The first event of a turn counts. Zero means none. */
static void notify(void *context, wifi_event_t event, unsigned detail)
{
    (void)context;
    (void)detail;
#if S3_VENDOR_ON
    if (event == WIFI_EVENT_SCAN_DONE) {
        w.looked = detail ? 2 : 1;
        return;
    }
#endif
    if (!w.event)
        w.event = event + 1;
}

static bool attach(void)
{
    ip = (ip_link_t){.ops = &link_ops, .up = true};
    memcpy(ip.mac, w.radio->mac, 6);
    w.attached = svc_net_attach(&ip, w.now);
    return w.attached;
}

static void detach(void)
{
    if (svc_net_link() == &ip)
        svc_net_detach();
    w.attached = w.asked = w.syncing = false;
}

/* ---- Decisions -------------------------------------------------------------- */

static bool wants_network(void)
{
    return (w.holders && !w.failed) || w.jobs & JOB_SYNC;
}

static bool wants_radio(void)
{
    return wants_network() || w.jobs || w.linger_on;
}

static void stay(void)
{
    w.linger = w.now + S3_WIFI_LINGER;
    w.linger_on = true;
}

static uint8_t state(void)
{
    if (w.failed)
        return LINK_FAILED;
    if (w.jobs & JOB_JOIN)
        return LINK_CONNECTING;
    switch (w.phase) {
    case PHASE_STARTING: return LINK_SEARCHING;
    case PHASE_IDLE: return w.searching ? LINK_SEARCHING : LINK_OFF;
    case PHASE_JOINING:
    case PHASE_ADDRESS: return LINK_CONNECTING;
    case PHASE_ONLINE: return LINK_ONLINE;
    default: return LINK_OFF;
    }
}

static void publish(void)
{
    uint8_t s = state(), shown = s << 4 | (w.failed ? w.reason : 0);
#if S3_VENDOR_ON
    uint8_t code = w.failed && w.reason == LINK_REFUSED ? w.code : 0;
    w.dirty |= code != w.links->wifi.code;
    w.links->wifi.code = code;
#endif
    if (shown == w.shown && !w.dirty)
        return;
    w.shown = shown;
    w.dirty = false;
    w.changed = true;
    ++w.version;
    w.links->wifi.on = w.allowed;
    w.links->wifi.state = s;
    w.links->wifi.reason = w.failed ? w.reason : 0;
    w.links->wifi.connected = s == LINK_ONLINE ? 0 : -1;
}

/* Give up. A service that still holds the radio gets another round later.
 * After a join that somebody watches, or without a network that could
 * work, only a new request tries again. */
static void fail(link_reason_t reason, bool retry)
{
    w.failed = true;
    w.reason = reason;
    w.jobs &= JOB_SEARCH;
    w.joining = w.probing = w.fast_tried = w.linger_on = false;
    w.tried = w.now;
    w.was_tried = true;
    w.again_on = retry && w.holders;
    if (w.again_on) {
        uint32_t wait = S3_WIFI_BACKOFF;
        for (unsigned i = 0; i < w.failures && wait < S3_WIFI_BACKOFF_MAX; ++i)
            wait *= 2;
        if (w.failures < UINT8_MAX)
            ++w.failures;
        w.again = w.now + wait;
    }
    LOG(VL_FAILED, reason, reason == LINK_REFUSED ? w.code : 0, w.again_on ? (w.again - w.now) / 1000 : 0);
}

/* A new round: every network may be tried again. */
static void refresh(void)
{
    w.failed = w.again_on = w.probing = w.fast_tried = false;
    w.skip = w.wrong;
    w.why = LINK_OUT_OF_REACH;
}

/* Every network that could be tried has been. */
static void give_up(void)
{
    unsigned all = (1u << w.links->wifi.known_count) - 1;
    bool none = (w.wrong & all) == all;
    fail(none ? LINK_WRONG_PASSWORD : w.why, !none);
}

static void drop_target(void)
{
    if (w.block)
        wifi_wipe(&w.block->target, sizeof w.block->target);
}

static void power_off(void)
{
    if (w.phase == PHASE_OFF)
        return;
    detach();
    if (w.phase > PHASE_STARTING)
        wifi_disconnect(station()); /* Says goodbye if there is an AP to hear it. */
    w.radio->stop(w.radio->driver.context);
    wifi_wipe(station(), sizeof *station());
    w.phase = PHASE_OFF;
    w.searching = 0;
    w.linger_on = w.fast_tried = w.probing = false;
}

/* Leave the network, or stop trying to reach it. The radio stays on. */
static void leave(void)
{
    if (w.phase < PHASE_JOINING)
        return;
    detach();
    wifi_disconnect(station());
    w.event = 0;
    w.searching = 0;
    w.phase = PHASE_IDLE;
}

static void try(uint16_t channels, unsigned attempts)
{
    wifi_station_t *s = station();
    const network_t *n = &w.block->target;
    s->config.channels = channels;
    s->config.attempts = attempts;
    /* Ask for it by name: a hidden network answers only to that. */
    s->config.active = true;
    s->config.backoff = 500;
    w.event = 0;
    w.phase = PHASE_JOINING;
#if S3_VENDOR_ON
    s->strict = w.block->strict;
#endif
    /* Only a password that cannot be one is refused here. */
    if (!wifi_connect(s, (const uint8_t *)n->name.bytes, n->name.len, n->password))
        w.event = WIFI_EVENT_WRONG_PASSWORD + 1;
}

static bool try_known(unsigned i, uint16_t channels, unsigned attempts)
{
    if (!known_get(&w.links->wifi.known[i], &w.block->target)) {
        w.skip |= 1u << i;
        return false;
    }
#if S3_VENDOR_ON
    /* Never with less than it takes, or anybody could offer less in its name.
     * Nor where a search has just heard WPA3, or before one has listened. */
    w.block->strict = (w.strict | w.block->sae | (w.best < 0 && !w.probing ? w.safe : 0)) >> i & 1;
#endif
    try(channels, attempts);
    return true;
}

/* The attempt at `target` is over without a connection. */
static void missed(link_reason_t reason)
{
    int i = place(&w.block->target.name);
    leave();
    drop_target();
    if (w.joining) {
        fail(reason, false);
        return;
    }
    w.why = reason;
    if (i < 0)
        return;
    if (reason == LINK_WRONG_PASSWORD)
        w.wrong |= 1u << i;
    /* Where it was last time says nothing about where it is now. */
    if (w.probing || w.best >= 0 || reason == LINK_WRONG_PASSWORD)
        w.skip |= 1u << i;
}

/* ---- Search ------------------------------------------------------------------ */

static void listen(unsigned channel)
{
    w.searching = channel;
    w.radio->driver.set_channel(w.radio->driver.context, channel);
    w.dwell = w.now + S3_WIFI_DWELL;
}

/* The list on the screen stays while it is refreshed. The closed driver goes
 * through the channels by itself, and comes back to the access point. */
static void search(void)
{
    memset(w.block->rssi, STALE, sizeof w.block->rssi);
    memset(w.block->loudest, STALE, sizeof w.block->loudest);
    w.block->complete = false;
    w.best = -1;
    w.hidden = 0;
    w.block->sae = 0;
    w.country[0] = 0;
    w.mixed = false;
    w.radio->driver.set_filter(w.radio->driver.context, w.radio->mac, NULL);
#if S3_VENDOR_ON
    w.looked = 0;
    wifi_scan(station());
#endif
    listen(1);
}

/* What the frame says, also about a network this station cannot join. One
 * with both generations counts as the one it is joined with. */
static uint8_t security(const wifi_bss_t *b)
{
    if (!b->has_rsn)
        return b->wpa1 ? S3_WIFI_WPA : b->capability & WIFI_CAP_PRIVACY ? S3_WIFI_WEP : S3_WIFI_OPEN;
    if (b->problems & WIFI_BAD_RSN)
        return S3_WIFI_OTHER;
    if (b->security == WIFI_WPA2_PSK)
        return S3_WIFI_WPA2;
    uint8_t word = S3_WIFI_OTHER;
    for (unsigned i = 0; i < b->rsn.akm_count; ++i)
        switch (b->rsn.akm[i]) {
        case WIFI_SUITE_SAE:
        case WIFI_SUITE_SAE_FT:
        case WIFI_SUITE_SAE_EXT:
        case WIFI_SUITE_SAE_EXT_FT:
            return S3_WIFI_WPA3;
        case WIFI_SUITE_PSK:
        case WIFI_SUITE_PSK_FT:
        case WIFI_SUITE_PSK_SHA256:
            word = S3_WIFI_WPA2;
            break;
        default:
            break;
        }
    return word;
}

static uint8_t bars(int rssi)
{
    return rssi >= -60 ? 3 : rssi >= -75 ? 2 : 1;
}

static void country(const uint8_t code[2])
{
    if (code[0] < 'A' || code[0] > 'Z' || code[1] < 'A' || code[1] > 'Z')
        return;
    if (!w.country[0])
        memcpy(w.country, code, 2);
    else if (memcmp(w.country, code, 2))
        w.mixed = true;
}

/* An access point that a search has heard. */
static void note(const wifi_bss_t *b, int rssi, unsigned channel)
{
    rssi = rssi <= STALE ? STALE + 1 : rssi > 0 ? 0 : rssi;
    uint8_t word = security(b);
    if (rssi > w.block->loudest[channel - 1]) {
        w.block->loudest[channel - 1] = rssi;
        w.block->loudest_security[channel - 1] = word;
    }
    link_network_t n = {.bars = bars(rssi), .locked = b->security != WIFI_OPEN};
    /* A hidden network sends no name, or zeros in its place. */
    uint8_t any = 0;
    for (unsigned i = 0; i < b->ssid_size; ++i)
        any |= b->ssid[i];
    if (!any) {
        w.hidden |= 1u << (channel - 1);
        return;
    }
    n.name.len = b->ssid_size;
    memcpy(n.name.bytes, b->ssid, b->ssid_size);

    int known = place(&n.name);
    if (known >= 0 && !(w.skip >> known & 1) && b->security != WIFI_UNSUPPORTED &&
#if S3_VENDOR_ON
        (!(w.strict >> known & 1) || b->security == WIFI_WPA3_SAE) &&
#endif
        n.locked == (w.secured >> known & 1)) {
        /* The station joins one channel, so the rule of SAE before WPA2 at
         * any strength has to hold here too. */
        bool sae = b->security == WIFI_WPA3_SAE, had = w.block->sae >> known & 1;
        bool better = sae && !had && w.best == known;
        if (sae)
            w.block->sae |= 1u << known;
        if (better || ((sae || !had) && (w.best < 0 || rssi > w.best_rssi))) {
            w.best = known;
            w.best_rssi = rssi;
            w.best_channel = channel;
        }
    }

    /* One line for each name, with its strongest access point. */
    link_network_t *near = w.links->wifi.near;
    int8_t *heard = w.block->rssi;
    unsigned count = w.links->wifi.near_count, i = 0;
    while (i < count && !same(&near[i].name, &n.name))
        ++i;
    if (i == count) {
        if (count < LINK_NEAR_MAX) {
            ++w.links->wifi.near_count;
        } else {
            i = 0;
            for (unsigned j = 1; j < count; ++j)
                if (heard[j] < heard[i])
                    i = j;
        }
    }
#if S3_VENDOR_ON
    bool safe = word == S3_WIFI_WPA3 || (heard[i] != STALE && same(&near[i].name, &n.name) && w.block->about[i].safe);
#endif
    if (rssi > heard[i]) {
        near[i] = n;
        heard[i] = rssi;
        w.block->about[i] = (about_t){.channel = channel & 15, .security = word & 7};
    }
#if S3_VENDOR_ON
    if (same(&near[i].name, &n.name))
        w.block->about[i].safe = safe;
#endif
}

#if S3_VENDOR_ON
void s3_wifi_heard(const wifi_bss_t *b, const char code[2], int rssi)
{
    if (!w.searching || !b->channel || b->channel > WIFI_CHANNELS)
        return;
    country((const uint8_t *)code);
    note(b, rssi, b->channel);
}
#else
static void where(const uint8_t *frame, unsigned size)
{
    wifi_header_t h;
    if (!wifi_parse_header(frame, size, &h) || h.size < 12)
        return;
    for (const uint8_t *p = h.body + 12, *end = h.body + h.size;
         end - p >= 2 && end - p - 2 >= p[1]; p += 2 + p[1]) {
        if (p[0] != 7 || p[1] < 2)
            continue;
        country(p + 2);
        return;
    }
}

/* One beacon or probe response of a search. */
static void hear(const uint8_t *frame, unsigned size, int rssi, unsigned channel)
{
    wifi_bss_t b;
    if (!wifi_parse_bss(frame, size, &b))
        return;
    if (b.channel)
        channel = b.channel;
    if (!channel || channel > WIFI_CHANNELS)
        return;
    where(frame, size);
    note(&b, rssi, channel);
}
#endif

/* Strongest first, without those that were not heard this time. */
static void searched(void)
{
    link_network_t *near = w.links->wifi.near;
    int8_t *heard = w.block->rssi;
    unsigned count = 0;
    for (unsigned i = 0; i < w.links->wifi.near_count; ++i) {
        link_network_t n = near[i];
        int8_t rssi = heard[i];
        about_t about = w.block->about[i];
        if (rssi == STALE)
            continue;
        unsigned at = count++;
        for (; at && heard[at - 1] < rssi; --at) {
            near[at] = near[at - 1];
            heard[at] = heard[at - 1];
            w.block->about[at] = w.block->about[at - 1];
        }
        near[at] = n;
        heard[at] = rssi;
        w.block->about[at] = about;
    }
    LOG(VL_SEARCH, count, w.best >= 0, __builtin_popcount(w.hidden));
    w.links->wifi.near_count = count;
    w.block->complete = true;
#if S3_VENDOR_ON
    w.block->complete = w.looked == 2;
#endif
    memset(w.links->wifi.country, 0, sizeof w.links->wifi.country);
    if (!w.mixed && w.country[0])
        memcpy(w.links->wifi.country, w.country, 2);
    w.dirty = true;
    w.searching = 0;
    w.jobs &= ~JOB_SEARCH;
    stay();
    if (w.phase >= PHASE_ADDRESS) {
        /* Back to the access point. */
        const wifi_driver_t *d = &w.radio->driver;
        d->set_channel(d->context, station()->channel);
        d->set_filter(d->context, w.radio->mac, station()->target.bss.bssid);
        return;
    }
    if (!wants_network() || w.jobs & JOB_JOIN)
        return;
    if (w.best >= 0)
        try_known(w.best, 1u << (w.best_channel - 1), TRIES);
    else if (w.hidden)
        w.probing = true;
    else
        give_up();
}

static void search_step(void)
{
#if S3_VENDOR_ON
    /* With a link the stack polls: what was heard comes between its frames. */
    for (unsigned i = 0; i < BURST && !w.attached && w.radio->poll(w.radio->driver.context, 1);)
        ++i;
    if (w.looked)
        searched();
#else
    unsigned got = 0;
    while (got < BURST && w.radio->poll(w.radio->driver.context, 1))
        ++got;
    if (!past(w.dwell) || (got == BURST && !past(w.dwell + DRAIN)))
        return;
    if (w.searching < WIFI_CHANNELS)
        listen(w.searching + 1);
    else
        searched();
#endif
}

#if !S3_VENDOR_ON
void s3_wifi_receive(const uint8_t *frame, unsigned size, int rssi, unsigned channel,
                     bool decrypted)
{
    if (!w.block || w.phase < PHASE_IDLE)
        return;
    if (w.searching)
        hear(frame, size, rssi, channel);
    else
        wifi_receive(station(), frame, size, rssi, channel, decrypted);
}
#endif

/* ---- The clock ------------------------------------------------------------- */

static bool day_over(void)
{
    if (w.synced && w.now - w.synced_at >= S3_WIFI_DAY)
        w.synced = false;
    return !w.synced;
}

static void ask_time(bool ask)
{
    svc_net_sync(ask);
    w.asked = w.syncing = ask;
    w.sync_deadline = w.now + S3_WIFI_STEP;
}

static void clock_step(void)
{
    if (!w.asked && (w.jobs & JOB_SYNC || (w.automatic && day_over())))
        ask_time(true);
    if (w.asked && !svc_net_syncing()) {
        int64_t utc = svc_utc();
        w.links->synced = utc;
        w.dirty = true;
        if (!s3_app_save(RADIO_ID, SYNCED_KEY, &utc, sizeof utc))
            w.unsaved = true;
        LOG(VL_CLOCK, 1, 0, 0);
        w.synced = true;
        w.synced_at = w.now;
        w.asked = w.syncing = false;
        w.jobs &= ~JOB_SYNC;
        stay();
    } else if (w.syncing && past(w.sync_deadline)) {
        /* The network layer goes on asking while the link is up. */
        LOG(VL_CLOCK, 0, 0, 0);
        w.syncing = false;
        w.jobs &= ~JOB_SYNC;
        w.tried = w.now;
        w.was_tried = true;
        stay();
    } else if (w.asked && !w.syncing && w.jobs & JOB_SYNC) {
        ask_time(true);
    }
}

/* ---- One turn --------------------------------------------------------------- */

static void tell_address(void)
{
#if S3_VENDOR_ON
    const dhcp_t *d = svc_net_lease();
    LOG(VL_ADDRESS, d->state, d->tries, (d->dns[0] != 0) + (d->dns[1] != 0));
#endif
}

static void joined(void)
{
    tell_address();
    network_t *n = &w.block->target;
    const wifi_bss_t *b = &station()->target.bss;
    n->channel = b->channel;
    memcpy(n->bssid, b->bssid, 6);
    known_put(n, &n->name);
#if S3_VENDOR_ON
    safe_put(station()->target.bss.security == WIFI_WPA3_SAE, station()->only);
#endif
    drop_target();
    w.phase = PHASE_ONLINE;
    w.since = w.now;
    w.jobs &= ~JOB_JOIN;
    w.joining = w.probing = w.fast_tried = w.failed = w.again_on = false;
    w.sync_deadline = w.now + S3_WIFI_STEP;
    stay();
}

/* Why the station has no connection. */
static link_reason_t verdict(void)
{
#if S3_VENDOR_ON
    w.code = station()->reason;
    return wifi_cause(station());
#else
    return LINK_OUT_OF_REACH;
#endif
}

static void outcome(void)
{
    uint8_t e = w.event;
    w.event = 0;
    switch (e - 1) {
    case WIFI_EVENT_CONNECTED:
        w.phase = PHASE_ADDRESS;
        w.deadline = w.now + S3_WIFI_ADDRESS;
        if (!attach())
            missed(LINK_NO_ADDRESS);
        else /* Without the automatic clock a time that was typed in stays. */
            /* One that outlived a restart is not from the network yet. */
            ask_time(w.jobs & JOB_SYNC || !svc_utc() ||
                     (w.automatic && (day_over() || !svc_net_clock_set())));
        break;
    case WIFI_EVENT_WRONG_PASSWORD:
        missed(LINK_WRONG_PASSWORD);
        break;
    case WIFI_EVENT_UNSUPPORTED:
        w.refused |= w.joining;
        missed(verdict());
        break;
    default:
        missed(verdict());
        break;
    }
}

static void connected_step(void)
{
    if (!w.searching && !w.event && ready())
        wifi_tick(station());
    if (w.event || station()->state != WIFI_CONNECTED) {
        bool online = w.phase == PHASE_ONLINE;
        if (!online) {
            tell_address();
            missed(LINK_NO_ADDRESS);
            return;
        }
        /* Lost. Join again, wherever a known network is strongest now. */
        link_reason_t why = verdict();
        leave();
        refresh();
        stay();
        if (w.now - w.since < SETTLED)
            fail(why, true);
        else
            w.failures = 0;
        return;
    }
    if (svc_net_online()) {
        if (w.phase == PHASE_ADDRESS)
            joined();
        w.deadline = w.now + S3_WIFI_STEP;
        clock_step();
    } else if (past(w.deadline)) {
        tell_address();
        if (w.phase == PHASE_ADDRESS) {
            missed(LINK_NO_ADDRESS);
        } else {
            leave();
            fail(LINK_NO_ADDRESS, true);
        }
    }
}

/* What to do next when nothing is under way. */
static void idle(void)
{
    if (w.jobs & JOB_JOIN) {
        w.joining = true;
        if (w.block->target.name.len)
            try((1u << WIFI_CHANNELS) - 1, TRIES);
        else
            fail(LINK_NO_MEMORY, false);
        return;
    }
    if (wants_network()) {
        unsigned count = w.links->wifi.known_count;
        if (!count) {
            fail(LINK_OUT_OF_REACH, false);
        } else if (w.probing) {
            /* A hidden network of ours, maybe. Ask for each by name. */
            unsigned i = 0;
            while (i < count && w.skip >> i & 1)
                ++i;
            if (i < count)
                try_known(i, w.hidden, 1);
            else
                give_up();
        } else if (!w.fast_tried && w.channel && w.channel <= WIFI_CHANNELS && !(w.skip & 1)) {
            w.fast_tried = true;
            w.best = -1;
            try_known(0, 1u << (w.channel - 1), 1);
        } else {
            search();
        }
        return;
    }
    if (w.jobs & JOB_SEARCH)
        search();
}

static void start(void)
{
    if (!w.block) {
        fail(LINK_NO_MEMORY, false);
        w.jobs = 0;
        return;
    }
    static const wifi_upper_t upper = {.deliver = deliver, .notify = notify};
    wifi_config_t c = wifi_default_config;
    wifi_init(station(), &w.radio->driver, &upper, &c, w.radio->mac);
    w.event = 0;
    w.phase = PHASE_STARTING;
    w.poke = true;
}

static bool daily(void)
{
    return w.automatic && w.allowed && w.awake && w.block && w.links->wifi.known_count;
}

static void advance(void)
{
    if (!w.allowed) {
        power_off();
        if ((w.holders || w.jobs) && !w.failed)
            fail(LINK_NOT_ALLOWED, false);
        w.jobs = 0;
        return;
    }
    if (w.phase == PHASE_OFF && !w.jobs && daily() && day_over() &&
        !(w.was_tried && w.now - w.tried < S3_WIFI_HOUR)) {
        refresh();
        w.jobs |= JOB_SYNC;
        w.tried = w.now;
        w.was_tried = true;
    }
    if (w.phase == PHASE_OFF) {
        /* Without a known network a connection needs no radio to fail. */
        if (!w.jobs && wants_network() && !w.links->wifi.known_count)
            fail(LINK_OUT_OF_REACH, false);
        else if (wants_network() || w.jobs)
            start();
        else
            w.linger_on = false;
        return;
    }
    if (w.phase == PHASE_IDLE && !w.searching)
        idle();
    if (w.phase == PHASE_ONLINE && w.jobs & JOB_SEARCH && !w.searching && ready())
        search();
    if ((w.phase == PHASE_IDLE || w.phase == PHASE_ONLINE) && !w.searching && !wants_radio())
        power_off();
}

void s3_wifi_run(uint32_t now)
{
    if (!w.radio)
        return;
    w.now = now;
    w.poke = false;
    if (w.linger_on && past(w.linger))
        w.linger_on = false;
    if (w.again_on && past(w.again)) {
        w.again_on = false;
        if (w.holders)
            refresh();
    }
    uint8_t was = w.phase;
    void *context = w.radio->driver.context;
    switch (w.phase) {
    case PHASE_STARTING: {
        int up = w.radio->start(context, (uint8_t *)w.block + BLOCK, w.radio->memory);
        if (up > 0) {
            w.phase = PHASE_IDLE;
        } else if (up < 0) {
            w.phase = PHASE_OFF;
            drop_target();
            link_reason_t why = w.radio->why ? w.radio->why(context) : LINK_NOT_STARTED;
            /* Trying again does not change the clock. */
            fail(why, why != LINK_SLOW_CLOCK);
            w.jobs = 0;
        }
        break;
    }
    case PHASE_IDLE:
        if (w.searching && ready())
            search_step();
        break;
    case PHASE_JOINING:
        for (unsigned i = 0; i < BURST && !w.event && ready(); ++i)
            if (!w.radio->poll(context, 1))
                break;
        if (!w.event && ready())
            wifi_tick(station());
        if (w.event)
            outcome();
        break;
    case PHASE_ADDRESS:
    case PHASE_ONLINE:
        if (w.searching && ready())
            search_step();
        connected_step();
        break;
    default:
        break;
    }
    advance();
    if (w.phase != was)
        w.poke = true;
    publish();
}

uint32_t s3_wifi_due(uint32_t now)
{
    uint32_t due = UINT32_MAX, wait;
    if (!w.radio)
        return due;
    if (w.poke)
        return 0;
    if (w.again_on)
        due = left(w.again, now);
    if (w.phase != PHASE_OFF) {
        if (w.linger_on && (wait = left(w.linger, now)) < due)
            due = wait;
        bool still = w.phase == PHASE_ONLINE || w.phase == PHASE_ADDRESS;
        if (still && (w.event || station()->state != WIFI_CONNECTED))
            return 0;
        wait = w.searching || w.phase == PHASE_STARTING || w.phase == PHASE_JOINING ? POLL : WATCH;
        return wait < due ? wait : due;
    }
    if (daily()) {
        uint32_t day = w.synced ? left(w.synced_at + S3_WIFI_DAY, now) : 0;
        uint32_t hour = w.was_tried ? left(w.tried + S3_WIFI_HOUR, now) : 0;
        wait = day > hour ? day : hour;
        if (wait < due)
            due = wait;
    }
    return due;
}

void s3_wifi_arm(s3_task_t *task, uint32_t now)
{
    uint32_t due = s3_wifi_due(now);
    if (due == UINT32_MAX)
        s3_cancel(task);
    /* Called on every pass of the loop: never push an earlier turn back. */
    else if (!task->armed || (int32_t)(task->due - (now + due)) > 0)
        s3_arm(task, now, due, 0);
}

/* ---- Requests ---------------------------------------------------------------- */

void s3_wifi_start(const s3_wifi_radio_t *radio, link_t *links, uint32_t now)
{
    memset(&w, 0, sizeof w);
    w.radio = radio;
    w.links = links;
    w.now = now;
    w.awake = true;
    w.allowed = load_switch(WIFI_KEY);
    w.automatic = load_switch(S3_AUTOMATIC_KEY);
    int64_t synced = 0, utc = svc_utc();
    if (s3_app_load(RADIO_ID, SYNCED_KEY, &synced, sizeof synced) != sizeof synced)
        synced = 0;
    links->synced = synced;
    if (synced && utc >= synced && utc - synced < S3_WIFI_DAY / 1000) {
        w.synced = true;
        w.synced_at = now - (uint32_t)(utc - synced) * 1000;
    }
    known_start();
    w.poke = true;
    publish();
}

void s3_wifi_keep_off(void)
{
    w.allowed = false;
    w.dirty = true;
    publish();
}

size_t s3_wifi_need(void)
{
    return BLOCK + (w.radio ? w.radio->memory : 0);
}

void s3_wifi_lend(void *base, size_t size)
{
    uintptr_t from = ((uintptr_t)base + ALIGN - 1) & ~(uintptr_t)(ALIGN - 1);
    size_t lost = from - (uintptr_t)base;
    if (!w.radio || w.block || !base || size < lost || size - lost < s3_wifi_need())
        return;
    w.block = (block_t *)from;
    w.lent = s3_wifi_need();
    w.block->complete = false; /* What was in it is somebody else's. */
    drop_target();
    if (w.failed && w.reason == LINK_NO_MEMORY && w.holders)
        refresh();
    w.poke = true;
}

void s3_wifi_recall(void)
{
    if (!w.block)
        return;
    bool used = w.phase != PHASE_OFF && (wants_network() || w.jobs & JOB_JOIN);
    power_off();
    if (used || w.jobs & JOB_JOIN)
        fail(LINK_NO_MEMORY, false);
    w.jobs = 0;
    wifi_wipe(w.block, w.lent);
    w.block = NULL;
    w.lent = 0;
    w.poke = true;
    publish();
}

#if S3_WIFI_TX || S3_VENDOR_ON
void s3_wifi_broken(void)
{
    if (w.phase == PHASE_OFF)
        return;
    power_off();
    drop_target();
    fail(LINK_NOT_STARTED, true);
    w.jobs = 0;
    w.poke = true;
    publish();
}
#endif

void s3_wifi_hold(void)
{
    ++w.holders;
    w.failures = 0;
    if (w.failed || w.phase == PHASE_OFF) {
        w.wrong = 0;
        refresh();
    }
    w.poke = true;
}

void s3_wifi_release(void)
{
    if (w.holders && !--w.holders) {
        w.again_on = false;
        if (w.phase != PHASE_OFF && !w.failed)
            stay();
    }
    w.poke = true;
}

unsigned s3_wifi_holds(void)
{
    return w.holders;
}

static void ask_join(link_request_t *r)
{
    ++w.joins;
    leave();
    w.wrong = 0;
    refresh();
    w.jobs |= JOB_JOIN;
    w.joining = false;
    if (!w.block)
        return; /* start() says so. */
    /* A search under way goes on afterwards. */
    w.searching = 0;
    network_t *n = &w.block->target;
    drop_target();
#if S3_VENDOR_ON
    /* What the list on the screen says of it, unless it is a known one. */
    int i = place(&r->name);
    w.block->strict = !r->password[0] && i >= 0 && w.strict >> i & 1;
    for (i = 0; w.block->complete && i < w.links->wifi.near_count; ++i)
        w.block->strict |= w.block->about[i].safe && same(&w.links->wifi.near[i].name, &r->name);
#endif
    if (!r->password[0] && place(&r->name) >= 0 && known_get(&r->name, n))
        return;
    n->name.len = r->name.len <= LINK_NAME_MAX ? r->name.len : LINK_NAME_MAX;
    memcpy(n->name.bytes, r->name.bytes, n->name.len);
    memcpy(n->password, r->password, LINK_PASSWORD_MAX);
}

/* The owner changed their mind: keep nothing of it, and fail nothing. */
static void stop_joining(void)
{
    if (!(w.jobs & JOB_JOIN))
        return;
    w.jobs &= ~JOB_JOIN;
    w.joining = false;
    leave();
    drop_target();
    refresh();
    if (w.phase != PHASE_OFF)
        stay();
}

static void forget(const link_name_t *name)
{
    int i = place(name);
    if (i < 0)
        return;
    bool current = w.phase == PHASE_ONLINE ? i == 0
                   : w.phase >= PHASE_JOINING && same(&w.block->target.name, name);
    if (w.jobs & JOB_JOIN && w.block && same(&w.block->target.name, name))
        stop_joining();
    if (current) {
        leave();
        drop_target();
        stay();
    }
    known_put(NULL, name);
    w.fast_tried = w.probing = false;
}

bool s3_wifi_known(unsigned i, link_name_t *name, bool *locked)
{
    if (!w.radio || i >= w.links->wifi.known_count)
        return false;
    *name = w.links->wifi.known[i];
    *locked = w.secured >> i & 1;
    return true;
}

/* The list in RAM is changed in place, not read again: the first network may
 * be the one that is connected, and no other moves, so the bits that go by
 * place stay right. */
static s3_wifi_kept_t remember(const network_t *n)
{
    if (!w.radio || !valid(n, NULL, 0))
        return S3_WIFI_BAD;
    unsigned count = w.links->wifi.known_count;
    int i = place(&n->name);
    if (i < 0 && count == LINK_KNOWN_MAX)
        return S3_WIFI_FULL;
#if S3_VENDOR_ON
    if (i < 0 && !safe_drop(&n->name))
        return S3_WIFI_UNSAVED;
#endif
    s3_wifi_kept_t done = known_change(&n->name, n);
    if (done)
        return done;
    if (i < 0) {
        i = (int)count;
        w.links->wifi.known[i] = n->name;
        ++w.links->wifi.known_count;
        if (!i)
            w.channel = 0;
    }
    uint8_t bit = 1u << i;
    w.secured = (w.secured & ~bit) | (n->password[0] ? bit : 0);
    w.skip &= ~bit;
    w.wrong &= ~bit;
#if S3_VENDOR_ON
    safe_t safe;
    safe_load(&safe);
#endif
    /* A join under way stores what it has once it is there. */
    if (w.block && same(&w.block->target.name, &n->name))
        memcpy(w.block->target.password, n->password, sizeof n->password);
    w.dirty = w.poke = true;
    publish();
    return S3_WIFI_KEPT;
}

s3_wifi_kept_t s3_wifi_remember(const link_name_t *name, const char *password)
{
    size_t length = strlen(password);
    if (!name->len || name->len > LINK_NAME_MAX || length > LINK_PASSWORD_MAX)
        return S3_WIFI_BAD;
    network_t n = {.name.len = name->len};
    memcpy(n.name.bytes, name->bytes, name->len);
    memcpy(n.password, password, length);
    s3_wifi_kept_t done = remember(&n);
    wifi_wipe(&n, sizeof n);
    return done;
}

s3_wifi_kept_t s3_wifi_forget(const link_name_t *name)
{
    if (!w.radio || place(name) < 0)
        return S3_WIFI_BAD;
    link_name_t copy = *name; /* It may lie in the list. */
    s3_wifi_kept_t done = known_change(&copy, NULL);
    if (done)
        return done;
    forget(&copy); /* The store has it already, so this saves nothing. */
    w.poke = true;
    publish();
    return S3_WIFI_KEPT;
}

bool s3_wifi_ask(link_request_t *r)
{
    bool ours = true;
    switch (w.radio ? r->ask : LINK_ERASE) {
    case LINK_SCAN:
        w.jobs |= JOB_SEARCH;
        if (w.block)
            w.block->complete = false;
        break;
    case LINK_JOIN:
        ask_join(r);
        break;
    case LINK_STOP:
        stop_joining();
        break;
    case LINK_FORGET:
        forget(&r->name);
        break;
    case LINK_WIFI:
        w.allowed = r->on;
        w.dirty = true;
        w.wrong = 0;
        refresh();
        save_switch(WIFI_KEY, r->on);
        if (!r->on) {
            w.jobs = 0;
            power_off();
            drop_target();
        }
        break;
    case LINK_SYNC:
        w.jobs |= JOB_SYNC;
        if (w.failed)
            refresh();
        break;
    default:
        ours = false;
        break;
    }
    wifi_wipe(r->password, sizeof r->password);
    if (ours) {
        w.poke = true;
        publish();
    }
    return ours;
}

bool s3_wifi_allowed(void)
{
    return w.allowed;
}

bool s3_wifi_automatic(void)
{
    return w.automatic;
}

void s3_wifi_clock(bool automatic)
{
    if (automatic == w.automatic)
        return;
    w.automatic = automatic;
    save_switch(S3_AUTOMATIC_KEY, automatic);
    /* Allowed again: at once. */
    w.synced = w.was_tried = false;
    w.poke = true;
}

void s3_wifi_awake(bool awake)
{
    w.poke |= awake && !w.awake;
    w.awake = awake;
}

/* ---- Facts --------------------------------------------------------------------- */

static bool once(bool *flag)
{
    bool v = *flag;
    *flag = false;
    return v;
}

bool s3_wifi_changed(void)
{
    return once(&w.changed);
}

bool s3_wifi_refused(void)
{
    return once(&w.refused);
}

bool s3_wifi_unsaved(void)
{
    return once(&w.unsaved);
}

uint8_t s3_wifi_bars(void)
{
    return w.phase == PHASE_ONLINE ? bars(station()->target.rssi) : 0;
}

uint32_t s3_wifi_version(void)
{
    return w.version;
}

uint8_t s3_wifi_state(void)
{
    return state();
}

uint8_t s3_wifi_reason(void)
{
    return w.failed ? w.reason : 0;
}

uint8_t s3_wifi_joins(void)
{
    return w.joins;
}

bool s3_wifi_joined(s3_wifi_net_t *out)
{
    if (w.phase != PHASE_ONLINE)
        return false;
    const wifi_station_t *s = station();
    /* As it was asked for: a hidden one does not say its name. */
    *out = (s3_wifi_net_t){.channel = s->channel, .security = security(&s->target.bss),
                           .rssi = s->signal, .name.len = s->ssid_size};
    memcpy(out->name.bytes, s->ssid, s->ssid_size);
    return true;
}

bool s3_wifi_searching(void)
{
    return w.searching || w.jobs & JOB_SEARCH;
}

bool s3_wifi_searched(void)
{
    return w.block && w.block->complete;
}

bool s3_wifi_near(unsigned i, s3_wifi_net_t *out)
{
    if (!s3_wifi_searched() || i >= w.links->wifi.near_count)
        return false;
    *out = (s3_wifi_net_t){.name = w.links->wifi.near[i].name, .channel = w.block->about[i].channel,
                           .security = w.block->about[i].security, .rssi = w.block->rssi[i]};
    return true;
}

bool s3_wifi_loudest(unsigned channel, s3_wifi_net_t *out)
{
    if (!s3_wifi_searched() || channel - 1 >= WIFI_CHANNELS || w.block->loudest[channel - 1] == STALE)
        return false;
    *out = (s3_wifi_net_t){.channel = channel, .security = w.block->loudest_security[channel - 1],
                           .rssi = w.block->loudest[channel - 1]};
    return true;
}
