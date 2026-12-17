/* The Wi-Fi state machine against a driver played by the test. */
#include <string.h>

#include "../components/radio/src/machine.h"
#include "test.h"

#define S 1000000LL

static wifi_machine_t m;
static int64_t now;

static radio_name_t name(const char *s)
{
    radio_name_t n = {(uint8_t)strlen(s), {0}};
    memcpy(n.bytes, s, n.length);
    return n;
}

static wifi_network_t network(const char *s, const char *password, uint8_t channel)
{
    wifi_network_t n = {name(s), {0}, channel, {channel, 2, 3, 4, 5, 6}};
    strcpy(n.password, password);
    return n;
}

static unsigned send(wifi_input_t type, int value)
{
    radio_event_t e = {.type = (uint8_t)type, .value = (uint8_t)value};
    return wifi_machine_step(&m, &e, now);
}

static unsigned joined(const char *s, const char *password)
{
    radio_event_t e = {.type = WIFI_JOIN, .network = network(s, password, 0)};
    return wifi_machine_step(&m, &e, now);
}

/* A request about the known network called `s`. */
static unsigned named(wifi_input_t type, const char *s)
{
    radio_event_t e = {.type = (uint8_t)type, .network.name = name(s)};
    return wifi_machine_step(&m, &e, now);
}

static unsigned associated(uint8_t channel)
{
    radio_event_t e = {.type = WIFI_ASSOCIATED, .network = network("", "", channel)};
    return wifi_machine_step(&m, &e, now);
}

static void seen(const char *s, int rssi, bool locked, const char *country)
{
    wifi_seen_t ap = {name(s), (int8_t)rssi, 6, {6, 6, 6, 6, 6, (uint8_t)-rssi}, locked, {0}};
    if (country)
        memcpy(ap.country, country, 2);
    wifi_machine_seen(&m, &ap);
}

static unsigned tick(int64_t later)
{
    now += later;
    return send(WIFI_TICK, 0);
}

static int state(void)
{
    wifi_facts_t f = {0};
    wifi_machine_facts(&m, &f);
    return f.state * 10 + f.reason;
}

/* Where the first known network was connected last time, as `online` finds it. */
static void last_at(uint8_t channel)
{
    m.known.list[0].channel = m.known.list[0].bssid[0] = channel;
}

static bool target(const char *s)
{
    radio_name_t n = name(s);
    return !memcmp(&m.target.name, &n, sizeof n);
}

/* `known` networks, newest first, each with a password unless its name starts with "open". */
static void start(int count, const char *const *known, bool clock_known)
{
    wifi_known_t k = {.format = WIFI_FORMAT, .count = (uint8_t)count};
    for (int i = 0; i < count; i++)
        k.list[i] = network(known[i], strncmp(known[i], "open", 4) ? "password" : "", 0);
    now = 1000 * S;
    m.known = k;
    wifi_machine_start(&m, sizeof k, true, clock_known ? 1 : 0, clock_known ? 9 * S * 3600 : 0,
                       now);
}

/* Up to online through the last channel and address. */
static void online(void)
{
    CHECK_EQ(send(WIFI_HOLD, 0), WIFI_DO_START);
    CHECK_EQ(state(), RADIO_SEARCHING * 10);
    CHECK_EQ(send(WIFI_STARTED, 0), WIFI_DO_CONNECT);
    CHECK_EQ(m.target.channel, 11);
    CHECK_EQ(state(), RADIO_CONNECTING * 10);
    CHECK_EQ(associated(11), 0);
    CHECK_EQ(send(WIFI_ADDRESSED, 0), 0);
    CHECK_EQ(state(), RADIO_ONLINE * 10);
}

static void test_no_known(void)
{
    start(0, NULL, true);
    CHECK_EQ(send(WIFI_HOLD, 0), 0);
    CHECK_EQ(state(), RADIO_FAILED * 10 + RADIO_NO_NETWORK);
    CHECK_EQ(tick(3600 * S), 0);
    /* The screens may still look. */
    CHECK_EQ(send(WIFI_SEARCH, 0), WIFI_DO_START);
    CHECK_EQ(send(WIFI_STARTED, 0), WIFI_DO_SEARCH);
    seen("cafe", -50, false, NULL);
    CHECK_EQ(send(WIFI_SEARCHED, 0), 0);
    CHECK_EQ(state(), RADIO_FAILED * 10 + RADIO_NO_NETWORK);
    CHECK_EQ(m.found_count, 1);
    CHECK_EQ(tick(29 * S), 0);
    CHECK_EQ(tick(1 * S), WIFI_DO_STOP);
}

static void test_fast_then_linger(void)
{
    const char *known[] = {"home", "work"};
    start(2, known, true);
    last_at(11);
    online();
    CHECK(target("home"));
    CHECK_EQ(m.known.list[0].channel, 11);
    CHECK_EQ(send(WIFI_RELEASE, 0), 0);
    CHECK_EQ(tick(29 * S), 0);
    CHECK_EQ(state(), RADIO_ONLINE * 10);
    /* A second hold within the 30 s uses the same connection. */
    CHECK_EQ(send(WIFI_HOLD, 0), 0);
    CHECK_EQ(tick(60 * S), 0);
    CHECK_EQ(send(WIFI_RELEASE, 0), 0);
    CHECK_EQ(wifi_machine_due(&m), now + 30 * S);
    CHECK_EQ(tick(30 * S), WIFI_DO_STOP);
    CHECK_EQ(state(), RADIO_OFF * 10);
    CHECK_EQ(send(WIFI_RELEASE, 0), 0); /* One too many changes nothing. */
}

static void test_search_strongest(void)
{
    const char *known[] = {"home", "work", "open cafe"};
    start(3, known, true);
    last_at(11);
    CHECK_EQ(send(WIFI_HOLD, 0), WIFI_DO_START);
    CHECK_EQ(send(WIFI_STARTED, 0), WIFI_DO_CONNECT);
    radio_event_t absent = {.type = WIFI_DROPPED, .value = WIFI_DROP_ABSENT};
    CHECK_EQ(wifi_machine_step(&m, &absent, now), WIFI_DO_SEARCH);
    CHECK_EQ(state(), RADIO_SEARCHING * 10);
    seen("work", -80, true, NULL);
    seen("home", -40, false, NULL); /* An open twin of a network with a password. */
    seen("open cafe", -70, true, NULL);
    seen("work", -65, true, NULL);
    seen("stranger", -30, false, NULL);
    CHECK_EQ(send(WIFI_SEARCHED, 0), WIFI_DO_CONNECT);
    CHECK(target("work"));
    CHECK_EQ(m.target.bssid[5], 65);
    CHECK_EQ(associated(6), 0);
    CHECK_EQ(send(WIFI_ADDRESSED, 0), WIFI_DO_STORE);
    CHECK_EQ(m.known.list[0].name.bytes[0], 'w');
    CHECK_EQ(m.known.list[0].channel, 6);
    CHECK_EQ(m.known.list[1].name.bytes[0], 'h');
}

/* Networks in reach are never tried unless the owner entered them. */
static void test_only_known(void)
{
    const char *known[] = {"home"};
    start(1, known, true);
    CHECK_EQ(send(WIFI_HOLD, 0), WIFI_DO_START);
    CHECK_EQ(send(WIFI_STARTED, 0), WIFI_DO_SEARCH);
    for (int i = 0; i < 40; i++)
        seen(i & 1 ? "free" : "home", -30 - i, false, NULL);
    seen("hom", -20, true, NULL);
    seen("home2", -20, true, NULL);
    CHECK_EQ(send(WIFI_SEARCHED, 0), WIFI_DO_STOP);
    CHECK_EQ(state(), RADIO_FAILED * 10 + RADIO_NO_NETWORK);
}

static void test_wrong_password(void)
{
    start(0, NULL, true);
    CHECK_EQ(joined("home", "wrong one"), WIFI_DO_START);
    CHECK_EQ(send(WIFI_STARTED, 0), WIFI_DO_CONNECT);
    CHECK(target("home"));
    CHECK_EQ(m.target.channel, 0);
    CHECK_EQ(state(), RADIO_CONNECTING * 10);
    CHECK_EQ(send(WIFI_DROPPED, WIFI_DROP_PASSWORD), WIFI_DO_STOP);
    CHECK_EQ(state(), RADIO_FAILED * 10 + RADIO_WRONG_PASSWORD);
    CHECK_EQ(m.known.count, 0);
    /* Again with the right one: kept once it has an address, and only then. */
    CHECK_EQ(joined("home", "right one"), WIFI_DO_START);
    CHECK_EQ(state(), RADIO_SEARCHING * 10);
    CHECK_EQ(send(WIFI_STARTED, 0), WIFI_DO_CONNECT);
    CHECK_EQ(associated(3), 0);
    CHECK_EQ(m.known.count, 0);
    CHECK_EQ(send(WIFI_ADDRESSED, 0), WIFI_DO_STORE);
    CHECK_EQ(m.known.count, 1);
    CHECK(!strcmp(m.known.list[0].password, "right one"));
    CHECK_EQ(m.known.list[0].channel, 3);
    CHECK_EQ(m.joining.password[0], 0);
    CHECK_EQ(tick(30 * S), WIFI_DO_STOP);
}

static void test_no_address(void)
{
    start(0, NULL, true);
    joined("home", "password");
    send(WIFI_STARTED, 0);
    associated(1);
    CHECK_EQ(tick(9 * S), 0);
    CHECK_EQ(tick(1 * S), WIFI_DO_DISCONNECT | WIFI_DO_STOP);
    CHECK_EQ(state(), RADIO_FAILED * 10 + RADIO_NO_ADDRESS);
    /* A join that hears nothing at all. */
    joined("home", "password");
    send(WIFI_STARTED, 0);
    CHECK_EQ(tick(10 * S), WIFI_DO_DISCONNECT | WIFI_DO_STOP);
    CHECK_EQ(state(), RADIO_FAILED * 10 + RADIO_NO_NETWORK);
}

/* The connection goes away in every phase. Nothing is stuck, nothing is stored. */
static void test_lost_everywhere(void)
{
    const char *known[] = {"home"};
    for (int phase = 0; phase < 6; phase++) {
        start(1, known, true);
        last_at(11);
        unsigned bits = send(WIFI_HOLD, 0);
        if (phase > 0)
            bits = send(WIFI_STARTED, 0); /* fast */
        if (phase > 1)
            bits = send(WIFI_DROPPED, WIFI_DROP_ABSENT); /* search */
        if (phase > 2) {
            seen("home", -50, true, NULL);
            bits = send(WIFI_SEARCHED, 0); /* join */
        }
        if (phase > 3)
            bits = associated(6); /* address */
        if (phase > 4)
            bits = send(WIFI_ADDRESSED, 0); /* online */
        bits = send(WIFI_DROPPED, WIFI_DROP_OTHER);
        CHECK(!(bits & WIFI_DO_STORE));
        if (phase == 0)
            CHECK_EQ(send(WIFI_STARTED, 0), WIFI_DO_CONNECT);
        if (phase == 5) {
            /* Somebody still holds it, so it tries again where it was. */
            CHECK_EQ(bits, WIFI_DO_CONNECT);
            CHECK_EQ(m.target.channel, 6);
        }
        for (int i = 0; i < 4; i++)
            tick(10 * S);
        CHECK(state() == RADIO_FAILED * 10 + RADIO_NO_NETWORK ||
              state() == RADIO_FAILED * 10 + RADIO_NO_ADDRESS || state() / 10 == RADIO_SEARCHING ||
              state() / 10 == RADIO_CONNECTING);
        CHECK(wifi_machine_due(&m) > now);
        send(WIFI_RELEASE, 0);
        for (int i = 0; i < 6; i++)
            tick(10 * S);
        CHECK_EQ(m.phase, PHASE_OFF);
    }
}

static void test_switch_off(void)
{
    const char *known[] = {"home"};
    start(1, known, true);
    last_at(11);
    send(WIFI_HOLD, 0);
    send(WIFI_STARTED, 0);
    CHECK_EQ(send(WIFI_ALLOW, 0), WIFI_DO_STOP);
    CHECK_EQ(state(), RADIO_FAILED * 10 + RADIO_NOT_ALLOWED);
    CHECK_EQ(associated(11), 0); /* Late news from the driver. */
    CHECK_EQ(send(WIFI_ADDRESSED, 0), 0);
    CHECK_EQ(send(WIFI_HOLD, 0), 0);
    CHECK_EQ(send(WIFI_SYNC, 0), 0);
    CHECK_EQ(joined("x", "password"), 0);
    CHECK_EQ(state(), RADIO_FAILED * 10 + RADIO_NOT_ALLOWED);
    send(WIFI_RELEASE, 0);
    send(WIFI_RELEASE, 0);
    CHECK_EQ(send(WIFI_ALLOW, 1), 0);
    CHECK_EQ(state(), RADIO_OFF * 10);
    CHECK_EQ(send(WIFI_HOLD, 0), WIFI_DO_START);
}

static void test_release_while_connecting(void)
{
    const char *known[] = {"home"};
    start(1, known, true);
    last_at(11);
    send(WIFI_HOLD, 0);
    send(WIFI_STARTED, 0);
    CHECK_EQ(send(WIFI_RELEASE, 0), 0);
    CHECK_EQ(tick(5 * S), 0);
    associated(11);
    CHECK_EQ(send(WIFI_ADDRESSED, 0), 0);
    CHECK_EQ(state(), RADIO_ONLINE * 10);
    CHECK_EQ(tick(24 * S), 0);
    CHECK_EQ(tick(1 * S), WIFI_DO_STOP);
}

static void test_no_memory(void)
{
    const char *known[] = {"home"};
    start(1, known, true);
    CHECK_EQ(send(WIFI_SEARCH, 0), WIFI_DO_START);
    CHECK_EQ(send(WIFI_HOLD, 0), 0);
    CHECK_EQ(send(WIFI_NO_MEMORY, 0), 0);
    CHECK_EQ(state(), RADIO_FAILED * 10 + RADIO_NO_MEMORY);
    for (int i = 0; i < 10; i++)
        CHECK_EQ(tick(10 * S), 0);
    CHECK_EQ(send(WIFI_HOLD, 0), WIFI_DO_START);
    CHECK_EQ(send(WIFI_STARTED, 0), WIFI_DO_SEARCH);
}

static void test_forget(void)
{
    const char *known[] = {"home", "work"};
    start(2, known, true);
    last_at(11);
    online();
    CHECK_EQ(named(WIFI_FORGET, "home"), WIFI_DO_STORE | WIFI_DO_DISCONNECT | WIFI_DO_SEARCH);
    CHECK_EQ(m.known.count, 1);
    CHECK(!memcmp(&m.known.list[0].name, &(radio_name_t){4, "work"}, sizeof(radio_name_t)));
    CHECK_EQ(m.known.list[1].name.length, 0);
    CHECK_EQ(named(WIFI_FORGET, "home"), 0);
    CHECK_EQ(named(WIFI_FORGET, "wor"), 0);
    CHECK_EQ(named(WIFI_FORGET, "work"), WIFI_DO_STORE);
    CHECK_EQ(m.known.count, 0);
    CHECK_EQ(send(WIFI_SEARCHED, 0), WIFI_DO_STOP);
    CHECK_EQ(state(), RADIO_FAILED * 10 + RADIO_NO_NETWORK);
}

static void test_eight_known(void)
{
    start(0, NULL, true);
    for (int i = 0; i < 9; i++) {
        char s[] = "net0";
        s[3] = (char)('0' + i);
        joined(s, "password");
        send(WIFI_STARTED, 0);
        associated(1);
        CHECK_EQ(send(WIFI_ADDRESSED, 0) & WIFI_DO_STORE, WIFI_DO_STORE);
    }
    CHECK_EQ(m.known.count, 8);
    CHECK_EQ(m.known.list[0].name.bytes[3], '8');
    CHECK_EQ(m.known.list[7].name.bytes[3], '1');
    /* Connecting to an older one brings it to the front, the same one again stores nothing. */
    named(WIFI_CONNECT, "net3");
    CHECK(target("net3"));
    CHECK_EQ(m.target.channel, 0);
    associated(1);
    CHECK_EQ(send(WIFI_ADDRESSED, 0), WIFI_DO_STORE);
    CHECK_EQ(m.known.list[0].name.bytes[3], '3');
    CHECK_EQ(m.known.list[1].name.bytes[3], '8');
    CHECK_EQ(m.known.list[7].name.bytes[3], '1');
    named(WIFI_CONNECT, "net3");
    associated(1);
    CHECK_EQ(send(WIFI_ADDRESSED, 0), 0);
    CHECK_EQ(named(WIFI_CONNECT, "net0"), 0); /* Dropped from the full list. */
    CHECK_EQ(m.phase, PHASE_ONLINE);
}

/* The screens copied the list, then it changed order before their request was read. */
static void test_by_name(void)
{
    const char *known[] = {"home", "work", "cafe"};
    start(3, known, true);
    wifi_facts_t f;
    wifi_machine_facts(&m, &f);
    CHECK_EQ(f.known[1].bytes[0], 'w');
    named(WIFI_CONNECT, "cafe");
    send(WIFI_STARTED, 0);
    associated(4);
    CHECK_EQ(send(WIFI_ADDRESSED, 0), WIFI_DO_STORE);
    CHECK_EQ(m.known.list[1].name.bytes[0], 'h');
    /* The owner forgets the second row of the old copy: "work", now third. */
    radio_event_t e = {.type = WIFI_FORGET, .network.name = f.known[1]};
    CHECK_EQ(wifi_machine_step(&m, &e, now), WIFI_DO_STORE);
    CHECK_EQ(m.known.count, 2);
    CHECK(!memcmp(&m.known.list[0].name, &(radio_name_t){4, "cafe"}, sizeof(radio_name_t)));
    CHECK(!memcmp(&m.known.list[1].name, &(radio_name_t){4, "home"}, sizeof(radio_name_t)));
    CHECK_EQ(m.phase, PHASE_ONLINE);
}

/* Esc while connecting: nothing kept, nothing failed, a holder goes on as usual. */
static void test_stop_joining(void)
{
    const char *known[] = {"home"};
    for (int phase = 0; phase < 2; phase++) {
        start(1, known, true);
        send(WIFI_HOLD, 0);
        joined("new", "password");
        CHECK_EQ(send(WIFI_STARTED, 0), WIFI_DO_CONNECT);
        if (phase)
            associated(2);
        CHECK_EQ(send(WIFI_STOP_JOINING, 0), WIFI_DO_DISCONNECT | WIFI_DO_SEARCH);
        CHECK_EQ(state(), RADIO_SEARCHING * 10);
        CHECK_EQ(m.joining.password[0], 0);
        CHECK_EQ(m.target.name.length, 0);
        CHECK_EQ(send(WIFI_ADDRESSED, 0), 0); /* Late news of the join. */
        seen("home", -50, true, NULL);
        CHECK_EQ(send(WIFI_SEARCHED, 0), WIFI_DO_CONNECT);
        CHECK(target("home"));
        CHECK_EQ(m.known.count, 1);
    }

    /* While a search for the screens runs, the join simply never starts. */
    start(1, known, true);
    send(WIFI_SEARCH, 0);
    send(WIFI_STARTED, 0);
    joined("new", "password");
    CHECK_EQ(send(WIFI_STOP_JOINING, 0), 0);
    CHECK_EQ(send(WIFI_SEARCHED, 0), 0);
    CHECK_EQ(state(), RADIO_OFF * 10);
    CHECK_EQ(m.joining.name.length, 0);

    /* Nothing joining: an existing connection stays. */
    start(1, known, true);
    last_at(11);
    online();
    CHECK_EQ(send(WIFI_STOP_JOINING, 0), 0);
    CHECK_EQ(state(), RADIO_ONLINE * 10);
}

static void test_found_list(void)
{
    start(0, NULL, true);
    send(WIFI_SEARCH, 0);
    send(WIFI_STARTED, 0);
    for (int i = 0; i < 50; i++) {
        char s[] = "aa";
        s[0] = (char)('a' + i % 26);
        s[1] = (char)('a' + i / 26);
        seen(s, -90 + i, i & 1, "PL");
    }
    seen("ab", -20, false, "PL"); /* Stronger again, keeps one row. */
    seen("zz", -95, false, "PL"); /* Too weak for a full list. */
    seen("", -10, true, "PL");    /* Hidden. */
    CHECK_EQ(send(WIFI_SEARCHED, 0), 0);
    wifi_facts_t f;
    wifi_machine_facts(&m, &f);
    CHECK_EQ(f.found_count, 32);
    CHECK_EQ(f.found[0].name.bytes[1], 'b');
    CHECK_EQ(f.found[0].bars, 3);
    CHECK_EQ(f.found[0].locked, false);
    CHECK_EQ(f.found[1].name.bytes[0], 'x');
    CHECK_EQ(f.found[1].locked, true);
    for (int i = 1; i < 32; i++)
        CHECK(m.rssi[i - 1] >= m.rssi[i]);
    CHECK_EQ(m.rssi[31], -90 + 18);
    CHECK(!strcmp(f.country, "PL"));
    CHECK_EQ(wifi_bars(-60), 3);
    CHECK_EQ(wifi_bars(-61), 2);
    CHECK_EQ(wifi_bars(-75), 2);
    CHECK_EQ(wifi_bars(-76), 1);
    CHECK_EQ(wifi_bars(-127), 1);

    /* A new search replaces the list. Countries that disagree say nothing. */
    send(WIFI_SEARCH, 0);
    seen("one", -50, false, "DE");
    seen("two", -50, false, NULL);
    seen("tri", -50, false, "D\x01");
    wifi_machine_facts(&m, &f);
    CHECK(!strcmp(f.country, "DE"));
    seen("four", -50, false, "AT");
    send(WIFI_SEARCHED, 0);
    wifi_machine_facts(&m, &f);
    CHECK_EQ(f.found_count, 4);
    CHECK(!strcmp(f.country, ""));
    CHECK_EQ(f.found[0].name.bytes[1], 'n'); /* Equal signals keep their order. */
    /* A search that finds nothing empties it. */
    send(WIFI_SEARCH, 0);
    send(WIFI_SEARCHED, 0);
    wifi_machine_facts(&m, &f);
    CHECK_EQ(f.found_count, 0);
}

static void test_broken_storage(void)
{
    wifi_known_t k = {.format = WIFI_FORMAT, .count = 8};
    k.list[0] = network("good", "password", 1);
    k.list[1] = network("", "password", 1);
    k.list[2] = network("short", "1234567", 1);
    k.list[3] = network("channel", "", 99);
    k.list[4] = network("good", "different", 1);
    k.list[5] = network("open", "", 0);
    k.list[6] = network("endless", "", 0);
    memset(k.list[6].password, 'x', sizeof k.list[6].password);
    k.list[7] = network("long", "", 0);
    k.list[7].name.length = 33;
    k.list[5].name.bytes[10] = 'x'; /* Beyond the name: cleaned. */
    CHECK_EQ(wifi_known_check(&k), 2);
    CHECK(!strcmp(k.list[0].password, "password"));
    CHECK_EQ(k.list[1].name.length, 4);
    CHECK_EQ(k.list[1].name.bytes[10], 0);
    CHECK_EQ(k.list[2].name.length, 0);

    k.count = 9;
    CHECK_EQ(wifi_known_check(&k), 0);
    k = (wifi_known_t){WIFI_FORMAT + 1, 1, {network("good", "", 0)}};
    CHECK_EQ(wifi_known_check(&k), 0);
    CHECK_EQ(k.format, WIFI_FORMAT);

    /* Whatever the flash holds. */
    uint8_t bytes[sizeof(wifi_known_t)];
    for (int seed = 1; seed < 2000; seed++) {
        uint32_t x = (uint32_t)seed;
        for (size_t i = 0; i < sizeof bytes; i++) {
            x = x * 1103515245 + 12345;
            bytes[i] = (uint8_t)(x >> 16);
        }
        bytes[0] = WIFI_FORMAT;
        bytes[1] = (uint8_t)(seed % 10);
        memcpy(&m.known, bytes, sizeof m.known);
        wifi_machine_start(&m, sizeof m.known + (seed & 1), true, 0, 0, 0);
        CHECK(seed & 1 ? !m.known.count : true);
        CHECK(m.known.count <= WIFI_KNOWN_MAX);
        for (int i = 0; i < m.known.count; i++)
            CHECK(m.known.list[i].name.length && m.known.list[i].name.length <= RADIO_NAME_MAX);
    }
}

/* The clock: at the start when unknown, then once a day, and on request. */
static void test_clock(void)
{
    const char *known[] = {"home"};
    start(1, known, false);
    last_at(11);
    CHECK_EQ(send(WIFI_TICK, 0), WIFI_DO_START);
    send(WIFI_STARTED, 0);
    associated(11);
    CHECK_EQ(send(WIFI_ADDRESSED, 0), WIFI_DO_SYNC);
    radio_event_t synced = {.type = WIFI_SYNCED, .utc = 1800000000};
    CHECK_EQ(wifi_machine_step(&m, &synced, now), WIFI_DO_DAILY);
    wifi_facts_t f;
    wifi_machine_facts(&m, &f);
    CHECK_EQ(f.synced, 1800000000);
    CHECK_EQ(tick(30 * S), WIFI_DO_STOP);

    /* Within a day a connection does not ask again, a request does. */
    tick(3600 * S);
    online();
    CHECK_EQ(send(WIFI_SYNC, 0), WIFI_DO_SYNC);
    CHECK_EQ(wifi_machine_step(&m, &synced, now), 0);
    CHECK_EQ(send(WIFI_SYNC, 0), WIFI_DO_SYNC);
    CHECK_EQ(tick(10 * S), 0); /* No answer. */
    CHECK_EQ(m.syncing, false);
    send(WIFI_RELEASE, 0);
    CHECK_EQ(tick(30 * S), WIFI_DO_STOP);

    /* A day later it connects on its own while the device is in use, and not while it is not. */
    send(WIFI_AWAKE, 0);
    CHECK_EQ(tick(24 * 3600 * S), 0);
    CHECK_EQ(send(WIFI_AWAKE, 1), WIFI_DO_START);
    send(WIFI_STARTED, 0);
    associated(11);
    CHECK_EQ(send(WIFI_ADDRESSED, 0), WIFI_DO_SYNC);
    CHECK_EQ(send(WIFI_DROPPED, WIFI_DROP_OTHER), WIFI_DO_CONNECT);
    CHECK_EQ(tick(10 * S), WIFI_DO_DISCONNECT | WIFI_DO_SEARCH);
    CHECK_EQ(send(WIFI_SEARCHED, 0), WIFI_DO_STOP);
    CHECK_EQ(state(), RADIO_FAILED * 10 + RADIO_NO_NETWORK);
    /* It tries again an hour later, not sooner. */
    CHECK_EQ(wifi_machine_due(&m), now + 3600 * S - 10 * S);
    CHECK_EQ(tick(3000 * S), 0);
    CHECK_EQ(tick(600 * S), WIFI_DO_START);
}

/* With the automatic clock off, only a request sets it. */
static void test_clock_by_hand(void)
{
    const char *known[] = {"home"};
    start(1, known, false);
    CHECK_EQ(send(WIFI_AWAKE, 0), 0);
    CHECK_EQ(send(WIFI_CLOCK, 0), 0);
    CHECK_EQ(send(WIFI_AWAKE, 1), 0);
    CHECK_EQ(wifi_machine_due(&m), INT64_MAX);
    CHECK_EQ(tick(2 * 86400 * S), 0);
    last_at(11);
    online();
    CHECK_EQ(m.syncing, false);
    CHECK_EQ(send(WIFI_SYNC, 0), WIFI_DO_SYNC);
    CHECK_EQ(send(WIFI_SYNCED, 0) & ~(unsigned)WIFI_DO_DAILY, 0);
    /* On again, it is set at once, not a day after the last time. */
    CHECK_EQ(send(WIFI_CLOCK, 1), WIFI_DO_SYNC);
    CHECK_EQ(send(WIFI_SYNCED, 0) & ~(unsigned)WIFI_DO_DAILY, 0);
    CHECK_EQ(send(WIFI_CLOCK, 1), 0);
}

/* A failed join is told apart from the next one, which has not begun yet. */
static void test_joins(void)
{
    start(0, NULL, true);
    wifi_facts_t f;
    CHECK_EQ(joined("home", "wrong password"), WIFI_DO_START);
    CHECK_EQ(send(WIFI_STARTED, 0), WIFI_DO_CONNECT);
    send(WIFI_DROPPED, WIFI_DROP_PASSWORD);
    wifi_machine_facts(&m, &f);
    CHECK_EQ(f.joins, 1);
    CHECK_EQ(f.state, RADIO_FAILED);
    uint32_t version = f.version;
    joined("home", "password");
    wifi_machine_facts(&m, &f);
    CHECK_EQ(f.joins, 2);
    CHECK(f.version != version);
    CHECK(f.state != RADIO_FAILED);
    /* One that cannot begin counts too, so nobody waits for it. */
    named(WIFI_CONNECT, "nowhere");
    wifi_machine_facts(&m, &f);
    CHECK_EQ(f.joins, 3);
}

static void test_versions(void)
{
    start(0, NULL, true);
    wifi_facts_t f = {0};
    wifi_machine_facts(&m, &f);
    uint32_t v = f.version;
    CHECK(v != 0);
    tick(S);
    CHECK_EQ(m.version, v);
    send(WIFI_SEARCH, 0);
    CHECK(m.version != v);
    v = m.version;
    send(WIFI_STARTED, 0);
    CHECK_EQ(m.version, v); /* Still searching. */
    seen("a", -50, false, NULL);
    send(WIFI_SEARCHED, 0);
    CHECK(m.version != v);
}

/* Random events from every side: nothing breaks, and nothing is joined that the owner did not
 * enter. */
static void test_random(void)
{
    const char *known[] = {"home", "work"};
    const char *names[] = {"home", "work", "free", "chosen", "other"};
    start(2, known, true);
    uint32_t x = 1;
    int connects = 0;
    for (int i = 0; i < 200000; i++) {
        x = x * 1664525 + 1013904223;
        int kind = (int)(x >> 8) % (WIFI_UNSYNCED + 2);
        int value = (int)(x >> 20) % 10;
        now += (x >> 24) * 50000;
        unsigned bits;
        if (kind == WIFI_UNSYNCED + 1) {
            seen(names[value % 5], -(int)(x >> 25 & 63), x >> 31, NULL);
            continue;
        }
        if (kind == WIFI_JOIN) {
            bits = joined("chosen", value & 1 ? "password" : "");
        } else if (kind == WIFI_CONNECT || kind == WIFI_FORGET) {
            bits = named((wifi_input_t)kind, names[value % 5]);
        } else if (kind == WIFI_ASSOCIATED) {
            bits = associated((uint8_t)value);
        } else {
            if (kind == WIFI_ALLOW)
                value = value != 0;
            if (kind == WIFI_DROPPED)
                value %= 3;
            bits = send((wifi_input_t)kind, value);
        }
        if (bits & WIFI_DO_CONNECT) {
            connects++;
            CHECK(target("home") || target("work") || target("chosen"));
        }
        CHECK(m.phase <= PHASE_ONLINE);
        CHECK(m.known.count <= WIFI_KNOWN_MAX);
        CHECK(m.found_count <= WIFI_FOUND_MAX);
        /* After a tick nothing is overdue. */
        if (kind == WIFI_TICK)
            CHECK(wifi_machine_due(&m) > now || m.starting);
        if (test_failures)
            break;
    }
    CHECK(connects > 100);
}

int main(void)
{
    test_no_known();
    test_fast_then_linger();
    test_search_strongest();
    test_only_known();
    test_wrong_password();
    test_no_address();
    test_lost_everywhere();
    test_switch_off();
    test_release_while_connecting();
    test_no_memory();
    test_forget();
    test_eight_known();
    test_by_name();
    test_stop_joining();
    test_found_list();
    test_broken_storage();
    test_clock();
    test_clock_by_hand();
    test_joins();
    test_versions();
    test_random();
    TEST_END();
}
