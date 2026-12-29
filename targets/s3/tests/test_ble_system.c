/* ble/system.c, Bluetooth's task: the real host and link layer on a radio that
 * the test plays, with stand-ins for the board, for Wi-Fi and for the store.
 *
 * A connection here is a CONNECT_IND and empty packets. The encryption that
 * makes it a bonded one is set by hand: test_ble_air.py does that part. */
#include "test.h"
#include "../ble/board.h"
#include "../ble/native.h"
#include "../ble/system.h"
#include "../radio/owner.h"
#include "../store.h"
#include "../wifi/system.h"
#include <string.h>

s3_ble_memory_t s3_ble_model_memory;
#define m s3_ble_model_memory
static link_t links;
static s3_task_t task;
static uint32_t now;

/* ---- The store ---- */

static struct {
    uint8_t on, record[BLE_RECORD];
    size_t on_size, size;
    unsigned saves, loads;
    bool full;
} store;

size_t s3_app_load(const char *id, const char *name, void *data, size_t capacity)
{
    CHECK(!strcmp(id, S3_SYSTEM_ID) && !strcmp(name, S3_BLE_SWITCH) && capacity == 1);
    if (store.on_size)
        memcpy(data, &store.on, 1);
    return store.on_size;
}
bool s3_app_save(const char *id, const char *name, const void *data, size_t size)
{
    CHECK(!strcmp(id, S3_SYSTEM_ID) && !strcmp(name, S3_BLE_SWITCH) && size == 1);
    if (store.full)
        return false;
    memcpy(&store.on, data, 1);
    store.on_size = 1;
    return true;
}
size_t s3_ble_load(void *context, uint8_t *data, size_t capacity)
{
    (void)context;
    CHECK(store.size <= capacity);
    ++store.loads;
    memcpy(data, store.record, store.size);
    return store.size;
}
bool s3_ble_save(void *context, const uint8_t *data, size_t size)
{
    (void)context;
    if (store.full)
        return false;
    ++store.saves;
    memcpy(store.record, data, size);
    store.size = size;
    return true;
}
bool s3_ble_random(void *context, uint8_t *out, unsigned size)
{
    static uint8_t next;
    (void)context;
    while (size--)
        *out++ = next = (uint8_t)(next * 5 + 113);
    return true;
}

/* ---- Wi-Fi ---- */

static struct {
    bool allowed, searching, on;
    uint8_t state, closed;
    unsigned holds, stopped;
} wifi;

bool s3_wifi_allowed(void) { return wifi.allowed; }
unsigned s3_wifi_holds(void) { return wifi.holds; }
bool s3_wifi_searching(void) { return wifi.searching; }
uint8_t s3_wifi_state(void) { return wifi.state; }
bool s3_wifi_close(unsigned who)
{
    CHECK(!(who & (S3_WIFI_FOR_ARENA | S3_WIFI_FOR_SLEEP)));
    wifi.closed |= (uint8_t)who;
    wifi.stopped += wifi.on;
    wifi.on = false;
    s3_phy_give(S3_PHY_WIFI);
    return true;
}
void s3_wifi_open(unsigned who) { wifi.closed &= (uint8_t)~who; }

/* ---- The board, and the air ---- */

static struct {
    unsigned slices, starts, stops;
    bool on, broken, told, fails, gone;
    uint32_t us;
    const ble_radio_event_t *event;
    unsigned advertised, connected, warmed;
} air;
static s3_fiber_t *fiber;
s3_fiber_t *s3_fiber_self(void) { return fiber; }

static uint32_t air_now(void *c) { (void)c; return now * 1000; }
static void air_start(void *c, const ble_radio_event_t *e)
{
    (void)c;
    CHECK(air.on && !air.event);
    CHECK_EQ(s3_phy_owner(), S3_PHY_BLUETOOTH);
    air.event = e;
}
static bool air_cancel(void *c, bool wait)
{
    (void)c, (void)wait;
    bool was = air.event != NULL;
    air.event = NULL;
    return was;
}
static void air_lock(void *c) { (void)c; }
static void air_notify(void *c) { (void)c; air.told = true; }

void s3_ble_radio_init(const s3_ble_port_t *port) { CHECK(!port); }
int s3_ble_radio_start(s3_ble_memory_t *lent, ble_radio_t *radio, uint32_t at)
{
    static s3_ble_facts_t facts;
    (void)facts;
    CHECK(lent == &m && radio == &m.radio && at == now);
    CHECK_EQ(s3_phy_owner(), S3_PHY_BLUETOOTH);
    if (++air.slices < 5)
        return 0;
    air.slices = 0;
    ++air.starts;
    if (air.fails)
        return -1;
    air.on = true;
    *radio = (ble_radio_t){.ppm = 50, .lead = 1000, .now = air_now, .start = air_start, .cancel = air_cancel,
                           .lock = air_lock, .unlock = air_lock, .notify = air_notify};
    return 1;
}
void s3_ble_radio_stop(void)
{
    air.stops += air.on;
    air.on = air.broken = air.told = false;
    air.event = NULL;
    air.slices = 0;
}
bool s3_ble_radio_told(void) { bool t = air.told; air.told = false; return t; }
void s3_ble_radio_warm(uint32_t at) { CHECK_EQ(at, now); ++air.warmed; }
bool s3_ble_radio_broken(void) { return air.broken; }
const s3_ble_facts_t *s3_ble_radio_facts(void)
{
    static const s3_ble_facts_t facts = {.error = S3_BLE_NO_DATA, .slices = 1};
    return &facts;
}

/* Ends the event that is due. A central takes everything, and connects when
 * the test wants it to. */
static bool connects;
static struct {
    unsigned reports, keys;  /* All of them, and those with a key down. */
    uint8_t last[8];
} computer;
static void heard(const uint8_t *pdu)
{
    const uint8_t *att = pdu + 6; /* After the headers of the link layer and L2CAP. */
    if (pdu[1] != 15 || att[0] != 0x1b)
        return;
    memcpy(computer.last, att + 3, 8);
    ++computer.reports;
    computer.keys += att[3 + 2] != 0;
}
static void play(void)
{
    const ble_radio_event_t *e = air.event;
    if (!e || (int32_t)(now * 1000 - e->start) < 0)
        return;
    ble_radio_result_t r = {0};
    air.event = NULL;
    if (e->kind == BLE_RADIO_ADVERTISE) {
        ++air.advertised;
        if (connects) {
            uint8_t *p = e->rx[0];
            const uint8_t link[] = {0x78, 0x56, 0x34, 0x9a, 1, 2, 3, 1, 0, 0, 24, 0, 0, 0, 200, 0,
                                    0xff, 0xff, 0xff, 0xff, 0x1f, 9};
            p[0] = (uint8_t)(5 | 0x40 | (e->tx[0][0] & 0x40) << 1); /* both addresses are random */
            p[1] = 34;
            memcpy(p + 2, "\1\2\3\4\5\xc6", 6); /* bond 0 of bonds() */
            memcpy(p + 8, e->tx[0] + 2, 6);
            memcpy(p + 14, link, sizeof link);
            r = (ble_radio_result_t){.synced = true, .valid = true, .received = 1, .time = e->start + 700};
            connects = false;
        }
    } else {
        ++air.connected;
        for (unsigned i = 0; !air.gone && i < e->tx_count; ++i)
            heard(e->tx[i]);
        if (!air.gone)
            r = (ble_radio_result_t){.synced = true, .valid = true, .confirmed = true, .time = e->start + 20,
                                     .acked = e->tx_count};
    }
    ble_ll_done(&m.ll, &r);
}

/* ---- The loop ---- */

static unsigned runs;
static void turns(unsigned ms)
{
    while (ms--) {
        ++now;
        play();
        if (task.armed && (int32_t)(now - task.due) >= 0) {
            s3_ble_give_way();
            s3_run(&task, 1, NULL, now);
            ++runs;
        }
        s3_ble_system_arm(&task, now);
        CHECK(air.on || !air.event);
        CHECK((s3_phy_owner() == S3_PHY_BLUETOOTH) >= air.on);
    }
}

static void boot(bool on)
{
    memset(&wifi, 0, sizeof wifi);
    memset(&air, 0, sizeof air);
    memset(&links, 0, sizeof links);
    memset(&m, 0xee, sizeof m);
    s3_phy_give(S3_PHY_BLUETOOTH);
    s3_phy_give(S3_PHY_WIFI);
    connects = false;
    store.on = on;
    store.on_size = 1;
    store.full = false;
    task = (s3_task_t){.run = s3_ble_system_run};
    s3_ble_system_start(&links);
    s3_ble_changed();
}

static bool ask(link_ask_t what, bool on, unsigned device)
{
    return s3_ble_system_ask(&(link_request_t){.ask = what, .on = on, .device = (uint8_t)device});
}

/* A record with `n` devices. */
static void bonds(unsigned n)
{
    static const ble_system_t system = {.random = s3_ble_random, .load = s3_ble_load, .save = s3_ble_save};
    static const ble_controller_t none;
    static ble_host_t h;
    store.size = 0;
    store.full = false;
    CHECK(ble_init(&h, &none, &system));
    /* The host's own way to write it, through a device more and a forget. */
    for (unsigned i = 0; i <= n && i < BLE_BONDS + 1u; ++i)
        if (i < BLE_BONDS)
            h.bonds[i] = (ble_bond_t){.peer = {1, {(uint8_t)(i + 1), 2, 3, 4, 5, 0xc6}}, .flags = 3, .key_size = 16,
                                      .cccd = 0x3fd};
    if (n < BLE_BONDS) {
        h.count = (uint8_t)(n + 1);
        CHECK(ble_forget(&h, n));
    }
}

/* The link is there; now it is encrypted with the key of bond 0. */
static void encrypted(void)
{
    m.host.link.online = m.host.link.encrypted = m.host.link.authenticated = true;
    m.host.link.bond = 0;
    m.host.link.cccd = m.host.bonds[0].cccd;
    m.host.link.online_at = now;
    s3_ble_open(0);
    turns(2);
}

static bool state(void)
{
    os_hid_t h;
    s3_ble_use_state(&h);
    return h.online;
}

static void online(void)
{
    CHECK(s3_ble_use(true));
    turns(200);
    CHECK(air.on && air.advertised && !state());
    connects = true;
    turns(200);
    CHECK(!air.event || air.event->kind == BLE_RADIO_CONNECTION);
    encrypted();
    CHECK(state() && links.bluetooth.connected == 0 && s3_ble_awake());
}

/* ---- The tests ---- */

static void test_off(void)
{
    store.size = 0;
    boot(false);
    unsigned saves = store.saves, loads = store.loads;
    runs = 0;
    turns(5000);
    CHECK(runs <= 1 && !task.armed && !air.starts);
    CHECK(!links.bluetooth.on && m.host.count == 0xee); /* not even its memory */
    CHECK(!s3_ble_use(true) && !s3_ble_awake());
    CHECK(ask(LINK_PAIR, false, 0));
    CHECK(links.bluetooth.failed && links.bluetooth.reason == LINK_NOT_ALLOWED && !links.bluetooth.pairing);
    CHECK(store.saves == saves && store.loads == loads);
    CHECK(!ask(LINK_SCAN, false, 0) && !ask(LINK_WIFI, true, 0));

    /* On: the memory and the bonds, and still no radio. */
    CHECK(ask(LINK_BLUETOOTH, true, 0));
    CHECK(links.bluetooth.on && store.on == 1 && store.size);
    runs = 0;
    turns(5000);
    CHECK(runs <= 2 && !task.armed && !air.starts && s3_phy_owner() == S3_PHY_FREE);
    CHECK(ask(LINK_BLUETOOTH, false, 0));
    CHECK(!links.bluetooth.on && store.on == 0);
    for (size_t i = 0; i < sizeof m; ++i)
        if (((uint8_t *)&m)[i]) {
            CHECK(!"the memory still holds something");
            break;
        }
}

static void test_rows(void)
{
    bonds(3);
    boot(true);
    CHECK(links.bluetooth.on && links.bluetooth.count == 3 && links.bluetooth.connected == -1);
    CHECK(ask(LINK_FORGET_DEVICE, false, 1));
    CHECK(links.bluetooth.count == 2 && !air.starts);
    CHECK_EQ(m.host.bonds[1].peer.address[0], 3);
    boot(true); /* and it is gone for good */
    CHECK_EQ(links.bluetooth.count, 2);

    bonds(BLE_BONDS - 1);
    boot(true);
    m.host.count = BLE_BONDS;
    CHECK(ask(LINK_PAIR, false, 0));
    CHECK(links.bluetooth.failed && links.bluetooth.reason == LINK_FULL && !links.bluetooth.pairing);
    turns(100);
    CHECK(!air.starts);
}

/* The pairing window: open at once for the page, then the radio. */
static void test_pairing(void)
{
    store.size = 0;
    boot(true);
    CHECK(ask(LINK_PAIR, false, 0));
    CHECK(links.bluetooth.pairing && !links.bluetooth.failed && links.bluetooth.code == -1);
    turns(100);
    CHECK(air.on && m.host.pairing && air.advertised);
    CHECK(!s3_ble_awake()); /* nothing to read off the screen yet */
    connects = true;
    turns(100);
    CHECK(s3_ble_awake());
    m.host.code = 482913;
    s3_ble_open(0);
    turns(2);
    CHECK(s3_ble_changed() && links.bluetooth.code == 482913);
    /* The end of it with a device. */
    m.host.pairing = false;
    m.host.code = -1;
    m.host.count = 1;
    encrypted();
    CHECK(!links.bluetooth.pairing && !links.bluetooth.failed && links.bluetooth.count == 1);
    CHECK_EQ(links.bluetooth.connected, 0);
    CHECK(!s3_ble_awake()); /* nobody types */

    boot(true);
    ask(LINK_PAIR, false, 0);
    turns(100);
    ask(LINK_PAIR_STOP, false, 0);
    CHECK(!links.bluetooth.pairing && !m.host.pairing);
    turns(S3_BLE_LINGER + S3_BLE_GOODBYE);
    CHECK(!air.on && s3_phy_owner() == S3_PHY_FREE && !task.armed);
}

static void test_keyboard(void)
{
    static const uint8_t a[8] = {0, 0, 4}, up[8];
    bonds(1);
    boot(true);
    s3_ble_battery(-1);
    s3_ble_battery(57);
    CHECK(!s3_ble_use_send(1, a, 8));
    online();
    CHECK_EQ(m.host.battery, 57);
    s3_ble_battery(-1); /* a reading that failed changes nothing */
    s3_ble_battery(56);
    CHECK_EQ(m.host.battery, 56);
    CHECK(s3_ble_use_send(1, a, 8) && s3_ble_use_send(1, up, 8));
    CHECK(!s3_ble_use_send(1, a, 7));
    turns(100);
    CHECK_EQ(m.host.queued, 0); /* the central has them */
    /* The app closes: the last release still goes out, then the radio lingers. */
    s3_ble_use(false);
    CHECK(!state() && !s3_ble_awake() && !s3_ble_use_send(1, a, 8));
    turns(S3_BLE_LINGER - 100);
    CHECK(air.on);
    s3_ble_use(true); /* back in time: the same connection */
    turns(S3_BLE_LINGER);
    CHECK(air.on && state() && air.starts == 1);
    /* For good: a friendly end, and quicker than its limit. */
    s3_ble_use(false);
    turns(S3_BLE_LINGER + 5);
    CHECK(air.on && !m.host.on);
    turns(S3_BLE_GOODBYE - 50);
    CHECK(!air.on && air.stops == 1 && s3_phy_owner() == S3_PHY_FREE);
    /* The device is still known, and the next time it finds us again. */
    CHECK_EQ(links.bluetooth.count, 1);
    online();
    CHECK_EQ(air.starts, 2);
    /* A connection that breaks away: the radio waits for the device again. */
    air.gone = true;
    turns(2500);
    air.gone = false;
    unsigned before = air.advertised;
    turns(300);
    CHECK(air.on && !state() && air.advertised > before);
    connects = true;
    turns(200);
    encrypted();
    CHECK(state() && air.starts == 2);
}

/* The lock comes in the middle of a text: what waits is taken back, the key
 * comes up, and nothing else in the queue is lost. usb/hid.c calls these four. */
static void test_dropped(void)
{
    static const uint8_t a[8] = {0, 0, 4}, up[8];
    bonds(1);
    boot(true);
    online();
    turns(200);
    memset(&computer, 0, sizeof computer);
    unsigned sent = 0;
    while (sent < 200 && s3_ble_use_send(1, a, 8))
        ++sent;
    CHECK(sent > 30 && sent < 200 && m.host.queued > 600);
    s3_ble_battery(40);
    s3_ble_use_drop();
    CHECK_EQ(m.host.queued, 8); /* The battery's. */
    CHECK(s3_ble_use_send(1, up, 8) && s3_ble_use_send(2, up, 4));
    s3_ble_use(false);
    for (int i = 0; i < 500; ++i) {
        s3_ble_use_drop();
        s3_ble_use(false);
        turns(1);
    }
    CHECK(computer.keys <= BLE_LL_DATA && computer.reports == computer.keys + 1); /* The radio had those. */
    CHECK(!computer.last[2] && !m.host.queued && air.on);

    /* A report of which a part is out goes out whole. */
    CHECK(s3_ble_use(true));
    turns(5);
    while (s3_ble_use_send(1, a, 8))
        ;
    m.host.sent = 5;
    s3_ble_use_drop();
    CHECK_EQ(m.host.queued, 15);
    m.host.sent = 0;
    s3_ble_use_drop();
    CHECK_EQ(m.host.queued, 0);
    s3_ble_use(false);
}

static void test_dark(void)
{
    bonds(1);
    boot(true);
    s3_ble_use(true);
    turns(100);
    CHECK(air.on);
    s3_ble_dark(true); /* waiting in the dark: no */
    turns(3);
    CHECK(!air.on && s3_phy_owner() == S3_PHY_FREE);
    runs = 0;
    turns(5000);
    CHECK(runs <= 1 && !air.on);
    s3_ble_dark(false);
    turns(20);
    CHECK(air.on);
    /* A pairing window does not survive it. */
    ask(LINK_PAIR, false, 0);
    s3_ble_dark(true);
    turns(3);
    CHECK(!air.on && !links.bluetooth.pairing);
    s3_ble_dark(false);
    online();
    s3_ble_dark(true); /* typing goes on */
    turns(1000);
    CHECK(air.on && state());
    s3_ble_use(false); /* and what only lingers ends */
    turns(S3_BLE_GOODBYE);
    CHECK(!air.on);
}

static void test_one_radio(void)
{
    bonds(1);
    boot(true);
    wifi.allowed = wifi.on = true;
    CHECK(s3_phy_take(S3_PHY_WIFI));
    /* In use, in each of its three ways: it stays, and the owner hears it once. */
    for (unsigned way = 0; way < 3; ++way) {
        wifi.holds = way == 0;
        wifi.searching = way == 1;
        wifi.state = way == 2 ? LINK_CONNECTING : LINK_ONLINE;
        CHECK(s3_ble_use(true));
        turns(10);
        CHECK_EQ(s3_ble_says(), S3_BLE_SAYS_WIFI);
        s3_ble_read();
        turns(5 * S3_BLE_AGAIN);
        CHECK(!s3_ble_says() && !air.starts && !wifi.stopped);
        CHECK_EQ(s3_phy_owner(), S3_PHY_WIFI);
        s3_ble_use(false);
    }
    /* It lets go but lingers: the app gets the radio by itself. */
    s3_ble_use(true);
    turns(10);
    CHECK(s3_ble_says() == S3_BLE_SAYS_WIFI);
    wifi.state = LINK_ONLINE;
    turns(S3_BLE_AGAIN + 20);
    CHECK(air.on && wifi.stopped == 1 && !wifi.closed && !s3_ble_says());

    /* Advertising gives way, and says so. */
    wifi.holds = 1;
    s3_ble_give_way();
    CHECK(!air.on && s3_phy_owner() == S3_PHY_FREE);
    CHECK_EQ(s3_ble_says(), S3_BLE_SAYS_GAVE_WAY);
    s3_ble_read();
    turns(3 * S3_BLE_AGAIN);
    CHECK(!air.on && !s3_ble_says());
    wifi.holds = 0;
    turns(S3_BLE_AGAIN + 20);
    CHECK(air.on);
    /* The same for the window, which then closes. */
    ask(LINK_PAIR, false, 0);
    wifi.holds = 1;
    s3_ble_give_way();
    CHECK(!links.bluetooth.pairing && s3_ble_says() == S3_BLE_SAYS_GAVE_WAY);
    wifi.holds = 0;
    turns(S3_BLE_AGAIN + 20);

    /* A connection in use stays. */
    online();
    wifi.holds = 1;
    s3_ble_give_way();
    turns(1000);
    CHECK(air.on && state() && !s3_ble_says());
    /* One that nobody uses any more does not, and nobody is told. */
    s3_ble_use(false);
    turns(2);
    s3_ble_give_way();
    CHECK(!air.on && s3_phy_owner() == S3_PHY_FREE && !s3_ble_says());

    /* Wi-Fi switched off wants nothing, whoever holds it. */
    wifi.allowed = false;
    s3_ble_use(true);
    turns(50);
    CHECK(air.on);
}

static void test_broken(void)
{
    char line[S3_BLE_LOG];
    bonds(1);
    boot(true);
    air.fails = true;
    CHECK(!s3_ble_line(line));
    CHECK(s3_ble_use(true));
    turns(5000);
    CHECK(air.starts == 1 && s3_phy_owner() == S3_PHY_FREE && !task.armed);
    CHECK(s3_ble_says() == S3_BLE_SAYS_NOT_STARTED && s3_ble_line(line) && !s3_ble_line(line));
    CHECK(!strncmp(line, "@bluetooth error 1 ", 19));
    s3_ble_use(false);
    CHECK(!s3_ble_says());
    ask(LINK_PAIR, false, 0); /* asked again, tried again */
    CHECK(links.bluetooth.pairing);
    turns(20);
    CHECK(air.starts == 2 && !links.bluetooth.pairing && s3_ble_says() == S3_BLE_SAYS_NOT_STARTED);

    /* A core that breaks is started again, but not for ever. */
    boot(true);
    s3_ble_use(true);
    turns(50);
    CHECK(air.warmed);
    for (unsigned i = 0; i < S3_BLE_BREAKS; ++i) {
        air.broken = true;
        turns(50);
        CHECK(air.on && air.starts == i + 2);
    }
    air.broken = true;
    turns(50);
    CHECK(!air.on && s3_ble_says() == S3_BLE_SAYS_NOT_STARTED);

    /* The store is full: said once, and the switch counts until the restart. */
    boot(false);
    store.full = true;
    ask(LINK_BLUETOOTH, true, 0);
    CHECK(links.bluetooth.on && s3_ble_says() == S3_BLE_SAYS_UNSAVED);
    boot(true);
    ask(LINK_PAIR, false, 0);
    turns(50);
    s3_ble_read();
    m.host.failure = BLE_FAILED_STORE;
    s3_ble_open(0);
    turns(2);
    CHECK_EQ(s3_ble_says(), S3_BLE_SAYS_UNSAVED);
    s3_ble_read();
    s3_ble_open(0);
    turns(2);
    CHECK(!s3_ble_says());
}

/* The arena takes the memory from every state, at once. */
static void test_arena(void)
{
    for (unsigned at = 0; at < 12; ++at) {
        bonds(1);
        boot(true);
        s3_ble_use(true);
        turns(at);
        s3_ble_use(false);
        CHECK(s3_ble_close(S3_BLE_FOR_ARENA));
        CHECK(!air.on && s3_phy_owner() == S3_PHY_FREE);
        memset(&m, 0x5a, sizeof m); /* it is the app's now */
        CHECK(!s3_ble_use(true));
        turns(2000);
        s3_ble_close(S3_BLE_FOR_SLEEP);
        s3_ble_open(S3_BLE_FOR_ARENA);
        turns(10);
        for (size_t i = 0; i < sizeof m; ++i)
            if (((uint8_t *)&m)[i] != 0x5a) {
                CHECK(!"written while it was lent");
                break;
            }
        s3_ble_open(S3_BLE_FOR_SLEEP);
        turns(2);
        CHECK_EQ(links.bluetooth.count, 1);
    }
    /* From a fiber it takes a turn. */
    s3_ble_use(true);
    turns(50);
    fiber = &(s3_fiber_t){0};
    CHECK(!s3_ble_close(S3_BLE_FOR_ARENA) && air.on);
    fiber = NULL;
    turns(2);
    CHECK(!air.on);
    fiber = &(s3_fiber_t){0};
    CHECK(s3_ble_close(S3_BLE_FOR_ARENA));
    fiber = NULL;
}

int main(void)
{
    test_off();
    test_rows();
    test_pairing();
    test_keyboard();
    test_dropped();
    test_dark();
    test_one_radio();
    test_broken();
    test_arena();
    TEST_END();
}
