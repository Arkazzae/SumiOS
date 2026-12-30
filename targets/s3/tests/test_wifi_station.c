/* The station with a scripted driver: hardware key offload, malformed
 * and random frames in every state, and the PBKDF2 split over ticks. */
#include "test.h"
#include "../wifi/station.h"
#include "../wifi/wpa3.h"
#include <string.h>

static const uint8_t ap[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t me[6] = {0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0xee};
static uint32_t clock_ms;
static unsigned sent, delivered, installs, channel;
static bool offload, random_fails;
static uint8_t last[WIFI_FRAME_MAX];
static unsigned last_size;

static bool send_frame(void *c, const uint8_t *f, unsigned n, bool encrypt)
{
    (void)c;
    /* Only a station with a hardware key asks for encryption. */
    CHECK(!encrypt || offload);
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
            wifi_receive(s, f, beacon(f, rsn), -50, 6, false);
        clock_ms += 121;
        wifi_tick(s);
    }
    CHECK_EQ(s->state, WIFI_AUTHENTICATING);
    wifi_receive(s, f, mgmt(f, WIFI_AUTH, "\0\0\2\0\0\0", 6), -50, 6, false);
    CHECK_EQ(s->state, WIFI_ASSOCIATING);
    wifi_receive(s, f, mgmt(f, WIFI_ASSOC_RESPONSE, "\x11\0\0\0\1\xc0", 6), -50, 6, false);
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
                                    WIFI_DISASSOC, WIFI_AUTH, WIFI_ASSOC_RESPONSE, WIFI_ACTION, 0x48};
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
            if (f[0] == WIFI_AUTH && n >= 34) {
                /* SAE with likely numbers, so the random part gets further. */
                static const uint8_t status[] = {0, 76, 126, 15};
                memcpy(f + 24, "\3\0\1\0\0\0\x13\0\xff", 9);
                f[26] += next() & 1;
                f[28] = status[next() & 3];
                if (n > 128 && next() & 1)
                    n = 128;
            }
            if (f[0] == WIFI_DEAUTH && r % 8)
                continue;
        }
        uint8_t *copy = malloc(n ? n : 1);
        memcpy(copy, f, n);
        wifi_receive(s, copy, n, -60, 6, next() & 1);
        free(copy);
        if (r % 16 == 0) {
            clock_ms += next() % 50;
            wifi_tick(s);
        }
    }
}

/* Calls a parser on an exact-size heap copy so ASan sees any overread. */
static wifi_eapol_result_t eapol_copy(wifi_supplicant_t *p, const uint8_t *in, unsigned n)
{
    uint8_t *copy = malloc(n ? n : 1), out[WIFI_EAPOL_MAX];
    memcpy(copy, in, n);
    unsigned size = 0;
    wifi_eapol_result_t r = wifi_eapol_input(p, copy, n, out, sizeof out, &size);
    CHECK(size <= sizeof out);
    free(copy);
    return r;
}

/* An EAPOL-Key frame with a valid MIC around the given key data. */
static unsigned key_frame(uint8_t *f, unsigned info, uint64_t replay, const uint8_t *anonce,
                          const uint8_t *ptk, const uint8_t *data, unsigned size, bool wrap,
                          uint64_t rsc)
{
    memset(f, 0, 99);
    for (unsigned i = 0; i < 6; ++i)
        f[65 + i] = rsc >> 8 * i;
    f[0] = 2;
    f[1] = 3;
    f[4] = 2;
    f[5] = info >> 8;
    f[6] = info;
    for (unsigned i = 0; i < 8; ++i)
        f[9 + i] = replay >> (56 - 8 * i);
    if (anonce)
        memcpy(f + 17, anonce, 32);
    unsigned n = size;
    if (wrap) {
        wifi_wrap(ptk + 16, data, size, f + 99);
        n += 8;
    } else if (size) {
        memcpy(f + 99, data, size);
    }
    f[97] = n >> 8;
    f[98] = n;
    f[2] = (95 + n) >> 8;
    f[3] = 95 + n;
    if (ptk && !(info & WIFI_KEY_VERSION)) {
        wifi_cmac_t c;
        wifi_cmac_begin(&c, ptk);
        wifi_cmac_add(&c, f, 99 + n);
        wifi_cmac_end(&c, f + 81);
    } else if (ptk) {
        uint8_t mic[20];
        wifi_hmac(ptk, 16, f, 99 + n, mic);
        memcpy(f + 81, mic, 16);
    }
    return 99 + n;
}

static void supplicant_fuzz(void)
{
    static const uint8_t pmk[32] = {1, 2, 3}, snonce[32] = {9}, anonce[32] = {7};
    uint8_t f[600], data[264], ptk[48];
    wifi_supplicant_t p;
    wifi_supplicant_begin(&p, pmk, ap, me, wifi_rsn_element, sizeof wifi_rsn_element, snonce);
    wifi_ptk(pmk, ap, me, anonce, snonce, ptk);
    enum { M1 = 2 | WIFI_KEY_PAIRWISE | WIFI_KEY_ACK,
           M3 = M1 | WIFI_KEY_INSTALL | WIFI_KEY_MIC | WIFI_KEY_SECURE | WIFI_KEY_ENCRYPTED,
           G1 = 2 | WIFI_KEY_ACK | WIFI_KEY_MIC | WIFI_KEY_SECURE | WIFI_KEY_ENCRYPTED };
    uint64_t replay = 1;
    CHECK_EQ(eapol_copy(&p, f, key_frame(f, M1, replay, anonce, NULL, NULL, 0, false, 0)),
             WIFI_EAPOL_REPLY);

    /* Message 3 with random but well-wrapped key data and a valid MIC:
     * the key data parser sees arbitrary element sequences. */
    for (unsigned round = 0; round < 20000; ++round) {
        unsigned size = 16 + 8 * (next() % 31);
        for (unsigned i = 0; i < size; ++i)
            data[i] = next();
        if (round & 1) {
            /* Plausible elements with random lengths. */
            unsigned at = 0;
            while (at + 2 <= size) {
                unsigned len = next() % 40;
                data[at] = next() & 1 ? 0xdd : 48;
                data[at + 1] = len;
                if (data[at] == 0xdd && at + 6 <= size)
                    memcpy(data + at + 2, "\x00\x0f\xac\x01", 4);
                at += 2 + len;
            }
        }
        CHECK(eapol_copy(&p, f, key_frame(f, M3, ++replay, anonce, ptk, data, size, true, 0)) !=
              WIFI_EAPOL_PAIRWISE);
    }
    CHECK(!p.installed);

    /* A valid message 3, then random group messages. */
    unsigned n = 0;
    memcpy(data, wifi_rsn_element, sizeof wifi_rsn_element);
    n = sizeof wifi_rsn_element;
    memcpy(data + n, "\xdd\x16\x00\x0f\xac\x01\x01\x00", 8);
    memset(data + n + 8, 0x33, 16);
    n += 24;
    data[n++] = 0xdd;
    while (n % 8)
        data[n++] = 0;
    CHECK_EQ(eapol_copy(&p, f, key_frame(f, M3, ++replay, anonce, ptk, data, n, true, 0)),
             WIFI_EAPOL_PAIRWISE);
    CHECK(p.installed && p.gtk_id == 1);

    /* Group rekey with the GTK in use: nothing to install, and the RSC
     * stays the one the key was installed with. */
    static const uint8_t zero_rsc[6];
    memcpy(data, "\xdd\x16\x00\x0f\xac\x01\x01\x00", 8);
    memset(data + 8, 0x33, 16);
    CHECK_EQ(eapol_copy(&p, f, key_frame(f, G1, ++replay, NULL, ptk, data, 24, true, 9)),
             WIFI_EAPOL_AGAIN);
    CHECK(!memcmp(p.gtk_rsc, zero_rsc, 6));
    /* A new GTK takes the RSC of its message. */
    memset(data + 8, 0x44, 16);
    CHECK_EQ(eapol_copy(&p, f, key_frame(f, G1, ++replay, NULL, ptk, data, 24, true, 9)),
             WIFI_EAPOL_GROUP);
    CHECK(p.gtk_rsc[0] == 9 && p.gtk[0] == 0x44);
    for (unsigned round = 0; round < 20000; ++round) {
        unsigned size = 16 + 8 * (next() % 20);
        for (unsigned i = 0; i < size; ++i)
            data[i] = next();
        if (round & 1) {
            memcpy(data, "\xdd\x16\x00\x0f\xac\x01", 6);
            data[1] = next() % 48;
        }
        wifi_eapol_result_t r = eapol_copy(&p, f, key_frame(f, G1, ++replay, NULL, ptk, data, size,
                                                            true, 0));
        CHECK(r == WIFI_EAPOL_IGNORED || r == WIFI_EAPOL_GROUP || r == WIFI_EAPOL_AGAIN);
    }

    /* Raw noise and truncations of a valid frame. */
    n = key_frame(f, G1, ++replay, NULL, ptk, data, 24, true, 0);
    for (unsigned len = 0; len <= n; ++len)
        eapol_copy(&p, f, len);
    for (unsigned round = 0; round < 50000; ++round) {
        unsigned len = next() % 400;
        for (unsigned i = 0; i < len; ++i)
            f[i] = next();
        if (round & 1 && len > 8) {
            f[1] = 3;
            f[4] = 2;
        }
        eapol_copy(&p, f, len);
    }

    /* CCMP on exact-size copies, including frames shaped like data. */
    wifi_key_t k;
    wifi_key_set(&k, ptk + 32, 0, NULL);
    for (unsigned round = 0; round < 50000; ++round) {
        unsigned len = next() % 120;
        uint8_t *copy = malloc(len ? len : 1);
        for (unsigned i = 0; i < len; ++i)
            copy[i] = next();
        if (len >= 24 && round & 1) {
            copy[0] = round & 2 ? WIFI_QOS_DATA : WIFI_DATA;
            copy[1] = WIFI_FROM_DS | WIFI_PROTECTED | (round & 4 ? WIFI_ORDER : 0);
            if (len > 27)
                copy[27] = 0x20;
        }
        int id = wifi_ccmp_key_id(copy, len);
        CHECK(id >= -1 && id <= 3);
        CHECK(wifi_ccmp_open(&k, copy, len) <= len);
        free(copy);
    }
}

/* The same for SAE: AES-CMAC, the IGTK and the RSN extension element. */
static void sae_fuzz(void)
{
    static const uint8_t pmk[32] = {1, 2, 3}, snonce[32] = {9}, anonce[32] = {7}, id[16] = {5};
    static const uint8_t rsnx[3] = {244, 1, 0x20};
    static const uint8_t good[] = "\xdd\x16\x00\x0f\xac\x01\x01\x00"
                                  "0123456789abcdef"
                                  "\xdd\x1c\x00\x0f\xac\x09\x04\x00\7\0\0\0\0\0"
                                  "fedcba9876543210";
    enum { M1 = WIFI_KEY_PAIRWISE | WIFI_KEY_ACK, GOOD = sizeof good - 1,
           M3 = M1 | WIFI_KEY_INSTALL | WIFI_KEY_MIC | WIFI_KEY_SECURE | WIFI_KEY_ENCRYPTED };
    uint8_t f[600], data[264], start[WIFI_RSN_MAX];
    wifi_supplicant_t p;
    unsigned at = sizeof wifi_rsn_element + 3, installed = 0;
    memcpy(start, wifi_rsn_element, sizeof wifi_rsn_element);
    memcpy(start + sizeof wifi_rsn_element, rsnx, 3);
    CHECK(!wifi_supplicant_sae(memset(&p, 0, sizeof p), id, true, rsnx, 3));
    uint64_t replay = 0;
    for (unsigned round = 0; round < 6000; ++round) {
        wifi_supplicant_begin(&p, pmk, ap, me, wifi_rsn_element, sizeof wifi_rsn_element, snonce);
        CHECK(wifi_supplicant_sae(&p, id, true, rsnx, 3));
        CHECK_EQ(eapol_copy(&p, f, key_frame(f, M1, ++replay, anonce, NULL, NULL, 0, false, 0)),
                 WIFI_EAPOL_REPLY);
        /* Valid key data with up to two octets changed, or cut short. */
        unsigned size = at + GOOD;
        memcpy(data, start, at);
        memcpy(data + at, good, GOOD);
        for (unsigned i = next() % 3; i; --i)
            data[next() % size] = next();
        if (next() % 4 == 0)
            size = at + next() % (GOOD + 1);
        bool whole = size == at + GOOD && !memcmp(data, start, at) && !memcmp(data + at, good, GOOD);
        if (size % 8)
            data[size++] = 0xdd;
        while (size % 8)
            data[size++] = 0;
        wifi_eapol_result_t r = eapol_copy(&p, f, key_frame(f, M3, ++replay, anonce, p.tptk, data,
                                                            size, true, 0));
        CHECK(!whole || r == WIFI_EAPOL_PAIRWISE);
        if (r == WIFI_EAPOL_PAIRWISE) {
            ++installed;
            CHECK(p.gtk_valid && p.igtk_valid && (p.igtk_id == 4 || p.igtk_id == 5));
            CHECK(!whole || (p.ipn == 7 && !memcmp(p.igtk, "fedcba9876543210", 16)));
        } else {
            CHECK(!p.installed && !p.igtk_valid);
        }
    }
    CHECK(installed > 1000);
}

/* A station that joins with SAE, against the same code as a peer. What the
 * access point computes itself is tested in test_wifi_wpa3.py. */
static void safe(wifi_station_t *s)
{
    static const uint8_t secret[64] = {1, [31] = 9, [32] = 2, [63] = 9};
    uint8_t f[256], body[200];
    wifi_sae_t peer;
    wifi_init(s, &driver, &upper, NULL, me);
    offload = false;
    for (unsigned round = 0; round < 4; ++round) {
        random_fails = !round;
        wifi_connect(s, (const uint8_t *)"Sumi", 4, "password");
        while (s->state == WIFI_DERIVING)
            wifi_tick(s);
        for (unsigned i = 0; i < 40 && s->state == WIFI_SCANNING; ++i) {
            unsigned n = beacon(f, true);
            f[n - 3] = 8;    /* SAE, */
            f[n - 2] = 0xc0; /* with protection */
            memcpy(f + n, "\xf4\1\x20", 3);
            if (channel == 6)
                wifi_receive(s, f, n + 3, -50, 6, false);
            clock_ms += 121;
            wifi_tick(s);
        }
        if (!round) {
            CHECK_EQ(s->state, WIFI_WAITING); /* no secrets without random numbers */
            continue;
        }
        CHECK_EQ(s->state, WIFI_SAE);
        if (round == 1)
            noise(s, 5000);
        if (s->state != WIFI_SAE)
            continue;
        while (s->sae.stage < WIFI_SAE_COMMITTED)
            wifi_tick(s);
        CHECK_EQ(s->sae.stage, WIFI_SAE_COMMITTED);
        if (round == 2) {
            noise(s, 20000);
            CHECK(s->state != WIFI_CONNECTED && s->sae.stage != WIFI_SAE_ACCEPTED);
            continue;
        }
        CHECK(wifi_sae_begin(&peer, "password", (const uint8_t *)"Sumi", 4, ap, me, true, secret));
        while (!wifi_sae_step(&peer, 65535))
            ;
        CHECK(wifi_sae_peer(&peer, last + 32));
        while (!wifi_sae_step(&peer, 65535))
            ;
        memcpy(body, "\3\0\1\0\x7e\0\x13\0", 8);
        memcpy(body + 8, peer.own, WIFI_SAE_COMMIT);
        /* A cut commit, from a copy of its exact size, is not read past its end. */
        unsigned whole = mgmt(f, WIFI_AUTH, (char *)body, 8 + WIFI_SAE_COMMIT);
        for (unsigned n = 0; n < whole; ++n) {
            uint8_t *copy = malloc(n + 1);
            memcpy(copy + 1, f, n);
            wifi_receive(s, copy + 1, n, -50, 6, false);
            free(copy);
            CHECK_EQ(s->sae.stage, WIFI_SAE_COMMITTED);
        }
        wifi_receive(s, f, whole, -50, 6, false);
        while (s->sae.stage != WIFI_SAE_CONFIRMED)
            wifi_tick(s);
        CHECK(wifi_sae_verify(&peer, last + 30));
        CHECK(!memcmp(peer.pmk, s->sae.pmk, 32));
        memcpy(body, "\3\0\2\0\0\0", 6);
        wifi_sae_confirm(&peer, body + 6);
        whole = mgmt(f, WIFI_AUTH, (char *)body, 6 + WIFI_SAE_CONFIRM);
        for (unsigned n = 0; n < whole; ++n) {
            uint8_t *copy = malloc(n + 1);
            memcpy(copy + 1, f, n);
            wifi_receive(s, copy + 1, n, -50, 6, false);
            free(copy);
            CHECK_EQ(s->state, WIFI_SAE);
        }
        noise(s, 20000);
        CHECK(s->state != WIFI_ASSOCIATING && s->state != WIFI_CONNECTED);
    }
    wifi_disconnect(s);
}

/* Sixteen stronger networks must not push the wanted one out of the table. */
static void crowded(wifi_station_t *s)
{
    uint8_t f[256];
    wifi_connect(s, (const uint8_t *)"Sumi", 4, NULL);
    for (unsigned i = 0; i < 40 && s->state == WIFI_SCANNING; ++i) {
        if (channel == 6) {
            for (unsigned j = 0; j < 20; ++j) {
                unsigned n = beacon(f, false);
                f[15] = f[21] = j;
                f[38] = 'a' + j;
                wifi_receive(s, f, n, -20, 6, false);
            }
            wifi_receive(s, f, beacon(f, false), -90, 6, false);
        }
        clock_ms += 121;
        wifi_tick(s);
    }
    CHECK_EQ(s->state, WIFI_AUTHENTICATING);
    CHECK(!memcmp(s->target.bss.bssid, ap, 6));
    CHECK_EQ(s->seen_count, 1);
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
    CHECK_EQ(delivered, 0);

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
    CHECK(last_size >= sizeof ether);
    CHECK_EQ(last[1], WIFI_TO_DS);
    CHECK(!wifi_send(&s, ether, 13));
    noise(&s, 20000);

    /* Beacon loss while connected. */
    wifi_connect(&s, (const uint8_t *)"Sumi", 4, NULL);
    join(&s, false);
    CHECK_EQ(s.state, WIFI_CONNECTED);
    clock_ms += 9000;
    wifi_receive(&s, f, beacon(f, false), -50, 6, false);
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
            wifi_receive(&s, f, beacon(f, false), -50, 6, false);
        clock_ms += 121;
        wifi_tick(&s);
    }
    noise(&s, 20000);
    wifi_disconnect(&s);
    CHECK_EQ(s.state, WIFI_IDLE);
    crowded(&s);
    wifi_disconnect(&s);
    supplicant_fuzz();
    sae_fuzz();
    safe(&s);
    CHECK(sizeof s < 8192);
    TEST_END();
}
