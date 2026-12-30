/* See system.h. */
#include "system.h"
#ifdef S3_BLE
#include "../fiber.h"
#include "../radio/owner.h"
#include "../store.h"
#include "../wifi/system.h"
#if S3_VENDOR_BLE
#include "../boot/catalog/xip.h"
#include "../vendor/ble_radio.h"
#else
#include "board.h"
#endif
#include "native.h"
#include <stdio.h>
#include <string.h>
#ifdef __XTENSA__
#include "ram_plan.h"
#define lent ((s3_ble_memory_t *)(void *)ram_ble)
_Static_assert(sizeof(s3_ble_memory_t) <= RAM_BLE_SIZE, "the RAM plan's ble");
#else
extern s3_ble_memory_t s3_ble_model_memory;
#define lent (&s3_ble_model_memory)
#endif

/* s3_wifi_close's bits are its closers', and this is one. */
enum { WIFI_FOR_BLUETOOTH = 4 };
_Static_assert(!(WIFI_FOR_BLUETOOTH & (S3_WIFI_FOR_ARENA | S3_WIFI_FOR_SLEEP)), "a bit of its own");
_Static_assert((int)LINK_DEVICES_MAX == (int)BLE_BONDS, "a row for every bond");
#if !S3_VENDOR_BLE
enum { S3_BLE_LOOK = 0 };   /* our radio starts on this CPU, in a slice on every turn */
#endif

/* What must outlive the lent memory. */
static struct {
    link_t *links;
    uint32_t now;
    uint8_t closed;             /* S3_BLE_FOR_ bits */
    uint8_t says;               /* s3_ble_says_t */
    int8_t battery;
    enum { OFF, STARTING, ON, CLOSING } __attribute__((packed)) phase;
    bool on : 1, have : 1, dark : 1, poke : 1, changed : 1, tell : 1;
    bool used : 1;              /* by the Keyboard app */
    bool pairing : 1;           /* the window that the owner opened */
    bool dead : 1;              /* the start failed: wait for the next request */
    bool told : 1;              /* that Wi-Fi has the radio, once for a request */
} s;

static uint32_t milliseconds(void *context)
{
    (void)context;
    return s.now;
}

static const ble_system_t services = {
    .milliseconds = milliseconds, .random = s3_ble_random, .load = s3_ble_load, .save = s3_ble_save,
};

static bool past(uint32_t at)
{
    return (int32_t)(s.now - at) >= 0;
}

static void say(s3_ble_says_t what)
{
    s.says = (uint8_t)what;
    s.changed = true;
}

/* ---- The facts ---------------------------------------------------------------- */

static bool online(void)
{
    ble_facts_t f;
    if (s.phase != ON)
        return false;
    ble_facts(&lent->host, &f);
    return f.state == BLE_ONLINE;
}

/* A device is there, if only to pair. */
static bool connected(void)
{
    ble_facts_t f;
    if (s.phase != ON)
        return false;
    ble_facts(&lent->host, &f);
    return f.state >= BLE_CONNECTED;
}

static void publish(void)
{
    ble_facts_t f = {.connected = -1, .code = -1};
    if (s.have)
        ble_facts(&lent->host, &f);
    if (s.phase != ON) {
        f.connected = -1;
        f.code = -1;
    }
    /* The names are not known: the rows say "Device 1". */
    bool same = s.links->bluetooth.on == s.on && s.links->bluetooth.pairing == s.pairing &&
                s.links->bluetooth.count == f.count && s.links->bluetooth.connected == f.connected &&
                s.links->bluetooth.code == f.code;
    if (same)
        return;
    s.links->bluetooth.on = s.on;
    s.links->bluetooth.pairing = s.pairing;
    s.links->bluetooth.count = f.count;
    s.links->bluetooth.connected = f.connected;
    s.links->bluetooth.code = f.code;
    s.changed = true;
}

/* ---- The radio ------------------------------------------------------------------ */

/* The host as the store has it, on no controller yet. */
static bool load(void)
{
    memset(&lent->controller, 0, sizeof lent->controller);
    return ble_init(&lent->host, &lent->controller, &services);
}

/* Silence at once. A device that was connected finds out by itself. */
static void off(void)
{
    if (s.phase == OFF)
        return;
    s3_ble_radio_stop();
    s3_phy_give(S3_PHY_BLUETOOTH);
    s.phase = OFF;
#if !S3_VENDOR_BLE
    memset(&lent->ll, 0, sizeof lent->ll);  /* the key of the session */
    memset(&lent->radio, 0, sizeof lent->radio);
#endif
    load();
}

/* Bring the memory to where the switch and the closers want it. */
static void settle(void)
{
    bool want = s.on && !s.closed;
    if (want == s.have)
        return;
    if (want) {
        /* What was in it is somebody else's. */
        memset(lent, 0, sizeof *lent);
        s.have = true;
        load();
        return;
    }
    off();
    s.have = s.pairing = false;
    memset(lent, 0, sizeof *lent);
}

static bool wanted(void)
{
    return !s.dead && (s.used || s.pairing);
}

/* Somebody waits for the network, so its radio is no longer lingering. */
static bool wifi_wanted(void)
{
    return s3_wifi_allowed() &&
           (s3_wifi_holds() || s3_wifi_searching() || s3_wifi_state() == LINK_CONNECTING);
}

/* 1: the radio is ours. 0: Wi-Fi has yet to say goodbye, ask again. -1: it is
 * in use. */
static int take(void)
{
    if (wifi_wanted())
        return -1;
    bool gone = true, ours;
    if (s3_phy_owner() == S3_PHY_WIFI) {
        /* It only lingers. It may start again as soon as somebody wants it,
         * and then finds the radio taken. */
        gone = s3_wifi_close(WIFI_FOR_BLUETOOTH);
        ours = s3_phy_take(S3_PHY_BLUETOOTH);
        s3_wifi_open(WIFI_FOR_BLUETOOTH);
    } else {
        ours = s3_phy_take(S3_PHY_BLUETOOTH);
    }
    return ours ? 1 : gone ? -1 : 0;
}

/* No radio now. The app goes on waiting for it, a pairing window does not. */
static void refused(s3_ble_says_t why)
{
    if (!s.told)
        say(why);
    s.told = true;
    s.pairing = false;
    lent->again = s.now + S3_BLE_AGAIN;
}

static void failed(void)
{
    s.dead = s.tell = true;
    s.pairing = false;
    say(S3_BLE_SAYS_NOT_STARTED);
}

static void start(void)
{
    if (!lent->host.ready && !load()) {
        failed(); /* no random numbers, or no room for our identity */
        return;
    }
    int ours = take();
    if (ours < 0)
        refused(S3_BLE_SAYS_WIFI);
    else if (!ours)
        lent->again = s.now + S3_BLE_LOOK;
    if (ours <= 0)
        return;
    lent->lingers = false;
    lent->due = s.now;
    s.phase = STARTING;
}

static void starting(void)
{
#if S3_VENDOR_BLE
    int up = s3_ble_radio_start(lent, s.now);
#else
    int up = s3_ble_radio_start(lent, &lent->radio, s.now);
#endif
    if (!up) {
        lent->due = s.now + S3_BLE_LOOK;
        return;
    }
    if (up > 0) {
        s.phase = ON;
#if !S3_VENDOR_BLE
        ble_ll_init(&lent->ll, &lent->radio, &services, &lent->host, &lent->controller);
#endif
        /* The lock can take reports back only until the controller has them.
         * Eight packets hold at most four of Sushi's press/release pairs. */
        if (lent->controller.acl_count > 8)
            lent->controller.acl_count = 8;
        if (s.battery >= 0)
            ble_battery(&lent->host, (unsigned)s.battery);
        if (ble_on(&lent->host) && (!s.pairing || ble_pair(&lent->host))) {
            lent->lingers = s.told = false;
            lent->due = s.now;
            if (s.says == S3_BLE_SAYS_WIFI || s.says == S3_BLE_SAYS_GAVE_WAY)
                say(S3_BLE_SAYS_NOTHING);
            return;
        }
    }
    off();
    failed();
}

static void poll(void)
{
#if S3_VENDOR_BLE
    uint32_t radio = s3_ble_radio_poll(s.now);
#else
    uint32_t radio = S3_BLE_LINGER;
    ble_ll_poll(&lent->ll);
#endif
    uint32_t wait = ble_poll(&lent->host);
    if (wait > radio)
        wait = radio;
    lent->due = s.now + (wait < S3_BLE_LINGER ? wait : S3_BLE_LINGER);
}

/* Once the host is off. The closed controller stops in order, which takes a
 * moment, but only when nobody waits for its place: else off() cuts it. */
static bool ended(void)
{
#if S3_VENDOR_BLE
    return s3_ble_radio_end(s.now);
#else
    return true;
#endif
}

static void running(void)
{
#if !S3_VENDOR_BLE
    s3_ble_radio_warm(s.now);
#endif
    if (s3_ble_radio_broken()) {
        off();
        if (++lent->breaks > S3_BLE_BREAKS)
            failed();
        s.poke = true;
        return;
    }
    poll();
    ble_facts_t f;
    ble_facts(&lent->host, &f);
    if (f.failure == BLE_FAILED_STORE && !lent->unsaved)
        say(S3_BLE_SAYS_UNSAVED);
    lent->unsaved = f.failure == BLE_FAILED_STORE;
    if (s.pairing && !f.pairing)
        s.pairing = false; /* it ended with a device */
    if (s.dark && f.state != BLE_ONLINE) {
        off(); /* Nobody watches. It is back with the light. */
        return;
    }
    if (wanted()) {
        lent->lingers = false;
        return;
    }
    if (!lent->lingers) {
        lent->lingers = true;
        lent->until = s.now + S3_BLE_LINGER;
    }
    if (s.dark || past(lent->until)) {
        ble_off(&lent->host);
        if (!lent->host.link.up && ended()) {
            off();
            return;
        }
        s.phase = CLOSING;
        lent->until = s.now + S3_BLE_GOODBYE;
        poll();
    }
}

/* ---- The system's side -------------------------------------------------------------- */

void s3_ble_system_start(link_t *links)
{
    uint8_t on = 0;
    memset(&s, 0, sizeof s);
    s.links = links;
    s.battery = -1;
#if S3_VENDOR_BLE
    s3_library_rest = s3_ble_radio_rest;
#else
    s3_ble_radio_init(NULL);
#endif
    s.on = s3_app_load(S3_SYSTEM_ID, S3_BLE_SWITCH, &on, 1) == 1 && on == 1;
    settle();
    publish();
}

void s3_ble_system_run(void *context, uint32_t now)
{
    (void)context;
    s.now = now;
    s.poke = false;
    settle();
    if (s.have) {
        if (s.dark && !online())
            s.pairing = false;
        switch (s.phase) {
        case OFF:
            if (wanted() && !s.dark && past(lent->again))
                start();
            break;
        case STARTING:
            if (wanted() && !s.dark)
                starting();
            else
                off();
            break;
        case ON:
            running();
            break;
        case CLOSING:
            poll();
            if (past(lent->until) || (!lent->host.link.up && ended()))
                off();
            s.poke = s.phase == OFF && wanted();
            break;
        }
    }
    publish();
}

void s3_ble_system_arm(s3_task_t *task, uint32_t now)
{
    s.now = now;
    uint32_t at = now;
    if (!s.poke) {
        bool waits = s.phase == OFF && s.have && wanted() && !s.dark;
        if (s.phase == OFF && !waits) {
            s3_cancel(task);
            return;
        }
        if (waits)
            at = lent->again;
        else if (!s3_ble_radio_broken()) {
            if (s3_ble_radio_told())
                lent->due = now;
            at = lent->due;
            if ((s.phase == CLOSING || lent->lingers) && (int32_t)(lent->until - at) < 0)
                at = lent->until;
        }
    }
    s3_arm(task, now, past(at) ? 0 : at - now, 0);
}

bool s3_ble_system_ask(const link_request_t *request)
{
    if (request->ask != LINK_BLUETOOTH && request->ask != LINK_PAIR && request->ask != LINK_PAIR_STOP &&
        request->ask != LINK_FORGET_DEVICE)
        return false;
    s.links->bluetooth.failed = false;
    s.poke = true;
    switch (request->ask) {
    case LINK_BLUETOOTH: {
        const uint8_t on = request->on;
        s.on = on;
        s.dead = false;
        if (!s3_app_save(S3_SYSTEM_ID, S3_BLE_SWITCH, &on, 1))
            say(S3_BLE_SAYS_UNSAVED);
        settle();
        break;
    }
    case LINK_PAIR:
        if (!s.have || lent->host.count >= BLE_BONDS) {
            s.links->bluetooth.failed = true;
            s.links->bluetooth.reason = s.have ? LINK_FULL : LINK_NOT_ALLOWED;
            break;
        }
        s.pairing = true;
        s.dead = s.told = false;
        lent->again = s.now;
        lent->breaks = 0;
        if (s.phase == ON)
            ble_pair(&lent->host);
        break;
    case LINK_PAIR_STOP:
        s.pairing = false;
        if (s.phase == ON)
            ble_stop_pairing(&lent->host);
        break;
    default:
        if (s.have)
            ble_forget(&lent->host, request->device);
        break;
    }
    publish();
    s.changed = false; /* The caller tells the shell. */
    return true;
}

bool s3_ble_changed(void)
{
    bool changed = s.changed;
    s.changed = false;
    return changed;
}

s3_ble_says_t s3_ble_says(void)
{
    return (s3_ble_says_t)s.says;
}

void s3_ble_read(void)
{
    s.says = S3_BLE_SAYS_NOTHING;
}

void s3_ble_give_way(void)
{
    if (s.phase == OFF || !wifi_wanted() || (wanted() && connected()))
        return;
    bool waited = wanted();
    off();
    if (waited)
        refused(S3_BLE_SAYS_GAVE_WAY);
    publish();
    s.poke = true;
}

void s3_ble_dark(bool dark)
{
    s.poke |= dark != s.dark && s.have;
    s.dark = dark;
}

bool s3_ble_awake(void)
{
    return (s.used && online()) || (s.pairing && connected());
}

void s3_ble_battery(int percent)
{
    if (percent < 0 || percent == s.battery)
        return;
    s.battery = (int8_t)(percent > 100 ? 100 : percent);
    if (s.phase == ON) {
        ble_battery(&lent->host, (unsigned)s.battery);
        s.poke = true;
    }
}

bool s3_ble_close(unsigned who)
{
    s.closed |= (uint8_t)who;
    if (s3_fiber_self()) {
        s.poke |= s.have;
        return !s.have;
    }
    settle();
    return true;
}

void s3_ble_open(unsigned who)
{
    s.closed &= (uint8_t)~who;
    s.poke |= s.on;
}

/* ---- The Keyboard app ------------------------------------------------------------------ */

bool s3_ble_use(bool on)
{
    if (on && !s.have)
        return false;
    if (on != s.used) {
        s.used = on;
        s.poke = s.have;
    }
    if (on) {
        s.dead = s.told = false;
        lent->again = s.now;
        lent->breaks = 0;
    } else if (!s.pairing && s.says != S3_BLE_SAYS_UNSAVED) {
        s3_ble_read(); /* It was for this app. */
    }
    return on;
}

void s3_ble_use_state(os_hid_t *out)
{
    *out = (os_hid_t){
        .online = s.used && online(), .failed = !s.used || s.dead, .pairing = s.pairing, .code = -1,
    };
}

bool s3_ble_use_send(unsigned report, const uint8_t *bytes, size_t size)
{
    if (!s.used || s.phase != ON || !ble_send(&lent->host, report, bytes, size))
        return false;
    s.poke = true;
    return true;
}

void s3_ble_use_drop(void)
{
    /* A keyboard that already left may still have reports in the queue.
     * Keep its releases: bluetooth_off() can no longer send them again. */
    if (s.phase == ON)
        ble_drop(&lent->host, !s.used);
}

bool s3_ble_line(char line[S3_BLE_LOG])
{
#if S3_VENDOR_BLE
    (void)line;
    return false;
#else
    if (!s.tell)
        return false;
    s.tell = false;
    const s3_ble_facts_t *f = s3_ble_radio_facts();
    snprintf(line, S3_BLE_LOG, "@bluetooth error %u phy %u core %d slices %u longest %u\n", (unsigned)f->error,
             (unsigned)f->phy, (int)f->core, (unsigned)f->slices, (unsigned)f->longest);
    return true;
#endif
}
#endif
