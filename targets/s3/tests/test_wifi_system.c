/* wifi/system.c with the real manager, driver and PHY code, against the
 * register models of test_wifi_radio.c. The network under the services and
 * the store are stand-ins, for nothing connects here: the build only
 * listens. test_wifi_manager.py has the connected states.
 *
 * Built three times: with the rows for Wi-Fi shown, with the rows hidden, where
 * nothing may start the radio or change the store, and as the product that may
 * send. That one has the empty transmit data, so all here holds for it as well,
 * and once made-up data.
 *
 * Every way to stop is tried after every turn of a start and of a search. */
#include "../wifi/system.h"
#include "../wifi/station.h"
#include "../fiber.h"
#include "../guard.h"
#include "../radio/owner.h"
#include "../store.h"
#include "../svc/net.h"
#include "../svc/svc.h"
#include "../vault.h"
int radio_tests(void);
#define s3_wifi_receive model_receive
void model_receive(const uint8_t *frame, unsigned size, int rssi, unsigned channel, bool decrypted);
#define RADIO_TESTS radio_tests
#include "test_wifi_radio.c"
#undef s3_wifi_receive

/* ---- What the manager uses of the system ------------------------------------ */

static struct {
    char name[16];
    uint8_t data[1024];
    size_t size;
} kept[4];

size_t s3_app_load(const char *id, const char *name, void *data, size_t capacity)
{
    (void)id;
    for (unsigned i = 0; i < 4; i++)
        if (!strcmp(kept[i].name, name)) {
            memcpy(data, kept[i].data, kept[i].size < capacity ? kept[i].size : capacity);
            return kept[i].size;
        }
    return 0;
}

static unsigned saves;
bool s3_app_save(const char *id, const char *name, const void *data, size_t size)
{
    saves++;
    (void)id;
    unsigned i = 0;
    while (i < 3 && kept[i].name[0] && strcmp(kept[i].name, name))
        i++;
    snprintf(kept[i].name, sizeof kept[i].name, "%s", name);
    CHECK(size <= sizeof kept[i].data);
    memcpy(kept[i].data, data, size);
    kept[i].size = size;
    return true;
}

bool svc_net_attach(ip_link_t *link, uint32_t now) { (void)link; (void)now; return false; }
void svc_net_detach(void) {}
void svc_net_sync(bool ask) { (void)ask; }
bool svc_net_syncing(void) { return false; }
bool svc_net_clock_set(void) { return false; }
bool svc_net_online(void) { return false; }
ip_link_t *svc_net_link(void) { return NULL; }
int64_t svc_utc(void) { return 0; }

static unsigned drawn;
bool vault_random(uint8_t *out, size_t size)
{
    drawn += (unsigned)size;
    while (size--)
        *out++ = (uint8_t)(drawn * 31 + size);
    return true;
}

/* ---- The loop ---------------------------------------------------------------- */

enum { MAC_LOW = 0x60007044, MAC_HIGH = 0x60007048, BUFFERED = 65536 };
static link_t links;
static s3_task_t task;
static unsigned fuse_writes;
static uint32_t low, high;

static uint32_t read_chip(void *context, uint32_t a)
{
    return a == MAC_LOW ? low : a == MAC_HIGH ? high : chip_read(context, a);
}

static void write_chip(void *context, uint32_t a, uint32_t v)
{
    fuse_writes += a >> 12 == 0x60007;
    chip_write(context, a, v);
}

static uint32_t now_ms(void)
{
    return hw.now / (MHZ * 1000);
}

static void pass(void)
{
    s3_wifi_system_arm(&task, now_ms());
    if (!s3_wait(&task, 1, now_ms()))
        s3_run(&task, 1, NULL, now_ms());
    hw.now += MHZ * 2000;
}

#if WIFI_TX_PRODUCT
s3_kept_t s3_kept;                       /* the scheduler notes its passes */
bool s3_guard_on(void) { return true; }
#endif

static s3_radio_port_t board(void)
{
    return (s3_radio_port_t){
        .context = &hw, .read = read_chip, .write = write_chip,
        .cycles = chip_cycles, .address = chip_address,
#if WIFI_TX_PRODUCT
        .data = measured,                  /* NULL: what ships */
#endif
    };
}

static void boot(void)
{
    s3_wifi_close(S3_WIFI_FOR_ARENA);      /* what the test before left on */
    fresh();
    memset(kept, 0, sizeof kept);
    memset(&links, 0, sizeof links);
    low = 0x03040506;
    high = 0xffff0002;                     /* the upper half is something else */
    fuse_writes = 0;
    task = (s3_task_t){.run = s3_wifi_system_run};
#if WIFI_TX_PRODUCT
    if (measured) {
        *slot(0x60006000u) = 0x06828040u;
        m.tsens = USUAL;
    }
#endif
    const s3_radio_port_t port = board();
    s3_wifi_system_start(&port, &links, now_ms());
    CHECK_EQ(m.writes, 0);                 /* the radio waits for somebody */
    CHECK_EQ(s3_phy_owner(), S3_PHY_FREE);
}

static bool ask(link_ask_t what, bool on)
{
    link_request_t q = {.ask = what, .on = on};
    if (what == LINK_JOIN) {
        q.name.len = 4;
        memcpy(q.name.bytes, "Home", 4);
        memcpy(q.password, "a password", 11);
    }
    bool ours = s3_wifi_system_ask(&q);
    for (unsigned i = 0; i < sizeof q.password; i++)
        CHECK_EQ(q.password[i], 0);
    return ours;
}

static bool hearing(void)
{
    return !hw.held && baseband();
}

static bool until(bool (*what)(void), unsigned passes)
{
    while (passes-- && !what())
        pass();
    return what();
}

static bool is_free(void)
{
    return s3_phy_owner() == S3_PHY_FREE;
}

static bool failed_now(void)
{
    return links.wifi.state == LINK_FAILED;
}

/* A beacon of the network "Home" from whoever is on that channel. */
static bool beacon(unsigned channel)
{
    static const uint8_t body[] = {0, 0, 0, 0, 0, 0, 0, 0, 100, 0, 1, 0, 0, 4, 'H', 'o', 'm', 'e',
                                   1, 4, 0x82, 0x84, 0x8b, 0x96};
    if (!air(channel, 0, 24 + sizeof body))
        return false;
    const wifi_mac_desc_t *d = (void *)(ram + (hw.last - DEVICE));
    uint8_t *f = ram + (d->buffer - DEVICE) + 48;
    memset(f, 0, 24);
    f[0] = 0x80;
    memset(f + 4, 0xff, 6);
    f[10] = f[16] = 2;
    memcpy(f + 24, body, sizeof body);
    return true;
}

/* Off, with the PHY free, and nothing in the air reaches the memory. A radio
 * that nobody has turned on yet is as it was found. */
static void silent(void)
{
    static uint8_t before[BUFFERED];
    CHECK(is_free());
    CHECK_EQ(fuse_writes, 0);
    if (!m.writes)
        return;
    CHECK(hw.held);
    CHECK(!baseband());
    memcpy(before, ram, BUFFERED);
    for (unsigned c = 1; c <= 13; c++)
        CHECK(!air(c, 1, 100));
    CHECK(!memcmp(before, ram, BUFFERED));
    CHECK_EQ(hw.loud, 0);
    CHECK_EQ(hw.transmit, 0);
    CHECK_EQ(hw.awake, 0);
    CHECK_EQ(m.loud_starts, 0);
}

static bool clear(void)
{
    for (unsigned i = 0; i < BUFFERED; i++)
        if (ram[i])
            return false;
    return true;
}

static void finds(void)
{
    links.wifi.near_count = 0;
    CHECK(ask(LINK_SCAN, false));
    for (unsigned i = 0; i < 2000 && !links.wifi.near_count; i++) {
        beacon(6);
        pass();
    }
    CHECK_EQ(links.wifi.near_count, 1);
    CHECK(!memcmp(links.wifi.near[0].name.bytes, "Home", 4));
}

/* ---- Tests ------------------------------------------------------------------- */

static void search(void)
{
    boot();
    CHECK(links.wifi.on);
    static const uint8_t own[6] = {0, 2, 3, 4, 5, 6};
    CHECK(!memcmp(s3_wifi_address(), own, 6));
    for (unsigned i = 0; i < 50; i++)
        pass();
    silent();
    finds();
    CHECK_EQ(s3_phy_owner(), S3_PHY_WIFI);
    CHECK_EQ(s3_wifi_radio_facts()->error, S3_RADIO_OK);
    char line[S3_WIFI_LINE];
    CHECK(!s3_wifi_line(line));            /* a clean start is not news */
    /* It goes off by itself. */
    CHECK(until(is_free, 40000));
    silent();
    CHECK(!ask(LINK_CLOCK, false));        /* not ours */
}

enum { ARENA, SLEEP, SWITCH, DARK, FIBER, WAYS };

static int closer(void *arg)
{
    *(bool *)arg = s3_wifi_close(S3_WIFI_FOR_ARENA);
    link_request_t q = {.ask = LINK_WIFI, .password = "secret"};
    CHECK(!s3_wifi_system_ask(&q));        /* not from here */
    CHECK_EQ(q.password[0], 0);
    return 0;
}

static void halt(unsigned way)
{
    static _Alignas(16) uint8_t stack[65536];
    static s3_fiber_t f;
    switch (way) {
    case ARENA:
        CHECK(s3_wifi_close(S3_WIFI_FOR_ARENA));
        break;
    case SLEEP:
        CHECK(s3_wifi_close(S3_WIFI_FOR_SLEEP));
        break;
    case SWITCH:
        CHECK(ask(LINK_WIFI, false));
        CHECK(!links.wifi.on);
        break;
    case DARK:
        s3_wifi_dark(true);
        pass();
        break;
    default: {
        bool done = true;
        s3_fiber_start(&f, stack, sizeof stack, closer, &done);
        while (s3_fiber_step(&f, now_ms()) != S3_FIBER_DONE) {}
        CHECK(!done);
        pass();
        CHECK(s3_wifi_close(S3_WIFI_FOR_ARENA));
        break;
    }
    }
}

static void resume(unsigned way)
{
    if (way == SWITCH)
        CHECK(ask(LINK_WIFI, true));
    else if (way == DARK)
        s3_wifi_dark(false);
    else
        s3_wifi_open(way == SLEEP ? S3_WIFI_FOR_SLEEP : S3_WIFI_FOR_ARENA);
}

/* `join`: somebody typed a password, and a service waits as well. */
static void stop_anywhere(unsigned way, bool join)
{
    for (unsigned after = 0; after < 1200; after += after < 40 ? 1 : 97) {
        boot();
        if (join)
            s3_wifi_hold();
        ask(join ? LINK_JOIN : LINK_SCAN, false);
        for (unsigned i = 0; i < after; i++) {
            pass();
            if (i % 7 == 0)
                beacon(1 + i % 13);
        }
        halt(way);
        silent();
        CHECK(way == DARK || clear());
        /* The memory is somebody else's now, and nobody writes to it. A
         * service that still waits does not turn the radio on. */
        if (way != DARK)
            memset(ram, 0x5a, BUFFERED);
        for (unsigned i = 0; i < 30; i++)
            pass();
        silent();
        for (unsigned i = 0; way != DARK && i < BUFFERED; i++)
            CHECK_EQ(ram[i], 0x5a);
        if (join)
            s3_wifi_release();
        if (after % 5)
            continue;
        resume(way);
        finds();
        CHECK(s3_wifi_close(S3_WIFI_FOR_ARENA));
        silent();
    }
}

static bool calibrated(void)
{
    /* The MAC receives, which is the last step. A fresh board may do so, too. */
    return s3_wifi_radio_facts()->slices > 3 && hearing() && hw.regs[0x084 / 4] >> 31;
}

/* The same through a start that has to begin again from no power. The first
 * sweep of stop_anywhere must have covered a whole clean start as well. */
static void stop_second_attempt(void)
{
    static const uint32_t OFF = 1u << 17;  /* the modem's power, 0x60008090 */
    unsigned clean = 0, weak, dead = 0, again = 0;
    boot();
    ask(LINK_SCAN, false);
    for (; !calibrated() && clean < 200; clean++)
        pass();
    CHECK(clean > 5 && clean < 40);
    for (unsigned after = 0; after < 200; after++) {
        boot();
        m.bad_searches = 3;
        ask(LINK_SCAN, false);
        bool was = false, off = false;
        for (weak = 0; weak < after && !calibrated(); weak++) {
            pass();
            off = peek(0x60008090u) & OFF;
            was |= off;
        }
        if (calibrated())
            break;
        dead += off;
        again += was && !off;
        halt(after % 2 ? SWITCH : ARENA);
        silent();
        CHECK(clear());
        for (unsigned i = 0; i < 20; i++)
            pass();
        silent();
        m.bad_searches = 0;
        resume(after % 2 ? SWITCH : ARENA);
        finds();
    }
    printf("a clean start takes %u passes, a second attempt %u, %u of them without power and %u after it\n",
           clean, weak, dead, again);
    CHECK(weak > clean);
    CHECK(dead > 0);                       /* stopped without power, */
    CHECK(again > 3);                      /* and in the second attempt */
    CHECK_EQ(s3_wifi_radio_facts()->restarts, 1);
}

static void closers(void)
{
    boot();
    CHECK(s3_wifi_close(S3_WIFI_FOR_ARENA));
    CHECK(s3_wifi_close(S3_WIFI_FOR_SLEEP));
    CHECK(clear());
    s3_wifi_open(S3_WIFI_FOR_ARENA);
    ask(LINK_SCAN, false);
    for (unsigned i = 0; i < 50; i++)
        pass();
    silent();                              /* one of them still needs it off */
    CHECK_EQ(s3_wifi_reason(), LINK_NO_MEMORY);
    s3_wifi_open(S3_WIFI_FOR_SLEEP);
    finds();
}

/* In the dark a service that holds the radio keeps it, and the end of the
 * last hold turns it off without the usual half minute. */
static void dark(void)
{
    boot();
    s3_wifi_hold();
    ask(LINK_SCAN, false);
    CHECK(until(hearing, 200));
    s3_wifi_dark(true);
    for (unsigned i = 0; i < 100; i++)
        pass();
    CHECK(hearing());
    s3_wifi_release();
    pass();
    pass();
    silent();
    /* A service that starts in the dark gets the radio. */
    s3_wifi_dark(false);
    s3_wifi_dark(true);
    ask(LINK_JOIN, false);                 /* joining is allowed to end */
    CHECK(until(hearing, 200));
    CHECK(until(failed_now, 60000));
    pass();
    pass();
    silent();
    CHECK_EQ(links.wifi.reason, LINK_OUT_OF_REACH); /* it cannot send */
}

static void owners(void)
{
    CHECK(!s3_phy_take(S3_PHY_FREE));
    CHECK(s3_phy_take(S3_PHY_BLUETOOTH));
    CHECK(s3_phy_take(S3_PHY_BLUETOOTH));
    CHECK(!s3_phy_take(S3_PHY_WIFI));
    s3_phy_give(S3_PHY_WIFI);
    CHECK_EQ(s3_phy_owner(), S3_PHY_BLUETOOTH);
    s3_phy_give(S3_PHY_BLUETOOTH);
    CHECK(is_free());

    /* Bluetooth came first. No register is touched, and the user is told. */
    boot();
    CHECK(s3_phy_take(S3_PHY_BLUETOOTH));
    ask(LINK_SCAN, false);
    CHECK(until(failed_now, 100));
    CHECK_EQ(links.wifi.reason, LINK_RADIO_BUSY);
    char line[S3_WIFI_LINE];
    CHECK(s3_wifi_line(line));
    CHECK(!strcmp(line, "@wifi why 8 error 0 phy 0 mac 0 restarts 0 searches 0 hops 0\n"));
    CHECK_EQ(m.writes, 0);
    /* Nor by any stop, before the first turn of a start or after it. */
    ask(LINK_SCAN, false);
    CHECK(s3_wifi_close(S3_WIFI_FOR_ARENA));
    s3_wifi_open(S3_WIFI_FOR_ARENA);
    ask(LINK_SCAN, false);
    pass();
    CHECK(s3_wifi_close(S3_WIFI_FOR_ARENA));
    s3_wifi_open(S3_WIFI_FOR_ARENA);
    CHECK_EQ(m.writes, 0);
    CHECK_EQ(s3_phy_owner(), S3_PHY_BLUETOOTH);
    /* A service that waits gets its turn once Bluetooth is done. */
    s3_wifi_hold();
    ask(LINK_JOIN, false);
    pass();
    s3_phy_give(S3_PHY_BLUETOOTH);
    finds();
    CHECK(!s3_phy_take(S3_PHY_BLUETOOTH));
    CHECK(s3_wifi_close(S3_WIFI_FOR_ARENA));
    CHECK(s3_phy_take(S3_PHY_BLUETOOTH));
    s3_phy_give(S3_PHY_BLUETOOTH);
}

static void refusals(void)
{
    char line[S3_WIFI_LINE];
    boot();
    *slot(0x600C0060u) = 0;                /* the CPU runs from the crystal */
    s3_wifi_hold();
    ask(LINK_JOIN, false);
    CHECK(until(failed_now, 100));
    CHECK_EQ(links.wifi.reason, LINK_SLOW_CLOCK);
    CHECK_EQ(m.writes, 0);
    CHECK(is_free());
    CHECK(s3_wifi_line(line));
    CHECK(!strcmp(line, "@wifi why 9 error 2 phy 0 mac 0 restarts 0 searches 0 hops 0\n"));
    CHECK(!s3_wifi_line(line));
    for (unsigned i = 0; i < 5000; i++)
        pass();
    CHECK(!s3_wifi_line(line));            /* no second try: the clock stays */
    s3_wifi_release();
    *slot(0x600C0060u) = 1u << 10;
    finds();

    boot();
    m.pll_never = true;
    ask(LINK_SCAN, false);
    CHECK(until(failed_now, 1000));
    CHECK_EQ(links.wifi.reason, LINK_NOT_STARTED);
    silent();
    CHECK(s3_wifi_line(line));
    CHECK_EQ(s3_wifi_radio_facts()->restarts, 1);
    m.pll_never = false;
    finds();
    /* Weak, but it worked. */
    CHECK(s3_wifi_close(S3_WIFI_FOR_ARENA));
    s3_wifi_open(S3_WIFI_FOR_ARENA);
    m.bad_searches = 1;
    finds();
    CHECK(s3_wifi_line(line));
    CHECK(!strcmp(line, "@wifi why 0 error 0 phy 0 mac 0 restarts 0 searches 1 hops 0\n"));

    /* Empty fuses, and a group address. */
    static const uint32_t FUSES[][2] = {{0, 0xffff0000}, {5, 0x0100}};
    for (unsigned i = 0; i < 2; i++) {
        boot();
        low = FUSES[i][0];
        high = FUSES[i][1];
        const s3_radio_port_t port = board();
        s3_wifi_system_start(&port, &links, now_ms());
        ask(LINK_SCAN, false);
        CHECK(until(failed_now, 100));
        CHECK_EQ(links.wifi.reason, LINK_NOT_STARTED);
        CHECK_EQ(m.writes, 0);
        CHECK(is_free());
    }
}

typedef struct {
    int wifi, automatic; /* -1: not stored */
} stored_t;

/* As the release leaves it: the switches and one known network. */
static void store(stored_t v)
{
    enum { SIZE = 834 };
    uint8_t known[SIZE] = {1, 1}, wifi = (uint8_t)v.wifi, automatic = (uint8_t)v.automatic;
    link_name_t *name = (void *)&known[2];
    name->len = 4;
    memcpy(name->bytes, "Home", 4);
    memcpy(&known[2 + sizeof *name], "a password", 10);
    memset(kept, 0, sizeof kept);
    s3_app_save("", "known", known, sizeof known);
    if (v.wifi >= 0)
        s3_app_save("", "wifi", &wifi, 1);
    if (v.automatic >= 0)
        s3_app_save("", "automatic", &automatic, 1);
}

static void start_with(stored_t v)
{
    boot();
    store(v);
    const s3_radio_port_t port = board();
    memset(&links, 0, sizeof links);
    s3_wifi_system_start(&port, &links, now_ms());
    saves = 0;
}

#if WIFI_TX_PRODUCT
/* The PHY has to cut the power while a service waits. That is a radio that
 * would not start: off, told, and tried again after 2, 4, 8 seconds. */
static void broken(void)
{
    char line[S3_WIFI_LINE];
    made_up.evidence.setting = phy_tx_setting(&made_up.cal);
    measured = &made_up;
    start_with((stored_t){1, 0});
    s3_wifi_hold();
    for (unsigned wait = 2000; wait <= 8000; wait *= 2) {
        CHECK(until(calibrated, 5000));
        for (unsigned i = 0; i < 20; i++)
            pass();
        CHECK_EQ(s3_wifi_radio_facts()->path, PHY_OK);
        CHECK_EQ(s3_wifi_radio_facts()->release, PHY_OK);
        CHECK(!s3_wifi_line(line));
        m.tx_line = 5;                     /* seen with the next channel */
        CHECK(until(failed_now, 200));
        CHECK_EQ(links.wifi.reason, LINK_NOT_STARTED);
        CHECK(is_free());
        CHECK(hw.held && !baseband());
        CHECK_EQ(hw.dead, 0);
        CHECK(s3_wifi_line(line));
        CHECK(!strncmp(line, "@wifi why 7 ", 12));
        CHECK(!s3_wifi_line(line));
        m.tx_line = 0;
        uint32_t from = now_ms();
        CHECK(until(calibrated, 10000));
        CHECK(now_ms() - from >= wait - 200 && now_ms() - from <= wait + 500);
    }
    /* Nobody waits: it stays off until somebody asks. */
    m.tx_line = 5;
    CHECK(until(failed_now, 200));
    s3_wifi_release();
    m.tx_line = 0;
    for (unsigned i = 0; i < 20000; i++) {
        pass();
        CHECK(is_free());
    }
    measured = NULL;
    s3_wifi_close(S3_WIFI_FOR_ARENA);
}
#endif

/* ---- The rows are hidden ------------------------------------------------------ */

#ifdef S3_WIFI_SHOWN
enum { SHOWN = 1 };
#else
enum { SHOWN = 0 };
#endif

/* An hour in turns of 5 ms, with everything that starts the radio or stores
 * something when the rows are shown. */
static void hour(void)
{
    enum { HOUR = 3600000, MINUTE = 60000 };
    static const link_ask_t ASKS[] = {LINK_SCAN, LINK_JOIN, LINK_WIFI, LINK_SYNC, LINK_STOP, LINK_FORGET};
    bool held = false;
    for (uint32_t t = 0; t < HOUR; t += 5) {
        s3_wifi_system_arm(&task, t);
        if (!s3_wait(&task, 1, t))
            s3_run(&task, 1, NULL, t);
        unsigned minute = t / MINUTE;
        if (t % MINUTE == 1000)
            s3_wifi_dark(minute & 1);
        if (t % MINUTE == 2000 && minute % 5 == 4) {
            held ? s3_wifi_release() : s3_wifi_hold();
            held = !held;
        }
        if (t % MINUTE == 3000)
            CHECK(!ask(ASKS[minute % 6], minute & 1));
        if (t % MINUTE == 4000)            /* a change of any other setting */
            s3_wifi_system_clock(minute & 1);
        if (t % MINUTE == 5000 && minute % 7 == 6) {
            CHECK(s3_wifi_close(S3_WIFI_FOR_ARENA));
            s3_wifi_open(S3_WIFI_FOR_ARENA);
        }
    }
    if (held)
        s3_wifi_release();
}

static void hidden(void)
{
    for (int wifi = -1; wifi < 2; wifi++)
        for (int automatic = -1; automatic < 2; automatic++) {
            start_with((stored_t){wifi, automatic});
            uint8_t before[sizeof kept];
            memcpy(before, kept, sizeof kept);
            CHECK(!links.wifi.on);
            CHECK_EQ(links.wifi.known_count, 1);
            hour();
            CHECK_EQ(m.writes, 0);         /* not one register: no start */
            CHECK_EQ(s3_phy_owner(), S3_PHY_FREE);
            CHECK(!links.wifi.on);
            CHECK_EQ(saves, 0);
            CHECK(!memcmp(before, kept, sizeof kept));
            char line[S3_WIFI_LINE];
            CHECK(!s3_wifi_line(line));
        }
}

/* The same store in a lab build: the switches do what they say. */
static void switches(void)
{
    for (int wifi = -1; wifi < 2; wifi++) {
        start_with((stored_t){wifi, 1});
        CHECK_EQ(links.wifi.on, wifi != 0);
        for (unsigned i = 0; i < 500; i++)  /* the daily connection */
            pass();
        CHECK_EQ(m.writes != 0, wifi != 0);
        CHECK_EQ(saves, 0);
        s3_wifi_system_clock(true);
        CHECK_EQ(saves, 0);
        s3_wifi_system_clock(false);
        CHECK_EQ(saves, 1);
        CHECK(ask(LINK_WIFI, !wifi));
        CHECK_EQ(saves, 2);
        CHECK_EQ(links.wifi.on, !wifi);
    }
}

int main(void)
{
    if (!SHOWN) {
        hidden();
        TEST_END();
    }
    switches();
    search();
    closers();
    dark();
    owners();
    refusals();
#if WIFI_TX_PRODUCT
    broken();
#endif
    stop_second_attempt();
    for (unsigned way = 0; way < WAYS; way++) {
        stop_anywhere(way, false);
        if (way != DARK)                   /* there a holder keeps it */
            stop_anywhere(way, true);
    }
    TEST_END();
}
