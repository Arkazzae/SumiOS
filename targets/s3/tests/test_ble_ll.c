/* The link layer: the sample data of Core Vol 6 Part C, and robustness
 * with a radio that reports anything. test_ble_air.py checks behaviour on
 * the air. Built without BLE_TRANSMIT, it checks only that nothing is
 * ever sent. */
#include "test.h"
#include "ble_core.h"
#include "../ble/crypto.h"
#include <string.h>

static ble_ll_t ll;
static core_t core;
static ble_radio_t radio;
static ble_host_t host;
static ble_controller_t controller;
static ble_system_t sys;
static uint64_t seed = 1;
static uint8_t fixed[12]; /* What the random source gives next, if set. */
static bool use_fixed, fail_random;

static uint32_t next(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (uint32_t)(seed >> 11);
}

static bool random_bytes(void *c, uint8_t *out, unsigned size)
{
    (void)c;
    if (fail_random)
        return false;
    for (unsigned i = 0; i < size; ++i)
        out[i] = use_fixed ? fixed[i % 12] : (uint8_t)next();
    return true;
}

static uint32_t milliseconds(void *c)
{
    (void)c;
    return core.clock / 1000;
}

static size_t load(void *c, uint8_t *data, size_t capacity)
{
    (void)c;
    (void)data;
    (void)capacity;
    return 0;
}

static bool save(void *c, const uint8_t *data, size_t size)
{
    (void)c;
    (void)data;
    (void)size;
    return true;
}

static void begin(void)
{
    core_init(&core, &ll, &radio, 50, 300);
    sys = (ble_system_t){.milliseconds = milliseconds, .random = random_bytes, .load = load, .save = save};
    ble_ll_init(&ll, &radio, &sys, &host, &controller);
    CHECK(ble_init(&host, &controller, &sys));
}

#if BLE_TRANSMIT
static unsigned hex(const char *text, uint8_t *out)
{
    unsigned n = 0, v;
    for (; *text; ++text)
        if (*text != ' ') {
            sscanf(text++, "%2x", &v);
            out[n++] = (uint8_t)v;
        }
    return n;
}

/* Bits in the order they are sent, as the specification prints them. */
static bool bits(const uint8_t *got, const char *want)
{
    unsigned i = 0;
    for (; *want; ++want)
        if (*want != ' ') {
            if ((got[i / 8] >> (i % 8) & 1) != (unsigned)(*want - '0'))
                return false;
            ++i;
        }
    return i && i % 8 == 0;
}

static void channels(void)
{
    const uint8_t all[5] = {0xFF, 0xFF, 0xFF, 0xFF, 0x1F};
    /* 3.1 and 3.2. */
    static const uint8_t first[4] = {25, 20, 6, 21};
    for (unsigned i = 0; i < 4; ++i)
        CHECK_EQ(ble_channel_2(0x8E89BED6, (uint16_t)i, all), first[i]);
    const uint8_t nine[5] = {0x00, 0x06, 0xE0, 0x00, 0x1E};
    CHECK_EQ(ble_channel_count(nine), 9);
    CHECK_EQ(ble_channel_2(0x8E89BED6, 6, nine), 23);
    CHECK_EQ(ble_channel_2(0x8E89BED6, 7, nine), 9);
    CHECK_EQ(ble_channel_2(0x8E89BED6, 8, nine), 34);
    /* The example of Part B 5.1.2: hop 10, channel 11 leaves at event 100. */
    const uint8_t without_11[5] = {0xFF, 0xF7, 0xFF, 0xFF, 0x1F};
    unsigned unmapped = 0;
    for (unsigned event = 0; event <= 101; ++event) {
        unmapped = (unmapped + 10) % 37;
        uint8_t c = ble_channel_1((uint8_t)unmapped, event < 100 ? all : without_11);
        if (event >= 99)
            CHECK_EQ(c, event == 99 ? 1 : event == 100 ? 12 : 21);
    }
    /* Never an unused channel, and every used one in time. */
    for (unsigned round = 0; round < 2000; ++round) {
        uint8_t map[5];
        for (unsigned i = 0; i < 5; ++i)
            map[i] = (uint8_t)(next() & (round % 2 ? next() : 0xFF));
        map[4] &= 0x1F;
        if (ble_channel_count(map) < 2)
            continue;
        uint32_t access = next() ^ next() << 11;
        uint8_t seen[5] = {0};
        for (unsigned i = 0; i < 500; ++i) {
            uint8_t c = ble_channel_2(access, (uint16_t)i, map), d = ble_channel_1(i % 37, map);
            CHECK(c < 37 && map[c / 8] >> (c % 8) & 1);
            CHECK(d < 37 && map[d / 8] >> (d % 8) & 1);
            seen[c / 8] |= (uint8_t)(1 << (c % 8));
        }
        CHECK(ble_channel_count(seen) + 3 >= ble_channel_count(map));
    }
}

/* The model of the core, which every other test relies on. */
static void packets(void)
{
    static const struct {
        uint8_t channel;
        const char *bits;
    } WHITE[] = {
        {0, "00000010 01001101 00111101 11000011 11111000 11101100 01010010 11111010"},
        {9, "10000011 01101011 10100011 00100010 00000100 10011010 01111011 10000111"},
        {22, "01100110 00001101 10101110 10001100 10001000 00010010 01101001 11101110"},
        {36, "00100010 00000100 10011010 01111011 10000111 11110001 11011000 10100101"},
        {37, "10110001 01001011 11101010 10000101 10111100 11100101 01100110 00001101"},
        {39, "11111000 11101100 01010010 11111010 10100001 01101111 00111001 01011001"},
    };
    for (unsigned i = 0; i < sizeof WHITE / sizeof WHITE[0]; ++i) {
        uint8_t zero[8] = {0};
        core_whiten(WHITE[i].channel, zero, 8);
        CHECK(bits(zero, WHITE[i].bits));
    }
    uint8_t pdu[40], crc[3];
    unsigned n = hex("00 03 42 4C 45", pdu); /* 2.1 */
    core_crc(0x555555, pdu, n, crc);
    CHECK(!memcmp(crc, "\x29\x0A\xCE", 3));
    core_packet_t p;
    n = hex("42 09 A6 A5 A4 A3 A2 C1 01 02 03", pdu); /* 4.2.1 */
    core_frame(&p, 0x8E89BED6, 0x555555, 38, pdu, n);
    CHECK(p.size == 4 + n + 3 &&
          bits(p.bytes, "01101011 01111101 10010001 01110001 00101001 00110011 01000111 10100001 "
                        "10111111 10111110 11000010 01110010 01011000 11100101 00110101 11110111 "
                        "11110011 10100101"));
    n = hex("16 05 01 02 03 04 05", pdu); /* 4.3.1 */
    core_frame(&p, 0xAA08192B, 0xC4C181, 16, pdu, n);
    CHECK(bits(p.bytes, "11010100 10011000 00010000 01010101 01100011 11011001 01001010 10001100 "
                        "11011011 01111101 10111001 10110010 00101111 10011000"));
}

/* 1.2, by the cipher alone. */
static const char KEY[] = "99AD1B5226A37E3E058E3B8E27C2C666", IV[] = "24ABDCBABEBAAFDE";

static void sealed(uint64_t counter, bool central, uint8_t header, const char *plain, const char *want)
{
    uint8_t key[16], iv[8], data[40], expected[40];
    hex(KEY, key);
    hex(IV, iv);
    unsigned n = hex(plain, data);
    hex(want, expected);
    ble_ccm_seal(key, iv, counter, central, header, data, n, data + n);
    CHECK(!memcmp(data, expected, n + 4));
    /* NESN, SN and MD may differ, nothing else. */
    CHECK(ble_ccm_open(key, iv, counter, central, header ^ 0x1C, data, n, data + n));
    hex(plain, expected);
    CHECK(!memcmp(data, expected, n));
    for (unsigned bit = 0; bit < 8 * (n + 4); ++bit) {
        hex(want, data);
        data[bit / 8] ^= (uint8_t)(1 << (bit % 8));
        CHECK(!ble_ccm_open(key, iv, counter, central, header, data, n, data + n));
    }
    hex(want, data);
    CHECK(!ble_ccm_open(key, iv, counter + 1, central, header, data, n, data + n));
    hex(want, data);
    CHECK(!ble_ccm_open(key, iv, counter, !central, header, data, n, data + n));
    hex(want, data);
    CHECK(!ble_ccm_open(key, iv, counter, central, header ^ 1, data, n, data + n));
}

static const char DATA_1[] = "1700636465666768696A6B6C6D6E6F7071313233343536373839 30";
static const char SEALED_1[] = "7A70D66415226DF26B17839A060405596BD6564F796B5B9CE6FF32F75A6D33";
static const char DATA_2[] = "17003736353433323130414243444546474849 4A4B4C4D4E4F5051";
static const char SEALED_2[] = "F38881E7BD94C9C369B9A66846DD4786AA8C39CE540D0DAE3ADCDF89B96088";

static void cipher(void)
{
    sealed(0, true, 0x0F, "06", "9FCDA7F448");
    sealed(0, false, 0x07, "06", "A34C13A415");
    sealed(1, true, 0x0E, DATA_1, SEALED_1);
    sealed(1, false, 0x06, DATA_2, SEALED_2);
}

/* 1, through the link layer: a connection whose random halves, LTK and
 * PDUs are the sample's, checked as they go over the air. */
static uint8_t central_sn, central_nesn;

/* One connection event with one PDU of the central's, already encrypted
 * if it should be. The answer, without its CRC, is in `answer`. */
static unsigned event(uint8_t llid, const uint8_t *data, unsigned size, uint8_t *answer)
{
    CHECK(core.event && core.event->kind == BLE_RADIO_CONNECTION);
    core_packet_t in, out;
    uint8_t pdu[2 + 255] = {(uint8_t)(llid | central_nesn << 2 | central_sn << 3), (uint8_t)size};
    if (size)
        memcpy(pdu + 2, data, size);
    CHECK(!core_begin(&core, &out));
    core_frame(&in, core.event->access, core.event->crc_init, core.event->channel, pdu, 2 + size);
    in.time = core.event->start + core.event->window / 2;
    CHECK(core_receive(&core, &in, &out));
    uint8_t channel = core.event->channel;
    core_end(&core);
    ble_ll_poll(&ll);
    ble_poll(&host);
    memcpy(answer, out.bytes + 4, out.size - 4u);
    core_whiten(channel, answer, out.size - 4u);
    central_sn ^= 1;
    if ((answer[0] >> 3 & 1) == central_nesn)
        central_nesn ^= 1;
    return answer[1];
}

static void sample_connection(void)
{
    begin();
    CHECK(ble_on(&host));
    uint8_t peer[6] = {1, 2, 3, 4, 5, 0xC6}, answer[300], data[64];
    /* A legacy bond with the sample's LTK, Rand and EDIV. */
    ble_bond_t *b = &host.bonds[0];
    host.count = 1;
    b->peer.type = 1;
    memcpy(b->peer.address, peer, 6);
    b->flags = 2;
    b->key_size = 16;
    hex("BF01FB9D4EF3BC36D874F5394138684C", b->ltk);
    hex("9078563412EFCDAB", b->rand);
    b->ediv = 0x2474;

    core_packet_t in, out;
    CHECK(core_begin(&core, &out));
    uint8_t connect[36] = {0xC5, 34};
    memcpy(connect + 2, peer, 6);
    memcpy(connect + 8, host.identity.address, 6);
    hex("2B1908AA 81C1C4 02 0000 1800 0000 6400 FFFFFFFF1F E9", connect + 14);
    core_frame(&in, 0x8E89BED6, 0x555555, 37, connect, sizeof connect);
    in.time = core.earliest;
    CHECK(!core_receive(&core, &in, &out));
    core_end(&core);
    ble_ll_poll(&ll);
    CHECK(host.link.up && host.link.bond == 0);
    central_sn = central_nesn = 0;

    CHECK_EQ(event(1, NULL, 0, answer), 6); /* The Security Request. */
    use_fixed = true;
    hex("7968574635241302 BEBAAFDE", fixed);
    unsigned n = hex("03 9078563412EFCDAB 7424 1302F1E0DFCEBDAC 24ABDCBA", data);
    event(3, data, n, answer);
    use_fixed = false;
    CHECK_EQ(event(1, NULL, 0, answer), 13);
    hex("04 7968574635241302 BEBAAFDE", data);
    CHECK(!memcmp(answer + 2, data, 13));
    CHECK(event(1, NULL, 0, answer) == 1 && answer[2] == 0x05); /* In the clear. */
    hex(KEY, data);
    CHECK(!memcmp(ll.link.key, data, 16));
    hex(IV, data);
    CHECK(!memcmp(ll.link.iv, data, 8));
    hex("9FCDA7F448", data);
    event(3, data, 5, answer);
    CHECK(host.link.online);
    CHECK_EQ(event(1, NULL, 0, answer), 5);
    hex("A34C13A415", data);
    CHECK((answer[0] & 3) == 3 && !memcmp(answer + 2, data, 5));
    n = hex(DATA_2, data);
    CHECK(controller.acl_send(controller.context, BLE_LL_HANDLE, BLE_ACL_FIRST, data, (uint16_t)n));
    n = hex(SEALED_1, data);
    CHECK_EQ(event(2, data, n, answer), 31);
    hex(SEALED_2, data);
    CHECK((answer[0] & 3) == 2 && !memcmp(answer + 2, data, 31));
    hex(DATA_1, data);
    CHECK(!memcmp(host.link.rx, data, 27)); /* A whole PDU on a channel nobody has. */
    ble_off(&host);
    for (unsigned i = 0; i < 400 && core.event; ++i) {
        core_miss(&core);
        ble_ll_poll(&ll);
    }
    static const uint8_t none[16];
    CHECK(!host.link.up && !memcmp(ll.link.key, none, 16) && !memcmp(ll.diversifier, none, 16));
}

/* Commands a controller must refuse. */
static void refusals(void)
{
    begin();
    void *c = controller.context;
    ble_advertising_t p = {.interval_min = 48, .interval_max = 80, .own_type = 1, .channel_map = 7};
    uint8_t data[40] = {0}, address[6] = {1, 2, 3, 4, 5, 0xC6};
    CHECK(!controller.set_advertising_enable(c, true)); /* No address, no parameters. */
    CHECK(controller.set_random_address(c, address));
    CHECK(!controller.set_advertising_enable(c, true));
    static const ble_advertising_t BAD[] = {
        {48, 80, 1, 1, 7, 0}, {48, 80, 0, 0, 7, 0}, {48, 80, 0, 1, 0, 0}, {48, 80, 0, 1, 7, 1},
        {31, 80, 0, 1, 7, 0}, {80, 48, 0, 1, 7, 0}, {0x4001, 0x4001, 0, 1, 7, 0},
    };
    for (unsigned i = 0; i < sizeof BAD / sizeof BAD[0]; ++i)
        CHECK(!controller.set_advertising_parameters(c, &BAD[i]));
    p.channel_map = 2;
    CHECK(controller.set_advertising_parameters(c, &p));
    CHECK(!controller.set_advertising_data(c, data, 32));
    CHECK(controller.set_advertising_data(c, data, 31));
    fail_random = true;
    CHECK(!controller.set_advertising_enable(c, true));
    fail_random = false;
    CHECK(controller.set_advertising_enable(c, true));
    CHECK(!controller.set_advertising_enable(c, true));
    for (unsigned i = 0; i < 5; ++i) {
        CHECK(core.event && core.event->channel == 38);
        core_miss(&core);
    }
    CHECK(!controller.set_advertising_data(c, data, 3));
    CHECK(!controller.set_advertising_parameters(c, &p));
    CHECK(!controller.acl_send(c, BLE_LL_HANDLE, BLE_ACL_FIRST, data, 5));
    CHECK(!controller.disconnect(c, BLE_LL_HANDLE, 0x13));
    CHECK(!controller.ltk_reply(c, BLE_LL_HANDLE, NULL));
    CHECK(controller.set_advertising_enable(c, false));
    CHECK(!core.event);
}

/* What must hold whenever the interrupt or the task has finished. */
static void invariants(void)
{
    CHECK(!core.locked);
    CHECK(ll.state != 3 || core.notified); /* The task has to hear of it. */
    if (ll.state == 0 || ll.state == 3)
        CHECK(!core.event);
    else
        CHECK(core.event == &ll.event);
    CHECK(ll.queued <= BLE_RADIO_TX && ll.fixed <= ll.queued);
    unsigned seen = 0;
    for (unsigned i = 0; i < ll.queued; ++i) {
        CHECK(ll.order[i] < BLE_RADIO_TX && !(seen >> ll.order[i] & 1));
        seen |= 1u << ll.order[i];
    }
    CHECK(seen == ll.busy || ll.state != 2);
    CHECK((uint8_t)(ll.filled - ll.taken) <= BLE_RADIO_RX);
    CHECK((uint8_t)(ll.parsed - ll.taken) <= (uint8_t)(ll.filled - ll.taken));
    /* A PDU longer than its buffer never gets to the host. */
    for (uint8_t i = ll.taken; i != ll.parsed; ++i)
        CHECK(ll.air.rx[i % BLE_RADIO_RX][1] <= BLE_RADIO_OCTETS);
    const ble_radio_event_t *e = core.event;
    if (!e || core.running)
        return;
    if (ll.state == 2) {
        /* An instant is never passed over, also when the radio was late. */
        CHECK(!ll.pending || (uint16_t)(ll.instant - ll.counter - 1) < 32767);
        /* 4.5.1: no latency before the first acknowledgement. */
        CHECK(!ll.ahead || (ll.confirmed && ll.heard && ll.ahead <= ll.latency));
    }
    CHECK(e->tx_count <= BLE_RADIO_TX && e->rx_count <= BLE_RADIO_RX);
    /* One octet at each end of every buffer: ASan does not see inside ll. */
    for (unsigned i = 0; i < e->tx_count; ++i) {
        const uint8_t *p = e->tx[i];
        CHECK(p >= (uint8_t *)&ll.air && p + 2 + p[1] <= (uint8_t *)(&ll.air + 1));
        CHECK(p[1] && p[1] <= (e->kind == BLE_RADIO_ADVERTISE ? 37 : 27));
    }
    for (unsigned i = 0; i < e->rx_count; ++i)
        CHECK((size_t)(e->rx[i] - ll.air.rx[0]) % BLE_RADIO_SLOT == 0 &&
              (size_t)(e->rx[i] - ll.air.rx[0]) < sizeof ll.air.rx);
    if (e->kind == BLE_RADIO_CONNECTION) {
        CHECK(e->channel < 37 && ll.map[e->channel / 8] >> (e->channel % 8) & 1);
        CHECK(e->window >= 32 && e->window < 2 * ll.interval_us + 10000);
        CHECK(e->limit < ll.interval_us && e->limit > 6000);
    } else {
        CHECK(e->channel >= 37 && e->channel < 40);
    }
}

static void random_pdu(uint8_t *slot)
{
    static const uint8_t SIZES[] = {12, 8, 2, 23, 13, 1, 1, 2, 9, 9, 1, 1, 6, 2, 9, 24, 24, 3, 1, 1, 9, 9, 3, 3, 5};
    unsigned pick = next() % 8;
    for (unsigned i = 0; i < BLE_RADIO_SLOT; ++i)
        slot[i] = (uint8_t)next();
    if (pick < 6) {
        uint8_t op = next() % sizeof SIZES;
        /* Mostly the PDU that an encryption procedure waits for. */
        if (next() % 4)
            op = ll.encryption == 6 ? 6 : ll.encryption == 7 ? 0x0B : ll.encryption == 8 ? 3 : op;
        slot[0] = 3;
        slot[1] = SIZES[op];
        slot[2] = op;
        if (op == 2 && next() % 4)
            slot[2] = 0x12;
        if (op < 2 && next() % 4) {
            /* A change that is allowed, near the present. */
            uint16_t at = (uint16_t)(ll.counter + next() % 12);
            uint8_t *d = slot + 3;
            if (op == 0) {
                static const uint8_t GOOD[9] = {2, 3, 0, 24, 0, 1, 0, 0x90, 1};
                memcpy(d, GOOD, 9);
                d[3] = (uint8_t)(6 + next() % 100);
                d += 9;
            } else {
                d[0] |= 3;
                d += 5;
            }
            d[0] = (uint8_t)at;
            d[1] = (uint8_t)(at >> 8);
        }
    } else if (pick == 6) {
        slot[0] = (uint8_t)(1 + next() % 2);
        slot[1] = (uint8_t)(next() % (BLE_RADIO_OCTETS + 1));
    } /* Else anything, also a length past the buffer. */
}

static void connect_random(void)
{
    uint8_t *p = ll.air.rx[0];
    for (unsigned i = 0; i < BLE_RADIO_SLOT; ++i)
        p[i] = (uint8_t)next();
    p[0] = (uint8_t)(0xC5 | (next() & 0x20));
    p[1] = 34;
    memcpy(p + 8, ll.address, 6);
    hex("02 0000 1800 0400 9001 FFFFFFFF1F E9", p + 21);
    p[35] = (uint8_t)(0xE0 | (5 + next() % 12));
    if (next() % 4 == 0)
        p[2 + next() % 34] = (uint8_t)next();
}

/* The host knows no key here. Answer for it, now or some rounds later. */
static bool (*real_reply)(void *, uint16_t, const uint8_t *);
static bool random_reply(void *context, uint16_t handle, const uint8_t *key)
{
    uint8_t made[16];
    (void)key;
    for (unsigned i = 0; i < 16; ++i)
        made[i] = (uint8_t)next();
    unsigned pick = next() % 8;
    return pick < 2 || real_reply(context, handle, pick < 7 ? made : NULL);
}

static void fuzz(void)
{
    unsigned links = 0, ends[256] = {0}, encrypted = 0;
    int failures = test_failures;
    bool deaf = false; /* The peer never comes to the first event. */
    begin();
    real_reply = controller.ltk_reply;
    controller.ltk_reply = random_reply;
    CHECK(ble_on(&host));
    core.clock = 0xF0000000; /* Wraps on the way. */
    for (unsigned round = 0; round < 600000; ++round) {
        unsigned pick = next() % 32;
        if (core.event && pick < 24) {
            const ble_radio_event_t *e = core.event;
            uint8_t before = ll.state;
            if (pick == 0) {
                core.clock = e->start - next() % 300;
                core_miss(&core);
            } else {
                core.clock = e->start;
                core.running = true;
                ble_radio_result_t *r = &core.result;
                memset(r, 0, sizeof *r);
                r->time = e->start + e->window / 2;
                core.clock += e->window + 500 + (next() % 64 ? 0 : next() % 5000000);
                r->synced = pick > 2 && !deaf;
                r->valid = r->synced && pick > 3;
                if (e->kind == BLE_RADIO_ADVERTISE) {
                    if (next() % 4 == 0) {
                        connect_random();
                        r->received = 1;
                    }
                } else if (r->valid) {
                    r->confirmed = next() % 2;
                    r->acked = (uint8_t)(next() % (e->tx_count + 1u));
                    r->received = (uint8_t)(next() % 3 ? 0 : next() % (e->rx_count + 1u));
                    for (unsigned i = 0; i < r->received; ++i)
                        random_pdu(e->rx[i]);
                    r->mic_failed = next() % 500 == 0;
                    if (next() % 16 == 0) { /* Every buffer was full. */
                        r->synced = false;
                        r->received = 0;
                    }
                    if (next() % 1000 == 0) { /* A broken driver. */
                        r->acked = (uint8_t)next();
                        r->received = (uint8_t)next();
                        r->synced = next() % 2;
                        r->valid = next() % 2;
                    }
                }
                core_end(&core);
            }
            if (before == 1 && ll.state == 2) {
                links++;
                deaf = next() % 16 == 0;
            }
            if (before == 2 && ll.state == 3)
                ends[ll.reason]++;
            encrypted += ll.encryption == 1 && before == 2;
        } else if (pick < 26 || !core.event) {
            core.notified = 0;
            ble_ll_poll(&ll);
            ble_poll(&host);
            if (!core.event) {
                fail_random = false; /* Without it nothing is advertised. */
                ble_off(&host);
                ble_on(&host);
                ble_pair(&host); /* Else a stranger is sent away at once. */
                core.clock += 2000;
            }
        } else if (pick < 28) {
            uint8_t data[27] = {4, 0, 4, 0};
            unsigned n = 1 + next() % 27;
            if (host.in_flight < BLE_LL_DATA &&
                controller.acl_send(&ll, BLE_LL_HANDLE, next() % 2, data, (uint16_t)n))
                host.in_flight++;
        } else if (pick < 30) {
            random_reply(&ll, BLE_LL_HANDLE, NULL);
        } else if (pick == 30 && next() % 16 == 0) {
            controller.disconnect(&ll, BLE_LL_HANDLE, 0x13);
        } else if (pick == 31 && next() % 64 == 0) {
            fail_random = !fail_random;
        }
        invariants();
        if (test_failures > failures) {
            printf("round %u\n", round);
            break;
        }
    }
    fail_random = false;
    /* The random PDUs reach every way a link can end. */
    static const uint8_t WANT[] = {0x08, 0x16, 0x1E, 0x28, 0x2A, 0x3D, 0x3E};
    for (unsigned i = 0; i < sizeof WANT; ++i) {
        if (!ends[WANT[i]])
            printf("no link ended with 0x%02x\n", WANT[i]);
        CHECK(ends[WANT[i]]);
    }
    printf("fuzz: %u links, %u events encrypted\n", links, encrypted);
    CHECK(links > 1000);
    CHECK(encrypted > 100);
}

int main(void)
{
    channels();
    packets();
    cipher();
    sample_connection();
    refusals();
    fuzz();
    TEST_END();
}
#else
int main(void)
{
    begin();
    CHECK(!controller.set_advertising_enable(controller.context, true));
    ble_on(&host);
    ble_pair(&host);
    for (unsigned i = 0; i < 100; ++i) {
        core.clock += 1000000;
        ble_ll_poll(&ll);
        ble_poll(&host);
        CHECK(!core.event);
    }
    CHECK(!host.advertising);
    TEST_END();
}
#endif
