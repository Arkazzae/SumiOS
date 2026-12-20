/* The station with a scripted driver: hardware key offload, malformed
 * and random frames in every state, and the PBKDF2 split over ticks. */
#include "test.h"
#include "../wifi/station.h"
#include <string.h>

static const uint8_t ap[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t me[6] = {0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0xee};
static uint32_t clock_ms;
static unsigned sent, delivered, installs, channel;
static bool offload, random_fails;
static uint8_t last[WIFI_FRAME_MAX];
static unsigned last_size;

static bool send_frame(void *c, const uint8_t *f, unsigned n)
{
    (void)c;
    CHECK(n <= WIFI_FRAME_MAX);
    memcpy(last, f, n);
    last_size = n;
    ++sent;
    return true;
}

static void set_channel(void *c, unsigned ch)
{
    (void)c;
    CHECK(ch >= 1 && ch <= 13);
    channel = ch;
}

static void set_filter(void *c, const uint8_t mac[6], const uint8_t *bssid)
{
    (void)c;
    (void)bssid;
    CHECK(!memcmp(mac, me, 6));
}

static bool install_key(void *c, bool pairwise, unsigned id, const uint8_t *key, const uint8_t *rsc)
{
    (void)c;
    (void)pairwise;
    (void)id;
    (void)rsc;
    installs += key != NULL;
    return offload;
}

static uint32_t milliseconds(void *c)
{
    (void)c;
    return clock_ms;
}

static bool random_bytes(void *c, uint8_t *out, unsigned n)
{
    (void)c;
    memset(out, 0x5a, n);
    return !random_fails;
}

static void deliver(void *c, const uint8_t *e, unsigned n)
{
    (void)c;
    (void)e;
    CHECK(n >= 14 && n <= WIFI_ETHER_MAX);
    ++delivered;
}

static const wifi_driver_t driver = {
    .send = send_frame,
    .set_channel = set_channel,
    .set_filter = set_filter,
    .install_key = install_key,
    .milliseconds = milliseconds,
    .random = random_bytes,
};

static const wifi_upper_t upper = {.deliver = deliver};

static unsigned beacon(uint8_t *f, bool rsn)
{
    static const uint8_t head[] = {0x80, 0, 0, 0, 255, 255, 255, 255, 255, 255};
    memcpy(f, head, sizeof head);
    memcpy(f + 10, ap, 6);
    memcpy(f + 16, ap, 6);
    memset(f + 22, 0, 10);
    memcpy(f + 32, "\x64\x00\x11\x00", 4);
    if (!rsn)
        f[34] = 0x01;
    memcpy(f + 36, "\x00\x04Sumi\x01\x01\x82\x03\x01\x06", 12);
    unsigned n = 48;
    if (rsn) {
        memcpy(f + n, wifi_rsn_element, sizeof wifi_rsn_element);
        n += sizeof wifi_rsn_element;
    }
    return n;
}

static unsigned mgmt(uint8_t *f, unsigned kind, const char *body, unsigned size)
{
    memset(f, 0, 24);
    f[0] = kind;
    memcpy(f + 4, me, 6);
    memcpy(f + 10, ap, 6);
    memcpy(f + 16, ap, 6);
    memcpy(f + 24, body, size);
    return 24 + size;
}

/* Scan until the station authenticates, then answer auth and assoc. */
static void join(wifi_station_t *s, bool rsn)
{
    uint8_t f[256];
    for (unsigned i = 0; i < 40 && s->state == WIFI_SCANNING; ++i) {
        if (channel == 6)
            wifi_receive(s, f, beacon(f, rsn), -50, 6);
        clock_ms += 121;
        wifi_tick(s);
    }
    CHECK_EQ(s->state, WIFI_AUTHENTICATING);
    wifi_receive(s, f, mgmt(f, WIFI_AUTH, "\0\0\2\0\0\0", 6), -50, 6);
    CHECK_EQ(s->state, WIFI_ASSOCIATING);
    wifi_receive(s, f, mgmt(f, WIFI_ASSOC_RESPONSE, "\x11\0\0\0\1\xc0", 6), -50, 6);
}

static uint32_t seed = 99;

static unsigned next(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

/* Random frames shaped like traffic from the AP, plus pure noise. */
static void noise(wifi_station_t *s, unsigned rounds)
{
    uint8_t f[WIFI_FRAME_MAX + 32];
    static const uint8_t kinds[] = {WIFI_DATA, WIFI_QOS_DATA, WIFI_BEACON, WIFI_DEAUTH,
                                    WIFI_DISASSOC, WIFI_AUTH, WIFI_ASSOC_RESPONSE, 0x48};
    for (unsigned r = 0; r < rounds; ++r) {
        unsigned n = next() % sizeof f;
        for (unsigned i = 0; i < n; ++i)
            f[i] = next();
        if (n >= 24 && r % 4) {
            f[0] = kinds[next() % sizeof kinds];
            f[1] = (f[0] & 0x0c) == 8 ? (WIFI_FROM_DS | (next() & 1 ? WIFI_PROTECTED : 0)) : 0;
            memcpy(f + 4, next() & 1 ? me : (const uint8_t *)"\xff\xff\xff\xff\xff\xff", 6);
            memcpy(f + 10, ap, 6);
            memcpy(f + 16, ap, 6);
            f[22] &= 0xf0;
            unsigned body = f[0] == WIFI_QOS_DATA ? 26 : 24;
            if ((f[0] & 0x0c) == 8 && n >= body + 16 && !(f[1] & WIFI_PROTECTED)) {
                memcpy(f + body, "\xaa\xaa\x03\x00\x00\x00\x88\x8e\x02\x03", 10);
                if (n >= body + 13)
                    f[body + 12] = 2;
            }
            if (f[0] == WIFI_DEAUTH && r % 8)
                continue;
        }
        uint8_t *copy = malloc(n ? n : 1);
        memcpy(copy, f, n);
        wifi_receive(s, copy, n, -60, 6);
        free(copy);
        if (r % 16 == 0) {
            clock_ms += next() % 50;
            wifi_tick(s);
        }
    }
}

int main(void)
{
    static wifi_station_t s;
    uint8_t f[256];

    /* PBKDF2 spread over ticks: 8192 iterations at 64 per tick. */
    wifi_init(&s, &driver, &upper, NULL, me);
    CHECK(!wifi_connect(&s, (const uint8_t *)"Sumi", 4, "short"));
    CHECK(!wifi_connect(&s, (const uint8_t *)"", 0, "password"));
    CHECK(wifi_connect(&s, (const uint8_t *)"Sumi", 4, "password"));
    unsigned ticks = 0;
    while (s.state == WIFI_DERIVING && ticks < 1000) {
        wifi_tick(&s);
        ++ticks;
    }
    CHECK_EQ(ticks, 8192 / 64);
    CHECK_EQ(s.state, WIFI_SCANNING);

    /* A failing random source ends the attempt instead of using a fixed SNonce. */
    random_fails = true;
    join(&s, true);
    CHECK_EQ(s.state, WIFI_WAITING);
    random_fails = false;
    clock_ms += 1000;
    wifi_tick(&s);
    join(&s, true);
    CHECK_EQ(s.state, WIFI_HANDSHAKE);
    noise(&s, 20000);
    CHECK(s.state != WIFI_CONNECTED);
    CHECK_EQ(installs, 0);

    /* Open network with keys offloaded to the driver. */
    offload = true;
    wifi_connect(&s, (const uint8_t *)"Sumi", 4, NULL);
    join(&s, false);
    CHECK_EQ(s.state, WIFI_CONNECTED);
    uint8_t ether[60] = {0};
    memcpy(ether, ap, 6);
    memcpy(ether + 6, me, 6);
    ether[12] = 8;
    unsigned before = sent;
    CHECK(wifi_send(&s, ether, sizeof ether));
    CHECK_EQ(sent, before + 1);
    CHECK_EQ(last[1], WIFI_TO_DS);
    CHECK(!wifi_send(&s, ether, 13));
    noise(&s, 20000);

    /* Beacon loss while connected. */
    wifi_connect(&s, (const uint8_t *)"Sumi", 4, NULL);
    join(&s, false);
    CHECK_EQ(s.state, WIFI_CONNECTED);
    clock_ms += 9000;
    wifi_receive(&s, f, beacon(f, false), -50, 6);
    clock_ms += 9000;
    wifi_tick(&s);
    CHECK_EQ(s.state, WIFI_CONNECTED);
    clock_ms += 1001;
    wifi_tick(&s);
    CHECK_EQ(s.state, WIFI_WAITING);

    /* Random input in every other state. */
    wifi_disconnect(&s);
    noise(&s, 2000);
    CHECK(wifi_scan(&s));
    CHECK(!wifi_scan(&s));
    noise(&s, 20000);
    wifi_connect(&s, (const uint8_t *)"Sumi", 4, NULL);
    for (unsigned i = 0; i < 40 && s.state == WIFI_SCANNING; ++i) {
        if (channel == 6)
            wifi_receive(&s, f, beacon(f, false), -50, 6);
        clock_ms += 121;
        wifi_tick(&s);
    }
    noise(&s, 20000);
    wifi_disconnect(&s);
    CHECK_EQ(s.state, WIFI_IDLE);
    CHECK(sizeof s < 8192);
    TEST_END();
}
