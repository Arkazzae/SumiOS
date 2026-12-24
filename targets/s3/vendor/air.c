#include "air.h"
#include "across.h"
#include "cut.h"
#include "data.h"
#include "heap.h"
#include "kernel.h"
#include "log.h"
#include "network.h"
#include "port_s3.h"
#include "power.h"
#include "station.h"
#include "wpa/port.h"
#include "../clock.h"
#include "../vault.h"
#include "../wifi/crypto.h"
#include <string.h>

enum {
    PRIORITY = 5,               /* of vn_task. The library's task has 23. */
    DOUBTS = 2,                 /* refused keys before the password is in question */
    UNKNOWN = -70,              /* dBm, until the library has measured */
    REPORT_MS = 60000,          /* between two of a link that works */
};
/* The library's reasons (wifi_err_reason_t) for an access point that is there
 * and does not answer, and for the last one that was left to try. */
enum { AUTH_EXPIRED = 2, ASSOC_EXPIRED = 4, TIMED_OUT = 39, NO_BEACON = 200, NONE_LEFT = 205 };

va_facts_t va_facts;
/* The rest of it is the library's own. */
const wifi_config_t wifi_default_config = {.channels = 0x1fff, .backoff = 1000, .backoff_max = 32000, .attempts = 6};

static struct {
    s3_wifi_radio_t *radio;
    uint8_t *memory;
    size_t size, taken;         /* and what of it vn_open() took */
    wifi_station_t *station;    /* the manager's, while it has the radio on */
    vn_frame_t held;            /* what the stack reads now, `buffer` NULL for none */
    uint32_t now, clock, since; /* since: when this state or the last beat came */
    uint32_t beat, starts;
    uint32_t reported;
    uint8_t turn, look;         /* what CPU1's words belong to. look: 0 without a search */
    uint8_t given;              /* the slot that ip/ writes into, plus one */
    bool begun, lost;           /* the start that the manager waits for has begun */
} a;

static uint32_t now(void) { return a.radio->driver.milliseconds(a.radio->driver.context); }

/* ---- The log */

static void note(vl_step_t step, int32_t x, int32_t y, int32_t z) { vl_add(now(), step, x, y, z); }

/* Addresses after a fault, if they are some. A damaged one may be four letters
 * of anything. */
static int32_t place(uint32_t at)
{
    static const struct {
        uint32_t from, size;
    } known[] = {{0, 0x1000}, {0x3c000000, 0x2000000}, {0x3fc88000, 0x78000}, {0x40000000, 0x60000},
                 {0x40370000, 0x70000}, {0x42000000, 0x2000000}, {0x60000000, 0x110000}};
    for (unsigned i = 0; i < sizeof known / sizeof *known; ++i)
        if (at - known[i].from < known[i].size)
            return (int32_t)at;
    return 0;
}

static void report(void)
{
    a.reported = now();
    note(VL_HEAP, (int32_t)vn_facts.free, (int32_t)vn_facts.least, (int32_t)vn_facts.refused);
    note(VL_STACK, (int32_t)vn_facts.stack, (int32_t)vp_unheard, (int32_t)vn_facts.task);
    note(VL_FRAMES, (int32_t)vn_facts.dropped, (int32_t)vn_facts.unsent, 0);
    note(VL_FLASH, (int32_t)vx_facts.holds, (int32_t)vx_facts.answer, (int32_t)vx_facts.still);
    note(VL_BUS, (int32_t)vx_facts.bus, (int32_t)vx_facts.held, (int32_t)vx_facts.missed);
}

/* How far a try came, from what CPU1 has written down. */
static void tell_try(unsigned why, unsigned reason)
{
    note(VL_LINK, (int32_t)why, (int32_t)reason, vs_link.reached);
    note(VL_ANSWER, vs_link.code, vs_link.sae, 0);
    note(VL_SIGNAL, vs_link.channel, vs_link.rssi, 0);
}

/* ---- To CPU1 */

/* It empties this ring in every state. One that is full means that it is gone. */
static bool ask(const void *record, unsigned size)
{
    if (va_facts.state != VA_ON && va_facts.state != VA_STOPPING)
        return false;
    bool ok = vh_push(&vn_to, record, size, NULL, 0);
    a.lost |= !ok;
    vn_kick();
    return ok;
}

static void give_back(void)
{
    if (!a.held.buffer)
        return;
    a.held.kind = VN_BACK;
    ask(&a.held, sizeof a.held);
    a.held = (vn_frame_t){0};
}

static uint8_t next(uint8_t n) { return (uint8_t)(n % 255 + 1); }

static void leave(void)
{
    const vn_ask_t q = {.kind = VN_LEAVE, .turn = a.turn = next(a.turn)};
    ask(&q, sizeof q);
}

/* ---- The station */

static void join(wifi_station_t *s)
{
    vn_join_t j = {.kind = VN_JOIN, .turn = a.turn = next(a.turn), .size = s->ssid_size};
    j.least = !s->password[0] ? VS_OPEN : s->strict ? VS_WPA3 : VS_WPA2;
    uint16_t channels = s->config.channels;
    if (channels && !(channels & (channels - 1)))
        j.channel = (uint8_t)(__builtin_ctz(channels) + 1);
    memcpy(j.name, s->ssid, s->ssid_size);
    memcpy(j.password, s->password, sizeof s->password);
    s->state = WIFI_SCANNING;
    note(VL_JOIN, j.channel, j.least, s->attempts + 1);
    ask(&j, sizeof j);
    vault_wipe(&j, sizeof j);
}

static void rest(wifi_station_t *s)
{
    vault_wipe(s->password, sizeof s->password);
    s->state = WIFI_IDLE;
}

static void end(wifi_station_t *s, wifi_event_t event, unsigned detail)
{
    rest(s);
    s->upper.notify(s->upper.context, event, detail);
}

void wifi_init(wifi_station_t *s, const wifi_driver_t *driver, const wifi_upper_t *upper,
               const wifi_config_t *config, const uint8_t mac[6])
{
    memset(s, 0, sizeof *s);
    s->driver = driver;
    s->upper = *upper;
    s->config = *config;
    memcpy(s->mac, mac, 6);
    a.station = s;
}

bool wifi_scan(wifi_station_t *s)
{
    (void)s;
    static uint8_t looks;
    const vn_ask_t q = {.kind = VN_LOOK, .turn = a.look = looks = next(looks)};
    return ask(&q, sizeof q);
}

bool wifi_connect(wifi_station_t *s, const uint8_t *ssid, unsigned ssid_size, const char *pass)
{
    size_t size = pass ? strnlen(pass, sizeof s->password) : 0;
    bool good = !size || (size >= 8 && size < sizeof s->password);
    for (size_t i = 0; good && i < size; ++i)
        good = pass[i] >= ' ' && pass[i] <= '~';
    if (!good || !ssid_size || ssid_size > sizeof s->ssid)
        return false;
    memcpy(s->ssid, ssid, ssid_size);
    s->ssid_size = (uint8_t)ssid_size;
    memset(s->password, 0, sizeof s->password);
    if (size)
        memcpy(s->password, pass, size);
    s->attempts = s->handshakes = s->why = s->reason = 0;
    s->backoff = s->config.backoff;
    s->limit = now() + VA_JOIN_MS;
    join(s);
    return true;
}

void wifi_disconnect(wifi_station_t *s)
{
    give_back();
    a.given = 0;
    if (s->state == WIFI_CONNECTED || s->state == WIFI_SCANNING)
        leave();
    rest(s);
}

/* One attempt is over. */
static void failed(wifi_station_t *s, const vn_link_t *l)
{
    s->why = l->why;
    s->reason = l->reason;
    if (l->why == VS_SECURITY) {
        end(s, WIFI_EVENT_UNSUPPORTED, 0);
        return;
    }
    if (l->why == VS_PASSWORD && ++s->handshakes >= DOUBTS) {
        end(s, WIFI_EVENT_FAILED, 0);      /* or the signal: wifi_cause() */
        return;
    }
    /* To find nothing takes the longest, and rarely changes. */
    s->attempts = (uint8_t)(s->attempts + (l->why == VS_ABSENT ? 2 : 1));
    if (s->attempts >= s->config.attempts) {
        end(s, l->why == VS_ABSENT ? WIFI_EVENT_NOT_FOUND : WIFI_EVENT_FAILED, 0);
        return;
    }
    s->state = WIFI_WAITING;
    s->deadline = now() + s->backoff;
    s->backoff = s->backoff * 2 < s->config.backoff_max ? s->backoff * 2 : s->config.backoff_max;
}

void wifi_tick(wifi_station_t *s)
{
    if (s->state == WIFI_CONNECTED && vn_facts.rssi)
        s->signal = s->target.rssi = vn_facts.rssi;
    if (s->state != WIFI_WAITING && s->state != WIFI_SCANNING)
        return;
    if ((int32_t)(now() - s->limit) >= 0) {
        if (s->state == WIFI_SCANNING) {
            tell_try(VS_NOTHING_WRONG, 0);
            leave();
        }
        end(s, WIFI_EVENT_FAILED, 0);
    } else if (s->state == WIFI_WAITING && (int32_t)(now() - s->deadline) >= 0) {
        join(s);
    }
}

uint8_t wifi_cause(const wifi_station_t *s)
{
    switch (s->why) {
    case VS_NOTHING_WRONG:
    case VS_ABSENT:
    case VS_SECURITY:
    case VS_LEFT:
        return LINK_OUT_OF_REACH;
    case VS_PASSWORD:
        return LINK_DOUBT;
    case VS_GONE:
        return LINK_WEAK;
    }
    switch (s->reason) {
    case 0:                         /* the library did not begin */
        return LINK_NOT_STARTED;
    case NONE_LEFT:
        return LINK_OUT_OF_REACH;
    case AUTH_EXPIRED:
    case ASSOC_EXPIRED:
    case TIMED_OUT:
    case NO_BEACON:
        return LINK_WEAK;
    default:
        return LINK_REFUSED;
    }
}

uint8_t *wifi_buffer(wifi_station_t *s)
{
    (void)s;
    for (unsigned i = 0; !a.given && va_facts.state == VA_ON && i < VN_SLOTS; ++i)
        if (!__atomic_load_n(&vn_busy[i], __ATOMIC_ACQUIRE))
            a.given = (uint8_t)(i + 1);
    return a.given ? vn_slot(a.given - 1u) : NULL;
}

bool wifi_send(wifi_station_t *s, const uint8_t *ether, unsigned size)
{
    if (s->state != WIFI_CONNECTED || !a.given || ether != vn_slot(a.given - 1u) || size < 14 || size > VN_FRAME)
        return false;
    const vn_send_t q = {.kind = VN_SEND, .slot = (uint8_t)(a.given - 1), .size = (uint16_t)size};
    vn_busy[q.slot] = 1;            /* before CPU1 can clear it */
    a.given = 0;
    return ask(&q, sizeof q);
}

/* ---- From CPU1 */

static void on_link(const vn_link_t *l)
{
    wifi_station_t *s = a.station;
    if (!s || l->turn != a.turn || (s->state != WIFI_SCANNING && s->state != WIFI_CONNECTED))
        return;
    if (!l->up) {
        tell_try(l->why, l->reason);
        if (s->state == WIFI_CONNECTED) {
            report();
            s->why = l->why;
            s->reason = l->reason;
            end(s, WIFI_EVENT_DISCONNECTED, l->reason);
        } else {
            failed(s, l);
        }
        return;
    }
    wifi_bss_t *b = &s->target.bss;
    *b = (wifi_bss_t){.channel = l->channel, .ssid_size = s->ssid_size, .has_rsn = s->password[0] != 0};
    memcpy(b->bssid, l->bssid, sizeof b->bssid);
    memcpy(b->ssid, s->ssid, s->ssid_size);
    b->security = l->wpa3 ? WIFI_WPA3_SAE : b->has_rsn ? WIFI_WPA2_PSK : WIFI_OPEN;
    b->rsn.akm[0] = WIFI_SUITE_SAE;
    b->rsn.akm_count = l->wpa3;
    s->channel = l->channel;
    s->only = l->only;
    s->signal = s->target.rssi = UNKNOWN;
    vault_wipe(s->password, sizeof s->password);
    s->state = WIFI_CONNECTED;
    note(VL_UP, l->channel, vs_link.rssi, l->wpa3 ? 3 : b->has_rsn ? 2 : 0);
    report();
    s->upper.notify(s->upper.context, WIFI_EVENT_CONNECTED, 0);
}

/* The library tells a word for each access point where our own station reads
 * its beacon. */
static void on_heard(const vn_heard_t *h)
{
    static const struct {
        uint8_t security, akms;
        bool rsn, wpa1;
    } kinds[] = {
        [WA_AUTH_OPEN] = {WIFI_OPEN, 0, false, false},
        [WA_AUTH_WEP] = {WIFI_UNSUPPORTED, 0, false, false},
        [WA_AUTH_WPA] = {WIFI_UNSUPPORTED, 0, false, true},
        [WA_AUTH_WPA2] = {WIFI_WPA2_PSK, 1, true, false},
        [WA_AUTH_WPA_WPA2] = {WIFI_WPA2_PSK, 1, true, true},
        [WA_AUTH_WPA3] = {WIFI_WPA3_SAE, 2, true, false},
        [WA_AUTH_WPA2_WPA3] = {WIFI_WPA3_SAE, 3, true, false},
    };
    bool known = h->auth < sizeof kinds / sizeof *kinds && (h->auth == WA_AUTH_OPEN || kinds[h->auth].security);
    wifi_bss_t b = {.channel = h->channel, .ssid_size = h->size, .has_rsn = true, .security = WIFI_UNSUPPORTED};
    memcpy(b.bssid, h->bssid, sizeof b.bssid);
    memcpy(b.ssid, h->name, h->size);
    if (known) {
        b.has_rsn = kinds[h->auth].rsn;
        b.wpa1 = kinds[h->auth].wpa1;
        b.capability = h->auth == WA_AUTH_OPEN ? 0 : WIFI_CAP_PRIVACY;
        if (kinds[h->auth].akms & 1)
            b.rsn.akm[b.rsn.akm_count++] = WIFI_SUITE_PSK;
        if (kinds[h->auth].akms & 2)
            b.rsn.akm[b.rsn.akm_count++] = WIFI_SUITE_SAE;
        /* As the driver will see it when it joins (hooks.c). */
        bool ccmp = (h->pairwise == WA_CIPHER_CCMP || h->pairwise == WA_CIPHER_TKIP_CCMP) &&
                    (h->group == WA_CIPHER_CCMP || (WPA_GROUP_TKIP && h->group == WA_CIPHER_TKIP));
        if (!b.has_rsn || ccmp)
            b.security = kinds[h->auth].security;
    }
    s3_wifi_heard(&b, h->country, h->rssi);
}

/* True for a frame, which is the manager's until the next call. */
static bool take(const uint8_t *packet)
{
    switch (packet[0]) {
    case VN_CAME:
        memcpy(&a.held, packet, sizeof a.held);
        if (!a.station || a.station->state != WIFI_CONNECTED)
            break;
        a.station->upper.deliver(a.station->upper.context, a.held.data, a.held.size);
        return true;
    case VN_LINK:
        on_link((const void *)packet);
        break;
    case VN_HEARD:
        if (a.look && packet[1] == a.look)
            on_heard((const void *)packet);
        break;
    case VN_LOOKED:
        if (a.look && packet[1] == a.look) {
            a.look = 0;
            if (a.station)
                a.station->upper.notify(a.station->upper.context, WIFI_EVENT_SCAN_DONE,
                                        ((const vn_looked_t *)(const void *)packet)->whole);
        }
        break;
    }
    return false;
}

static unsigned poll(void *context, unsigned budget)
{
    (void)context;
    _Alignas(8) uint8_t packet[VH_PACKET];
    unsigned n = 0, size;
    give_back();
    if (va_facts.state != VA_ON && va_facts.state != VA_STOPPING)
        return 0;
    while (n < budget && (size = vh_pop(&vn_from, packet))) {
        ++n;
        bool frame = take(packet);
        vault_wipe(packet, size);
        if (frame)
            break;
        give_back();
    }
    return n;
}

/* ---- The driver */

/* On CPU1. */
static void island(void)
{
    vd_load();                      /* not earlier: the ROM's start of CPU1 had its stack there */
    vk_heap_init();
    vk_heap_add(a.memory + a.taken, a.size - a.taken);
    vk_init(s3_ticks_us, vk_malloc, vk_free);
    if (!vk_task_start(vn_task, "network", VN_STACK, NULL, PRIORITY))
        vn_facts.state = VN_FAILED;
    vk_run();
}

static void enter(va_state_t state)
{
    va_facts.state = (uint8_t)state;
    a.since = a.clock;
}

/* CPU1 stands still, and its data are still there. */
static void tell_end(va_reason_t why)
{
    if (why == VA_FINE) {
        note(VL_OFF, (int32_t)(a.clock - a.since), 0, 0);
        report();
        return;
    }
    note(VL_CUT, why, va_facts.during, va_facts.step);
    note(VL_ERROR, va_facts.error, (int32_t)va_facts.cuts, 0);
    if (vp_fault.kind) {
        note(VL_FAULT, (int32_t)vp_fault.kind, (int32_t)vp_fault.cause, place(vp_fault.pc));
        note(VL_PLACE, place(vp_fault.address), place(vp_fault.double_pc ? vp_fault.double_pc : vp_fault.break_pc), 0);
    }
    if (vs_link.state != VS_APART)
        tell_try(VS_NOTHING_WRONG, 0);
    report();
}

static void finish(va_reason_t why)
{
    va_facts.reason = (uint8_t)why;
    va_facts.during = va_facts.state;
    va_facts.step = vs_facts.step;
    va_facts.error = vs_facts.error;
    va_facts.cuts += why != VA_FINE;
    vp_stop();
    vr_cut();                       /* the MAC writes into the memory until then */
    tell_end(why);
    memset(a.memory, 0, a.size);
    vd_load();                      /* the supplicant's keys, wherever it was */
    a.held = (vn_frame_t){0};
    a.given = a.look = 0;
    a.lost = false;
    enter(VA_OFF);
}

static void begin(void)
{
    /* The tables of AES are made with the first key and kept, for both CPUs. On
     * CPU1 a cut could leave half of them, which nobody would make again. */
    wifi_aes_t first;
    wifi_aes_key(&first, (const uint8_t[16]){0});
    a.taken = vn_open(a.memory);
    enter(VA_STARTING);
    note(VL_STARTS, (int32_t)++a.starts, 0, 0);
    vp_start(island);
}

static int start(void *context, void *memory, size_t size)
{
    (void)context;
    (void)memory;
    (void)size;
    if (!a.begun && va_facts.state == VA_OFF) {     /* not before the last one has ended */
        a.begun = true;
        begin();
    } else if (a.begun && va_facts.state == VA_OFF) {
        a.begun = false;
        return -1;
    }
    return a.begun && va_facts.state == VA_ON;
}

static void stop(void *context)
{
    (void)context;
    give_back();
    a.station = NULL;
    a.begun = false;
    a.given = a.look = 0;
    if (va_facts.state != VA_STARTING && va_facts.state != VA_ON)
        return;
    note(VL_STOPS, va_facts.state, 0, 0);
    enter(VA_STOPPING);
    vn_close();
}

static uint8_t why(void *context)
{
    (void)context;
    return LINK_NOT_STARTED;
}

static bool ready(void *context)
{
    (void)context;
    return va_facts.state == VA_ON;
}

/* The library tunes and filters by itself. */
static void set_channel(void *context, unsigned channel) { (void)context, (void)channel; }
static void set_filter(void *context, const uint8_t mac[6], const uint8_t *bssid) { (void)context, (void)mac, (void)bssid; }

void va_init(s3_wifi_radio_t *radio, const uint8_t mac[6], uint32_t (*milliseconds)(void *), void *memory, size_t size)
{
    memset(&a, 0, sizeof a);
    *radio = (s3_wifi_radio_t){
        .driver = {.set_channel = set_channel, .set_filter = set_filter, .milliseconds = milliseconds},
        .start = start, .stop = stop, .why = why, .poll = poll, .ready = ready,
    };
    memcpy(radio->mac, mac, 6);
    a.radio = radio;
    a.memory = memory;
    a.size = size;
    va_facts = (va_facts_t){0};
}

/* Nobody else takes what comes in while the manager has no use for it. */
static void drain(void)
{
    const wifi_station_t *s = a.station;
    if (!s || (s->state == WIFI_IDLE && !a.look))
        while (poll(NULL, 1)) {}
}

static void runs(void)
{
    note(VL_RUNS, (int32_t)(a.clock - a.since), 0, 0);
    note(VL_POWER, vs_facts.power, 4 * VENDOR_DBM, 0);
    enter(VA_ON);
}

bool va_turn(uint32_t now)
{
    uint32_t passed = now - a.now;
    a.now = now;
    a.clock += passed < VA_TURN_MS ? passed : VA_TURN_MS;
    va_state_t state = va_facts.state;
    if (state == VA_OFF)
        return true;
    if (vn_facts.beat != a.beat) {
        a.beat = vn_facts.beat;
        if (state == VA_ON)
            a.since = a.clock;
    }
    uint32_t since = a.clock - a.since;
    if (vp_fault.kind)
        finish(VA_FAULT);
    else if (vn_facts.state == VN_FAILED)
        finish(VA_FAILED);
    else if (state == VA_ON && (a.lost || vh_refused(&vn_from) || vn_facts.state != VN_ON))
        finish(VA_LOST);
    else if (state == VA_STOPPING && vn_facts.state == VN_OFF)
        finish(VA_FINE);
    else if (since >= (state == VA_STARTING ? VA_START_MS : state == VA_ON ? VA_SILENT_MS : VA_STOP_MS))
        finish(VA_LATE);
    else if (state == VA_STARTING && vn_facts.state == VN_ON)
        runs();
    else
        drain();
    if (a.station && a.station->state == WIFI_CONNECTED && now - a.reported >= REPORT_MS)
        report();
    return state != VA_ON || va_facts.state != VA_OFF;
}
