/* Bluetooth's task (ble/system.c) on the closed controller: the real host,
 * vendor/ble_radio.c, the watch, the adapter and the rings, from the requests of
 * Settings to reports on an encrypted link. CPU1 is vendor_ble_chip.h. Wi-Fi and
 * the store are stand-ins. The pairing itself runs in test_ble.py, and on the
 * real library in the lab's CPU model. */
#include "vendor_ble_chip.h"
#include "../ble/native.h"
#include "../ble/system.h"
#include "../clock.h"
#include "../fiber.h"
#include "../radio/owner.h"
#include "../store.h"
#include "../vendor/across.h"
#include "../vendor/ble_radio.h"
#include "../vendor/log.h"
#include "../wifi/system.h"

s3_ble_memory_t s3_ble_model_memory;
#define task_memory s3_ble_model_memory
static link_t links;
static s3_task_t task;

/* ---- The store ---- */

static struct {
    uint8_t on, record[BLE_RECORD];
    size_t size;
    unsigned saves;
} store;

size_t s3_app_load(const char *id, const char *name, void *data, size_t capacity)
{
    CHECK(!strcmp(id, S3_SYSTEM_ID) && !strcmp(name, S3_BLE_SWITCH) && capacity == 1);
    memcpy(data, &store.on, 1);
    return 1;
}
bool s3_app_save(const char *id, const char *name, const void *data, size_t size)
{
    CHECK(!strcmp(id, S3_SYSTEM_ID) && !strcmp(name, S3_BLE_SWITCH) && size == 1);
    memcpy(&store.on, data, 1);
    return true;
}
size_t s3_ble_load(void *context, uint8_t *data, size_t capacity)
{
    (void)context;
    CHECK(store.size <= capacity);
    memcpy(data, store.record, store.size);
    return store.size;
}
bool s3_ble_save(void *context, const uint8_t *data, size_t size)
{
    (void)context;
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

/* ---- Wi-Fi, whose memory the controller gets ---- */

static uint8_t memory[40000] __attribute__((aligned(16)));
static struct {
    bool allowed, searching;
    uint8_t closed;
    unsigned holds, asked;
    uint32_t parts;                     /* when it has said goodbye, 0 while it runs */
} wifi;

bool s3_wifi_allowed(void) { return wifi.allowed; }
unsigned s3_wifi_holds(void) { return wifi.holds; }
bool s3_wifi_searching(void) { return wifi.searching; }
uint8_t s3_wifi_state(void) { return LINK_ONLINE; }
bool s3_wifi_close(unsigned who)
{
    wifi.closed |= (uint8_t)who;
    ++wifi.asked;
    if (s3_phy_owner() == S3_PHY_WIFI && !wifi.parts)
        wifi.parts = now + 200;
    return s3_phy_owner() != S3_PHY_WIFI;
}
void s3_wifi_open(unsigned who) { wifi.closed &= (uint8_t)~who; }
uint8_t *s3_wifi_driver_memory(size_t *size)
{
    *size = sizeof memory;
    return s3_phy_owner() == S3_PHY_BLUETOOTH ? memory : NULL;
}

/* ---- The rest of the driver ---- */

uint32_t vp_unheard;
vx_facts_t vx_facts;
void (*s3_library_rest)(void);
static uint32_t cycles = 0xffff0000;
uint32_t vk_port_cycles(void) { return cycles += 100; }
static s3_fiber_t *fiber;
s3_fiber_t *s3_fiber_self(void) { return fiber; }

/* ---- The loop ---- */

static unsigned runs;
static bool holds(const uint8_t *p, size_t n, uint8_t what)
{
    for (size_t i = 0; i < n; ++i)
        if (p[i] != what)
            return false;
    return true;
}

static void turns(unsigned ms)
{
    while (ms--) {
        ++now;
        other_cpu();
        if (m.up && m.outstanding)
            model_completed(&m, m.outstanding);
        if (wifi.parts && now == wifi.parts) {
            wifi.parts = 0;
            s3_phy_give(S3_PHY_WIFI);
        }
        if (task.armed && (int32_t)(now - task.due) >= 0) {
            s3_ble_give_way();
            s3_run(&task, 1, NULL, now);
            ++runs;
        }
        s3_ble_system_arm(&task, now);
        /* The modem has power only while the radio is ours, and it goes back
         * without a trace of us. */
        CHECK(s3_phy_owner() == S3_PHY_BLUETOOTH || (chip.in_reset && !chip.supplied));
        CHECK(!m.wrongs);
    }
}

static void forget_log(void)
{
    char line[VL_LINE];
    while (vl_next(line)) {}
}

static void boot(bool on)
{
    s3_ble_close(S3_BLE_FOR_ARENA);     /* off, wherever the last test left it */
    CHECK(chip.in_reset && holds(memory, sizeof memory, 0));
    memset(&wifi, 0, sizeof wifi);
    memset(&links, 0, sizeof links);
    s3_phy_give(S3_PHY_WIFI);
    hangs = NOWHERE;
    starts = STARTS;
    store.on = on;
    task = (s3_task_t){.run = s3_ble_system_run};
    s3_ble_system_start(&links);
    s3_ble_changed();
    forget_log();
}

static void ask(link_ask_t what, bool on)
{
    CHECK(s3_ble_system_ask(&(link_request_t){.ask = what, .on = on}));
}

/* The next line of the log has these words and numbers, whatever its time. */
static void says(const char *want)
{
    char line[VL_LINE];
    if (!vl_next(line)) {
        printf("no line, want %s\n", want), ++test_failures;
        return;
    }
    const char *text = strncmp(line, "@ble ", 5) ? line : strchr(line + 5, ' ') + 1;
    if (strncmp(text, want, strlen(want)))
        printf("line %s   want %s\n", line, want), ++test_failures;
}
static void rest(void)                  /* the five lines of a report */
{
    says("packets in");
    says("heap free");
    says("stack least");
    says("flash holds");
    says("bus wait");
}
static void silent(void)
{
    char line[VL_LINE];
    if (vl_next(line))
        printf("more: %s", line), ++test_failures;
}

/* A record with one device whose key is LTK. */
static const uint8_t LTK[16] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 2, 3, 4, 5, 6, 7, 8};
static const uint8_t PEER[6] = {1, 2, 3, 4, 5, 0xc6};
static void one_device(void)
{
    static const ble_system_t system = {.random = s3_ble_random, .load = s3_ble_load, .save = s3_ble_save};
    static const ble_controller_t none;
    static ble_host_t h;
    store.size = 0;
    CHECK(ble_init(&h, &none, &system));
    h.count = 2;                        /* the host's own way to write it */
    h.bonds[0] = (ble_bond_t){.peer = {1, {1, 2, 3, 4, 5, 0xc6}}, .flags = 3, .key_size = 16, .cccd = 0x3fd};
    memcpy(h.bonds[0].ltk, LTK, 16);
    CHECK(ble_forget(&h, 1));
}

/* What a change of the flash waits before its next sector, in ms. */
static unsigned rests(void)
{
    uint32_t from = cycles;
    s3_library_rest();
    return (cycles - from) / 1000 / s3_ticks_us;
}

static bool online(void)
{
    os_hid_t h;
    s3_ble_use_state(&h);
    return h.online;
}

/* The device comes back: a link, its key, encryption. */
static void comes_back(void)
{
    CHECK(m.advertising);
    model_connect(&m, PEER, 200);
    turns(30);
    CHECK(links.bluetooth.connected == -1 && !online());
    model_ask_key(&m, (const uint8_t[8]){0}, 0);
    turns(30);
    CHECK(m.key_given && !memcmp(m.key, LTK, 16));
    model_encrypted(&m, 0);
    turns(30);
    CHECK(online() && links.bluetooth.connected == 0 && s3_ble_awake());
}

/* ---- The tests ---- */

static void test_from_settings(void)
{
    static const uint8_t a[8] = {0, 0, 4}, up[8];
    one_device();
    boot(false);
    turns(100);
    CHECK(!s3_ble_use(true) && !chip.begun);
    ask(LINK_BLUETOOTH, true);
    CHECK(links.bluetooth.on && store.on && links.bluetooth.count == 1);
    turns(100);
    CHECK(!chip.begun && s3_phy_owner() == S3_PHY_FREE);        /* the radio waits for a use */

    ask(LINK_PAIR, false);              /* Settings: Pair */
    turns(TAKES + 60);
    CHECK(chip.begun == 1 && links.bluetooth.pairing);
    CHECK(m.advertising && m.data[3] == 0x06);      /* discoverable, Vol 3 Part C 13.1.1 */
    CHECK_EQ(chip.heap + 2 * VB_RING + ((sizeof(vh_t) + 15) & ~(size_t)15), sizeof memory);
    says("starts count 1");
    says("runs after");
    says("power quarters 24 allowed 24");
    says("advertises window 1 bonds 1");
    silent();
    ask(LINK_PAIR_STOP, false);
    CHECK(s3_ble_use(true));            /* the Keyboard app */
    turns(30);
    CHECK(m.advertising && m.data[3] == 0x04);      /* only for who knows us */
    says("advertises window 0 bonds 1");

    CHECK_EQ(rests(), 0);
    comes_back();
    CHECK_EQ(rests(), 35);              /* one event at an interval of 30 ms */
    task_memory.host.link.interval = 3200;
    CHECK_EQ(rests(), S3_BLE_REST_MOST);
    task_memory.host.link.interval = 24;
    CHECK(chip.begun == 1);
    unsigned before = m.sent_size;
    CHECK(s3_ble_use_send(1, a, 8) && s3_ble_use_send(1, up, 8));
    turns(20);
    /* An attribute notification each, Vol 3 Part F 3.4.7.1, in an L2CAP frame. */
    CHECK_EQ(m.sent_size - before, 2 * (4 + 3 + 8));
    CHECK(!memcmp(m.sent + before, "\x0b\0\4\0\x1b", 5) && !memcmp(m.sent + before + 7, a, 8));
    CHECK(!memcmp(m.sent + before + 22, up, 8));
    says("linked count 1 known 1");
    says("timing every 24 skips 0 limit 200");
    says("secured size 16 new 0");
    silent();
    turns(60000);
    CHECK(online());
    rest();                             /* once a minute */
    model_disconnect(&m, 0x13);
    turns(30);
    CHECK(!online() && m.advertising && !rests());
    says("ended reason 13 seconds 60");
    rest();
    says("advertises window 0 bonds 1");
    silent();

    /* The app closes, and after a while the radio stops in order. */
    s3_ble_use(false);
    turns(S3_BLE_LINGER + 100);
    CHECK(chip.in_reset && s3_phy_owner() == S3_PHY_FREE && !task.armed);
    CHECK(vw_facts.reason == VW_FINE && !vw_facts.cuts && chip.closing && vb_facts.step == VB_DONE);
    CHECK(holds(memory, sizeof memory, 0) && !chip.spoilt && !rests());
    says("stops state 2");
    says("off after");
    rest();
    silent();
}

/* CPU1 has no way to wake CPU0, so it is asked: rarely, and at once on a pass
 * of the loop that finds something. */
static void test_turns(void)
{
    one_device();
    boot(true);
    s3_ble_use(true);
    runs = 0;
    turns(TAKES);
    CHECK(runs <= TAKES / S3_BLE_LOOK + 3);
    turns(60);
    CHECK(m.advertising);
    comes_back();
    runs = 0;
    turns(1000);
    CHECK(runs <= 1000 / S3_BLE_LOOK + 3);
    model_disconnect(&m, 0x08);
    turns(2);
    CHECK(!online());
}

/* Lock while Sushi types, also just after it switched from Bluetooth to USB.
 * The controller offers many buffers, or enough to end with a key down.
 * It has not sent any yet. */
static void test_lock(void)
{
    static const uint8_t a[8] = {0, 0, 4}, up[8];
    for (int left = 0; left < 2; ++left) {
        one_device();
        boot(true);
        CHECK(s3_ble_use(true));
        turns(TAKES / 2);
        CHECK(!chip.in_reset);
        m.acl_size = 27;
        m.acl_count = left ? 7 : 32;
        turns(TAKES + 60);
        comes_back();
        unsigned before = m.sent_size;
        for (int i = 0; i < 20; ++i)
            CHECK(s3_ble_use_send(1, a, 8) && s3_ble_use_send(1, up, 8));
        if (!left)
            s3_ble_use_drop();
        CHECK(s3_ble_use_send(1, up, 8) && s3_ble_use_send(2, up, 4));
        s3_ble_use(false);
        for (int i = 0; i < 100; ++i) {
            s3_ble_use_drop();
            turns(1);
        }
        unsigned keys = 0;
        bool down = false;
        for (unsigned at = before; at + 7 <= m.sent_size; at += 4 + m.sent[at]) {
            if (m.sent[at] == 11 && at + 15 <= m.sent_size) {
                down = m.sent[at + 9] != 0;
                keys += down;
            }
        }
        CHECK_EQ(keys, 4);
        CHECK(!down && !task_memory.host.queued);
    }
}

static void test_one_radio(void)
{
    one_device();
    boot(true);
    wifi.allowed = true;
    wifi.holds = 1;
    CHECK(s3_phy_take(S3_PHY_WIFI));
    unsigned begun = chip.begun;
    s3_ble_use(true);
    turns(3 * S3_BLE_AGAIN);
    CHECK(chip.begun == begun && !wifi.asked);
    CHECK_EQ(s3_ble_says(), S3_BLE_SAYS_WIFI);
    s3_ble_read();
    wifi.holds = 0;                     /* it only lingers now, and takes 200 ms to say goodbye */
    unsigned most = S3_BLE_AGAIN + 200 + 3 * S3_BLE_LOOK, took = 0;
    for (; took < most && s3_phy_owner() != S3_PHY_BLUETOOTH; ++took) {
        turns(1);
        CHECK(!s3_ble_says());          /* nobody is told that it is in use */
    }
    CHECK(took < most && !wifi.closed);
    turns(TAKES + 60);
    CHECK(m.advertising);

    /* An app wants the network while we only wait for a device. */
    wifi.holds = 1;
    s3_ble_give_way();
    CHECK(s3_phy_owner() == S3_PHY_FREE && chip.in_reset && holds(memory, sizeof memory, 0));
    CHECK_EQ(s3_ble_says(), S3_BLE_SAYS_GAVE_WAY);
    s3_ble_read();
    wifi.holds = 0;
    turns(S3_BLE_AGAIN + TAKES + 60);
    comes_back();
    wifi.holds = 1;                     /* but a link in use stays */
    s3_ble_give_way();
    turns(100);
    CHECK(online() && !s3_ble_says());

    /* Wanted again while it says goodbye: it keeps the radio. */
    boot(true);
    wifi.allowed = true;
    CHECK(s3_phy_take(S3_PHY_WIFI));
    s3_ble_use(true);
    turns(20);
    CHECK(wifi.asked && !s3_ble_says());
    wifi.searching = true;
    wifi.parts = 0;
    turns(50);
    CHECK(s3_phy_owner() == S3_PHY_WIFI && s3_ble_says() == S3_BLE_SAYS_WIFI);
}

/* A game takes the memory in any state, at once. */
static void test_arena(void)
{
    for (unsigned at = 0; at < 2 * TAKES + 20; ++at) {
        one_device();
        boot(true);
        s3_ble_use(true);
        turns(at);
        if (at == 2 * TAKES + 19)
            comes_back();
        CHECK(s3_ble_close(S3_BLE_FOR_ARENA));
        CHECK(chip.in_reset && !chip.supplied && s3_phy_owner() == S3_PHY_FREE);
        CHECK(holds(memory, sizeof memory, 0) && holds((uint8_t *)&task_memory, sizeof task_memory, 0));
        memset(memory, 0x5a, sizeof memory);
        turns(2000);
        CHECK(holds(memory, sizeof memory, 0x5a));
        memset(memory, 0, sizeof memory);
        s3_ble_open(S3_BLE_FOR_ARENA);
    }
    memset(memory, 0x5a, sizeof memory);    /* whatever the game left */
    turns(TAKES + 60);
    CHECK(m.advertising);               /* and back by itself */
    CHECK(s3_ble_close(S3_BLE_FOR_ARENA) && holds(memory, sizeof memory, 0));
    s3_ble_open(S3_BLE_FOR_ARENA);
}

static void test_broken(void)
{
    one_device();
    boot(true);
    starts = REFUSES;
    unsigned begun = chip.begun;
    s3_ble_use(true);
    turns(5000);
    CHECK(chip.begun == begun + 1 && s3_ble_says() == S3_BLE_SAYS_NOT_STARTED && !task.armed);
    CHECK(s3_phy_owner() == S3_PHY_FREE && holds(memory, sizeof memory, 0));
    says("starts");
    says("cut why 3 during 1 step 4");
    says("error code fffffff9 cuts");
    rest();
    silent();
    s3_ble_use(false);

    boot(true);                         /* started again, but not for ever */
    s3_ble_use(true);
    for (unsigned i = 0; i <= S3_BLE_BREAKS; ++i) {
        turns(TAKES + 60);
        CHECK(m.advertising && !s3_ble_says());
        forget_log();
        vp_fault.kind = VP_EXCEPTION;
        vp_fault.pc = i ? 0x42012345 : 0x6b657921;
        turns(S3_BLE_LOOK);
        says("cut why 2 during 2 step 6");
        says("error code 0");
        says(i ? "fault kind 1 cause 0 pc 42012345" : "fault kind 1 cause 0 pc 0\n");  /* no address, but four letters */
        says("place");
        rest();
    }
    turns(1000);
    CHECK(s3_phy_owner() == S3_PHY_FREE && s3_ble_says() == S3_BLE_SAYS_NOT_STARTED);

    boot(true);                         /* no answer: the adapter gives up */
    s3_ble_use(true);
    turns(TAKES + 60);
    forget_log();
    hangs = RUNNING;
    s3_ble_use(false);
    ask(LINK_PAIR, false);
    turns(VH_ANSWER_MS + 50);
    says("advertises window 1");
    says("cut why 4 during 2 step 6");
    says("error");
    says("hci why 1 code 200a status 0");
    rest();

    boot(true);                         /* and a stop that hangs is cut short */
    s3_ble_use(true);
    turns(TAKES + 60);
    comes_back();
    s3_ble_use(false);
    hangs = AT_STOP;
    turns(S3_BLE_LINGER + 20);
    CHECK(m.ending);
    model_disconnect(&m, 0);
    turns(S3_BLE_GOODBYE + 20);
    CHECK(chip.in_reset && s3_phy_owner() == S3_PHY_FREE && !task.armed);
}

int main(void)
{
    test_from_settings();
    test_turns();
    test_lock();
    test_one_radio();
    test_arena();
    test_broken();
    TEST_END();
}
