/* Robustness of the BLE host. Each layer gets random, truncated and
 * exact-size PDUs in every state of a pairing, and the host gets events,
 * API calls and time in random order. A snapshot of the host is taken in
 * each state and restored before every input, so each input meets that
 * state. The test central here reuses the host's crypto only to reach
 * the states; test_ble.py checks the crypto independently. Run under
 * ASan and UBSan; the checks are on invariants, not on replies. */
#include "test.h"
#include "../ble/crypto.h"
#include "../ble/p256.h"
#include "../ble/private.h"
#include <string.h>

enum { HANDLE = 0x40 };

static ble_host_t host;
static ble_controller_t controller;
static ble_system_t sys;
static uint32_t now;
static uint64_t seed = 1;
static uint8_t store[BLE_RECORD];
static size_t stored;
static bool fail_random, fail_save;
static unsigned outstanding, fragments;
static uint8_t last_ltk[16];
static bool ltk_given;
static uint8_t out[4096];
static unsigned out_size; /* Reassembled SMP from the host, last PDU only. */
static uint8_t smp_out[80];
static unsigned smp_size;

static uint32_t next(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (uint32_t)(seed >> 11);
}

static void fill(uint8_t *p, unsigned n)
{
    while (n--)
        *p++ = (uint8_t)next();
}

static bool acl_send(void *c, uint16_t handle, uint8_t boundary, const uint8_t *data, uint16_t size)
{
    (void)c;
    CHECK(handle == host.link.handle);
    CHECK(size > 0 && size <= controller.acl_size);
    outstanding++;
    fragments++;
    CHECK(outstanding <= controller.acl_count);
    if (boundary == BLE_ACL_FIRST)
        out_size = 0;
    if (out_size + size <= sizeof out) {
        memcpy(out + out_size, data, size);
        out_size += size;
    }
    if (out_size >= 4 && out_size == 4u + (out[0] | out[1] << 8) && (out[2] | out[3] << 8) == 6 &&
        out_size - 4 <= sizeof smp_out) {
        memcpy(smp_out, out + 4, out_size - 4);
        smp_size = out_size - 4;
    }
    return true;
}

static bool yes(void *c)
{
    (void)c;
    return true;
}
static bool address(void *c, const uint8_t a[6])
{
    (void)c;
    (void)a;
    return true;
}
static bool parameters(void *c, const ble_advertising_t *p)
{
    (void)c;
    (void)p;
    return true;
}
static bool data(void *c, const uint8_t *d, uint8_t size)
{
    (void)c;
    CHECK(size <= 31 && (!size || d));
    return true;
}
static bool enable(void *c, bool on)
{
    (void)c;
    (void)on;
    return true;
}
static bool ltk(void *c, uint16_t handle, const uint8_t *key)
{
    (void)c;
    (void)handle;
    ltk_given = key != NULL;
    if (key)
        memcpy(last_ltk, key, 16);
    return true;
}
static bool drop(void *c, uint16_t handle, uint8_t reason)
{
    (void)c;
    (void)handle;
    CHECK(reason == 0x05 || reason == 0x13 || reason == 0x14 || reason == 0x15);
    return true;
}
static bool update(void *c, uint16_t handle, const ble_parameters_t *p)
{
    (void)c;
    (void)handle;
    CHECK(p->interval_min <= p->interval_max);
    return true;
}
static bool add(void *c, uint8_t type, const uint8_t a[6], const uint8_t *peer, const uint8_t *local)
{
    (void)c;
    (void)type;
    (void)a;
    (void)peer;
    (void)local;
    return true;
}
static bool resolution(void *c, bool on)
{
    (void)c;
    (void)on;
    return true;
}
static bool length(void *c, uint16_t h, uint16_t o, uint16_t t)
{
    (void)c;
    (void)h;
    (void)o;
    (void)t;
    return true;
}
static uint32_t ms(void *c)
{
    (void)c;
    return now;
}
static bool rnd(void *c, uint8_t *p, unsigned n)
{
    (void)c;
    if (fail_random)
        return false;
    fill(p, n);
    return true;
}
static size_t load(void *c, uint8_t *p, size_t cap)
{
    (void)c;
    memcpy(p, store, stored < cap ? stored : cap);
    return stored;
}
static bool save(void *c, const uint8_t *p, size_t n)
{
    (void)c;
    if (fail_save || n > sizeof store)
        return false;
    memcpy(store, p, n);
    stored = n;
    return true;
}

static bool all_zero(const void *p, size_t n)
{
    const uint8_t *b = p;
    while (n--)
        if (*b++)
            return false;
    return true;
}

static void invariants(void)
{
    /* P-256 work belongs to a running pairing, and only running work
     * holds a scalar. */
    CHECK(!host.smp.work || ble_smp_busy(&host));
    CHECK(host.smp.work || all_zero(&host.smp.job, sizeof host.smp.job));
    CHECK(host.queued <= BLE_QUEUE);
    CHECK(host.sent <= host.queued);
    CHECK(host.in_flight <= controller.acl_count);
    CHECK(host.count <= BLE_BONDS);
    CHECK(!host.link.up || (host.link.mtu >= 23 && host.link.mtu <= BLE_MTU));
    CHECK(host.link.bond < (int)host.count);
    CHECK(host.code >= -1 && host.code <= 999999);
    CHECK(host.link.rx_have <= BLE_PDU || host.link.rx_drop);
    CHECK(host.link.rx_have < 4 || host.link.rx_have <= host.link.rx_want);
    CHECK(host.link.rx_have < 4 || host.link.rx_drop || host.link.rx_want <= BLE_PDU);
}

static void event(const ble_event_t *e)
{
    ble_controller_event(&host, e);
    invariants();
}

static void completed(void)
{
    ble_event_t e = {.type = BLE_EVENT_COMPLETED, .handle = HANDLE};
    e.completed.count = (uint16_t)outstanding;
    outstanding = 0;
    event(&e);
}

/* One L2CAP PDU in fragments of `piece` octets. */
static void l2cap(uint16_t cid, const uint8_t *payload, unsigned size, unsigned piece)
{
    uint8_t pdu[2048];
    pdu[0] = (uint8_t)size;
    pdu[1] = (uint8_t)(size >> 8);
    pdu[2] = (uint8_t)cid;
    pdu[3] = (uint8_t)(cid >> 8);
    memcpy(pdu + 4, payload, size);
    unsigned total = size + 4;
    for (unsigned at = 0; at < total; at += piece) {
        unsigned n = total - at < piece ? total - at : piece;
        ble_controller_acl(&host, HANDLE, at ? BLE_ACL_CONTINUE : BLE_ACL_FIRST_FLUSHABLE, pdu + at,
                           (uint16_t)n);
        invariants();
    }
    ble_poll(&host);
    completed();
}

static void smp(const uint8_t *p, unsigned n)
{
    smp_size = 0;
    l2cap(6, p, n, 27);
}

/* Polls until the host has no more work for now, as a run loop does
 * while ble_poll returns 0. False if it never settles. */
static bool settle(void)
{
    for (unsigned polls = 0; polls < 1000; ++polls) {
        uint32_t wait = ble_poll(&host);
        completed();
        invariants();
        if (wait)
            return true;
    }
    return false;
}

static void connect(uint8_t type, const uint8_t peer[6])
{
    ble_event_t e = {.type = BLE_EVENT_CONNECTED, .handle = HANDLE};
    e.connected.role = 1;
    e.connected.peer_type = type;
    memcpy(e.connected.peer, peer, 6);
    e.connected.interval = 24;
    e.connected.timeout = 400;
    event(&e);
    completed();
}

static void disconnect(void)
{
    ble_event_t e = {.type = BLE_EVENT_DISCONNECTED, .handle = HANDLE};
    event(&e);
    outstanding = 0;
}

static void encrypt(const uint8_t rand[8], uint16_t ediv)
{
    ble_event_t e = {.type = BLE_EVENT_LTK_REQUEST, .handle = HANDLE};
    memcpy(e.ltk_request.rand, rand, 8);
    e.ltk_request.ediv = ediv;
    event(&e);
    ble_event_t c = {.type = BLE_EVENT_ENCRYPTION, .handle = HANDLE};
    c.status = ltk_given ? 0 : 0x06;
    c.encryption.enabled = ltk_given;
    c.encryption.key_size = 16;
    event(&c);
    ble_poll(&host);
    completed();
}

static void setup(void)
{
    controller = (ble_controller_t){
        .acl_size = 27, .acl_count = 3, .acl_send = acl_send, .set_random_address = address,
        .set_advertising_parameters = parameters, .set_advertising_data = data,
        .set_scan_response = data, .set_advertising_enable = enable, .ltk_reply = ltk,
        .disconnect = drop, .connection_update = update, .resolving_list_add = add,
        .resolving_list_clear = yes, .address_resolution = resolution, .set_data_length = length,
    };
    sys = (ble_system_t){.milliseconds = ms, .random = rnd, .load = load, .save = save};
}

static void reverse(uint8_t *o, const uint8_t *i, unsigned n)
{
    for (unsigned k = 0; k < n; ++k)
        o[k] = i[n - 1 - k];
}

/* The states a Secure Connections pairing passes through. */
enum { ST_IDLE, ST_LINK, ST_PUBLIC, ST_CONFIRM, ST_RANDOM, ST_CHECK, ST_KEYS, ST_ONLINE,
       ST_LEGACY_CONFIRM, ST_LEGACY_KEYS, ST_WORK_PUBLIC, ST_WORK_SHARED, STATES };
static ble_host_t snapshots[STATES];
static uint8_t snapshot_store[STATES][BLE_RECORD];
static size_t snapshot_stored[STATES];
static uint32_t snapshot_now[STATES];
static const uint8_t PEER[6] = {1, 2, 3, 4, 5, 0xC6};

static void keep(unsigned state)
{
    snapshots[state] = host;
    memcpy(snapshot_store[state], store, sizeof store);
    snapshot_stored[state] = stored;
    snapshot_now[state] = now;
}

static void restore(unsigned state)
{
    host = snapshots[state];
    memcpy(store, snapshot_store[state], sizeof store);
    stored = snapshot_stored[state];
    /* Each state meets its inputs at its own time, before its timers. */
    now = snapshot_now[state];
    outstanding = 0;
}

static void build_states(void)
{
    setup();
    CHECK(ble_init(&host, &controller, &sys));
    CHECK(ble_on(&host));
    keep(ST_IDLE);
    CHECK(ble_pair(&host));
    connect(1, PEER);
    keep(ST_LINK);
    static const uint8_t request[7] = {1, 4, 0, 0x0D, 16, 7, 7};
    smp(request, 7);
    CHECK(smp_size == 7 && smp_out[0] == 2);
    keep(ST_PUBLIC);
    uint8_t pres[7];
    memcpy(pres, smp_out, 7);
    uint8_t secret[32], pk[64], key[65] = {0x0C};
    fill(secret, 32);
    secret[0] &= 0x7F;
    CHECK(ble_p256_public(secret, pk));
    reverse(key + 1, pk, 32);
    reverse(key + 33, pk + 32, 32);
    smp(key, 65);
    /* Our key pair, then the DHKey, a budget per poll: keep a state
     * inside each multiplication. */
    CHECK(smp_size == 0 && host.smp.work);
    for (unsigned i = 0; i < 4; ++i)
        ble_poll(&host);
    CHECK(smp_size == 0 && host.smp.work && !host.smp.job.shared);
    keep(ST_WORK_PUBLIC);
    for (unsigned polls = 0; polls < 1000 && !host.smp.job.shared; ++polls)
        ble_poll(&host);
    for (unsigned i = 0; i < 4; ++i)
        ble_poll(&host);
    CHECK(smp_size == 0 && host.smp.work && host.smp.job.shared);
    keep(ST_WORK_SHARED);
    CHECK(settle());
    CHECK(smp_size == 65 && smp_out[0] == 0x0C && !host.smp.work);
    uint8_t theirs[64], dh[32];
    reverse(theirs, smp_out + 1, 32);
    reverse(theirs + 32, smp_out + 33, 32);
    CHECK(ble_p256_shared(secret, theirs, dh));
    keep(ST_CONFIRM);
    uint32_t passkey = (uint32_t)host.code;
    uint8_t pka[32], pkb[32], na[16] = {0}, nb[16] = {0};
    memcpy(pka, key + 1, 32);
    memcpy(pkb, smp_out + 1, 32);
    for (unsigned i = 0; i < 20; ++i) {
        uint8_t c[17] = {3}, r[17] = {4};
        fill(na, 16);
        ble_f4(pka, pkb, na, (uint8_t)(0x80 | (passkey >> i & 1)), c + 1);
        smp(c, 17);
        CHECK(smp_size == 17 && smp_out[0] == 3);
        if (i == 0)
            keep(ST_RANDOM);
        memcpy(r + 1, na, 16);
        smp(r, 17);
        CHECK(smp_size == 17 && smp_out[0] == 4);
        memcpy(nb, smp_out + 1, 16);
    }
    keep(ST_CHECK);
    uint8_t a[7], b[7], w[32], mackey[16], ltk_[16], r[16] = {0}, check[17] = {0x0D};
    memcpy(a, PEER, 6);
    a[6] = 1;
    memcpy(b, host.identity.address, 6);
    b[6] = 1;
    reverse(w, dh, 32);
    ble_f5(w, na, nb, a, b, mackey, ltk_);
    r[0] = (uint8_t)passkey;
    r[1] = (uint8_t)(passkey >> 8);
    r[2] = (uint8_t)(passkey >> 16);
    uint8_t io[3] = {request[1], request[2], request[3]};
    ble_f6(mackey, na, nb, r, io, a, b, check + 1);
    smp(check, 17);
    CHECK(smp_size == 17 && smp_out[0] == 0x0D);
    static const uint8_t zero[8];
    encrypt(zero, 0);
    CHECK(ltk_given && !memcmp(last_ltk, ltk_, 16));
    keep(ST_KEYS);
    uint8_t irk[17] = {8}, id[8] = {9, 1, 1, 2, 3, 4, 5, 0xC6}, csrk[17] = {0x0A};
    smp(irk, 17);
    smp(id, 8);
    smp(csrk, 17);
    CHECK(host.link.online && host.count == 1);
    keep(ST_ONLINE);

    /* Legacy, from the link state. */
    restore(ST_LINK);
    static const uint8_t legacy[7] = {1, 4, 0, 0x05, 16, 7, 7};
    smp(legacy, 7);
    CHECK(smp_size == 7 && smp_out[0] == 2);
    memcpy(pres, smp_out, 7);
    keep(ST_LEGACY_CONFIRM);
    uint8_t tk[16] = {(uint8_t)host.code, (uint8_t)(host.code >> 8), (uint8_t)(host.code >> 16)};
    uint8_t mrand[16], mconfirm[17] = {3}, mr[17] = {4}, srand[16], stk[16];
    fill(mrand, 16);
    ble_c1(tk, mrand, legacy, pres, 1, PEER, 1, host.identity.address, mconfirm + 1);
    smp(mconfirm, 17);
    memcpy(mr + 1, mrand, 16);
    smp(mr, 17);
    CHECK(smp_size == 17 && smp_out[0] == 4);
    memcpy(srand, smp_out + 1, 16);
    ble_s1(tk, srand, mrand, stk);
    encrypt(zero, 0);
    CHECK(ltk_given && !memcmp(last_ltk, stk, 16));
    keep(ST_LEGACY_KEYS);
}

/* Random PDUs: random size, or the exact size of a real command with
 * random content, with a valid opcode most of the time. */
static unsigned random_pdu(uint8_t *p, uint16_t cid)
{
    static const uint8_t smp_sizes[] = {0, 7, 7, 17, 17, 2, 17, 11, 17, 8, 17, 2, 65, 17, 2};
    static const uint8_t att_ops[] = {0x02, 0x04, 0x06, 0x08, 0x0A, 0x0C, 0x0E, 0x10, 0x12,
                                      0x16, 0x18, 0x1E, 0x52, 0xD2, 0x01, 0x03};
    unsigned n = next() % 300;
    fill(p, 300);
    switch (next() % 3) {
    case 0:
        break;
    case 1:
        if (cid == 6) {
            p[0] = (uint8_t)(next() % 15);
            n = smp_sizes[p[0]] ? smp_sizes[p[0]] : 1;
        } else if (cid == 4) {
            p[0] = att_ops[next() % sizeof att_ops];
            n = 1 + next() % 24;
            p[1] = (uint8_t)(next() % 50);
            p[2] = 0;
            p[3] = (uint8_t)(next() % 50);
            p[4] = (uint8_t)(next() % 2 ? 0 : 0xFF);
        } else {
            p[0] = (uint8_t)(next() % 0x20);
            p[1] = (uint8_t)next();
            n = 4 + next() % 20;
            p[2] = (uint8_t)(n - 4 + (next() % 4 == 0));
            p[3] = 0;
        }
        break;
    default:
        n = next() % 8;
        break;
    }
    return n;
}

static void fuzz_layers(void)
{
    uint8_t p[300];
    for (unsigned state = 1; state < STATES; ++state)
        for (unsigned round = 0; round < 6000; ++round) {
            restore(state);
            static const uint16_t cids[] = {4, 5, 6, 6, 6, 0x40};
            uint16_t cid = cids[next() % 6];
            unsigned n = random_pdu(p, cid);
            l2cap(cid, p, n, 1 + next() % 40);
            if (next() % 4 == 0) {
                now += next() % 40000;
                ble_poll(&host);
            }
            invariants();
        }
}

/* ACL fragments straight from a controller: any header, any boundary
 * flags, fragments longer than any PDU, lengths near the 16-bit limit. */
static void raw_acl(void)
{
    static const uint16_t lengths[] = {0, 1, 3, 247, 248, 0xFFFB, 0xFFFC, 0xFFFD, 0xFFFE, 0xFFFF};
    uint8_t p[600];
    for (unsigned state = 0; state < STATES; ++state)
        for (unsigned round = 0; round < 3000; ++round) {
            restore(state);
            unsigned pieces = 1 + next() % 8;
            for (unsigned k = 0; k < pieces; ++k) {
                unsigned n = next() % 3 == 0 ? 200 + next() % 400 : next() % 40;
                fill(p, n);
                if (n >= 4 && (k == 0 || next() % 4 == 0)) {
                    uint16_t size = next() % 2 ? lengths[next() % 10] : (uint16_t)next();
                    p[0] = (uint8_t)size;
                    p[1] = (uint8_t)(size >> 8);
                    p[2] = (uint8_t)(next() % 2 ? 4 + next() % 3 : next());
                    p[3] = 0;
                }
                uint8_t boundary = (uint8_t)(k == 0 ? (next() % 2 ? BLE_ACL_FIRST_FLUSHABLE : BLE_ACL_FIRST)
                                                    : next() % 5 ? BLE_ACL_CONTINUE : next() % 4);
                ble_controller_acl(&host, HANDLE, boundary, p, (uint16_t)n);
                invariants();
            }
            ble_poll(&host);
            completed();
        }
}

/* Every prefix of the real commands in the state that expects them. */
static void truncations(void)
{
    uint8_t p[65];
    static const struct {
        unsigned state, size;
        uint8_t code;
    } cases[] = {
        {ST_LINK, 7, 1}, {ST_PUBLIC, 65, 0x0C}, {ST_CONFIRM, 17, 3}, {ST_RANDOM, 17, 4},
        {ST_CHECK, 17, 0x0D}, {ST_KEYS, 17, 8}, {ST_KEYS, 8, 9}, {ST_LEGACY_KEYS, 17, 8},
    };
    for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; ++c)
        for (unsigned n = 0; n <= cases[c].size; ++n) {
            restore(cases[c].state);
            fill(p, sizeof p);
            p[0] = cases[c].code;
            smp(p, n);
            invariants();
        }
    static const uint8_t att[][7] = {
        {0x02, 0x17, 0}, {0x04, 1, 0, 0xFF, 0xFF}, {0x06, 1, 0, 0xFF, 0xFF, 0, 0x28},
        {0x08, 1, 0, 0xFF, 0xFF, 3, 0x28}, {0x0A, 3, 0}, {0x0C, 25, 0, 10, 0},
        {0x10, 1, 0, 0xFF, 0xFF, 0, 0x28}, {0x12, 32, 0, 1, 0},
    };
    for (unsigned s = ST_LINK; s < STATES; ++s)
        for (unsigned c = 0; c < sizeof att / sizeof att[0]; ++c)
            for (unsigned n = 0; n <= 7; ++n) {
                restore(s);
                l2cap(4, att[c], n, 27);
            }
}

/* Inputs that meet the P-256 work halfway, in our multiplication and in
 * the DHKey's. */
static void mid_work(void)
{
    static const uint8_t request[7] = {1, 4, 0, 0x0D, 16, 7, 7};
    static const uint8_t read_name[3] = {0x0A, H_NAME, 0};
    for (unsigned state = ST_WORK_PUBLIC; state <= ST_WORK_SHARED; ++state) {
        /* Other traffic leaves the work running to the end. */
        restore(state);
        l2cap(4, read_name, 3, 27);
        smp_size = 0;
        CHECK(host.smp.work && settle());
        CHECK(smp_size == 65 && smp_out[0] == 0x0C && !host.smp.work);
        /* A new Pairing Request or any other command fails the pairing. */
        restore(state);
        smp(request, 7);
        CHECK(smp_size == 2 && smp_out[0] == 0x05 && smp_out[1] == 0x08);
        CHECK(!ble_smp_busy(&host) && all_zero(&host.smp.job, sizeof host.smp.job));
        restore(state);
        static const uint8_t confirm[17] = {3};
        smp(confirm, 17);
        CHECK(smp_size == 2 && smp_out[0] == 0x05 && !host.smp.work);
        /* A link that drops takes the scalar with it. */
        restore(state);
        disconnect();
        CHECK(!host.smp.work && all_zero(&host.smp.job, sizeof host.smp.job));
        /* On a closing link the work waits for the disconnection. */
        restore(state);
        ble_off(&host);
        smp_size = 0;
        CHECK(settle());
        CHECK(smp_size == 0 && host.smp.work);
        disconnect();
        CHECK(!host.smp.work && all_zero(&host.smp.job, sizeof host.smp.job));
        /* So does the SMP timeout. */
        restore(state);
        now += 30000;
        ble_poll(&host);
        CHECK(!ble_smp_busy(&host) && all_zero(&host.smp.job, sizeof host.smp.job));
    }
    /* A key off the curve fails before any multiplication. */
    restore(ST_PUBLIC);
    uint8_t key[65] = {0x0C}, secret[32], pk[64];
    fill(key + 1, 64);
    smp(key, 65);
    CHECK(smp_size == 2 && smp_out[0] == 0x05 && smp_out[1] == 0x0B);
    CHECK(!ble_smp_busy(&host) && all_zero(&host.smp.job, sizeof host.smp.job));
    /* A random source that fails ends it with Unspecified Reason. */
    restore(ST_PUBLIC);
    fill(secret, 32);
    secret[0] &= 0x7F;
    CHECK(ble_p256_public(secret, pk));
    reverse(key + 1, pk, 32);
    reverse(key + 33, pk + 32, 32);
    fail_random = true;
    smp(key, 65);
    fail_random = false;
    CHECK(smp_size == 2 && smp_out[0] == 0x05 && smp_out[1] == 0x08);
    CHECK(!ble_smp_busy(&host) && all_zero(&host.smp.job, sizeof host.smp.job));
}

/* Events, API calls and time in random order, from every state. */
static void out_of_order(void)
{
    for (unsigned round = 0; round < 60000; ++round) {
        if (round % 50 == 0)
            restore(next() % STATES);
        ble_event_t e;
        memset(&e, 0, sizeof e);
        fill((uint8_t *)&e, sizeof e);
        e.type = (uint8_t)(1 + next() % 9);
        e.handle = next() % 4 ? HANDLE : (uint16_t)(next() & 0xFFF);
        if (e.type == BLE_EVENT_CONNECTED) {
            e.connected.role = (uint8_t)(next() % 3);
            e.connected.resolved = next() % 2;
        } else if (e.type == BLE_EVENT_ENCRYPTION) {
            e.encryption.enabled = next() % 2;
            e.encryption.refresh = next() % 4 == 0;
        }
        if (next() % 3)
            e.status = 0;
        uint8_t report[8];
        fill(report, 8);
        switch (next() % 12) {
        case 0:
            ble_pair(&host);
            break;
        case 1:
            ble_stop_pairing(&host);
            break;
        case 2:
            ble_forget(&host, next() % 6);
            break;
        case 3:
            ble_send(&host, next() % 5, report, next() % 10);
            break;
        case 4:
            ble_battery(&host, next() % 300);
            break;
        case 5:
            if (next() % 4 == 0)
                ble_off(&host);
            else
                ble_on(&host);
            break;
        case 6:
            now += next() % 70000;
            break;
        case 7: {
            uint8_t p[300];
            uint16_t cid = (uint16_t)(4 + next() % 3);
            l2cap(cid, p, random_pdu(p, cid), 1 + next() % 30);
            break;
        }
        case 8:
            if (next() % 4 == 0)
                disconnect();
            fail_random = next() % 8 == 0;
            fail_save = next() % 8 == 0;
            break;
        default:
            event(&e);
            break;
        }
        ble_poll(&host);
        if (next() % 2)
            completed();
        invariants();
    }
    fail_random = fail_save = false;
}

/* Damaged records must never be taken for bonds that are not there. */
static void records(void)
{
    restore(ST_ONLINE);
    uint8_t good[BLE_RECORD];
    size_t size = stored;
    memcpy(good, store, size);
    for (unsigned round = 0; round < 20000; ++round) {
        memcpy(store, good, size);
        stored = size;
        switch (round % 3) {
        case 0:
            stored = next() % (size + 1);
            break;
        case 1:
            store[next() % size] ^= (uint8_t)(1 + next() % 255);
            break;
        default:
            fill(store, sizeof store);
            stored = next() % sizeof store;
            break;
        }
        bool ok = ble_init(&host, &controller, &sys);
        CHECK(!ok || host.count <= BLE_BONDS);
        if (ok) {
            ble_on(&host);
            connect(1, PEER);
            invariants();
        }
    }
    /* A failing random source on the first start. */
    stored = 0;
    fail_random = true;
    CHECK(!ble_init(&host, &controller, &sys));
    fail_random = false;
}

static void fragments_limit(void)
{
    /* Large replies leave in controller-sized pieces, never past its buffers. */
    restore(ST_ONLINE);
    controller.acl_size = 251;
    controller.acl_count = 1;
    static const uint8_t mtu[3] = {0x02, 0xF7, 0x00};
    l2cap(4, mtu, 3, 27);
    unsigned before = fragments;
    static const uint8_t read_map[3] = {0x0A, H_MAP, 0};
    l2cap(4, read_map, 3, 27);
    CHECK(fragments == before + 1);
    controller.acl_size = 27;
    controller.acl_count = 3;
}

int main(void)
{
    build_states();
    fuzz_layers();
    raw_acl();
    truncations();
    mid_work();
    out_of_order();
    records();
    fragments_limit();
    printf("ble host: %u fragments sent\n", fragments);
    TEST_END();
}
