/* The adapter between our Bluetooth host and a closed controller
 * (vendor/hci.c), against a controller written from the specification
 * (hci_model.c). The host here only keeps a list: what the real one makes of
 * it is in test_ble.py, through ble_bridge_vendor. */
#include "../vendor/hci.h"
#include "hci_model.h"
#include "../../../tests/test.h"
#include <string.h>

static vh_t h;
static vh_ring_t to, from;
static uint8_t to_data[2048], from_data[2048];
static hci_model_t m;
static uint32_t now = 0xffffff00;       /* the clock runs over soon */
static unsigned kicks;
static ble_controller_t *const c = &h.controller;

static ble_event_t events[64];
static unsigned got;
static uint8_t in[4096];
static unsigned in_size, in_packets, in_flags;

void ble_controller_event(ble_host_t *host, const ble_event_t *event)
{
    CHECK(host == (ble_host_t *)&got);
    if (got < 64)
        events[got] = *event;
    ++got;
}

void ble_controller_acl(ble_host_t *host, uint16_t handle, uint8_t boundary, const uint8_t *data, uint16_t size)
{
    CHECK(host == (ble_host_t *)&got);
    CHECK_EQ(handle, m.handle);
    in_flags = boundary;
    ++in_packets;
    if (in_size + size <= sizeof in)
        memcpy(in + in_size, data, size);
    in_size += size;
}

static void kick(void) { ++kicks; }

static uint32_t poll(void) { return vh_poll(&h, now); }

/* Both sides until nothing moves. The time stands still. */
static void settle(void)
{
    uint32_t heads;
    do {
        heads = to.head + from.head;
        model_run(&m);
        poll();
    } while (heads != to.head + from.head);
}

/* Time passes, with a look every so many ms. */
static void pass(uint32_t ms, uint32_t every, bool controller)
{
    for (uint32_t i = 0; i < ms; i += every) {
        now += every;
        if (controller)
            model_run(&m);
        poll();
    }
}

static void begin(void)
{
    vh_ring_init(&to, to_data, sizeof to_data);
    vh_ring_init(&from, from_data, sizeof from_data);
    model_init(&m, &to, &from);
    got = in_size = in_packets = 0;
}

static void start(void) { vh_start(&h, (ble_host_t *)&got, &to, &from, kick, now); }

static void ready(void)
{
    begin();
    start();
    settle();
    CHECK_EQ(h.facts.state, VH_READY);
}

#define FINE()                                                                  \
    do {                                                                        \
        if (h.facts.state != VH_READY || m.wrongs || vh_refused(&to) || vh_refused(&from)) \
            printf("%s:%d: state %u, reason %u, opcode %04x, status %u: %s\n", __FILE__, __LINE__, \
                   h.facts.state, h.facts.reason, h.facts.opcode, h.facts.status, m.wrong), ++test_failures; \
    } while (0)

#define BROKEN(why, which, what)                                                \
    do {                                                                        \
        CHECK_EQ(h.facts.state, VH_BROKEN);                                     \
        CHECK_EQ(h.facts.reason, why);                                          \
        CHECK_EQ(h.facts.opcode, which);                                        \
        CHECK_EQ(h.facts.status, what);                                         \
        uint32_t head_ = to.head;                                               \
        CHECK(!c->set_advertising_enable(c->context, false));                   \
        CHECK(!c->acl_send(c->context, MODEL_HANDLE, 0, (const uint8_t *)"x", 1)); \
        CHECK_EQ(poll(), UINT32_MAX);                                           \
        CHECK_EQ(to.head, head_);                                               \
    } while (0)

static const uint8_t PEER[6] = {1, 2, 3, 4, 5, 0xc6};
static const uint8_t KEY[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

static const uint8_t OTHER[16] = {0xff, 0xee, 0xdd, 0xcc};

static bool advertise(bool on) { return c->set_advertising_enable(c->context, on); }

static void connect(void)
{
    static const ble_advertising_t a = {.interval_min = 48, .interval_max = 64, .own_type = 1, .channel_map = 7};
    CHECK(c->set_random_address(c->context, (const uint8_t *)"\1\2\3\4\5\xc0"));
    CHECK(c->set_advertising_parameters(c->context, &a));
    CHECK(advertise(true));
    settle();
    CHECK(m.advertising);
    model_connect(&m, PEER, 200);
    settle();
    FINE();
    got = 0;
}

/* ---- The start */

static void starts(void)
{
    kicks = 0;
    begin();
    start();
    CHECK(!advertise(false));           /* not yet */
    settle();
    FINE();
    CHECK_EQ(m.resets, 1);
    CHECK_EQ(m.taken, 9);
    CHECK_EQ(kicks, 9);
    CHECK_EQ(got, 0);
    CHECK_EQ(h.facts.hci, 0x0a);
    CHECK_EQ(h.facts.revision, 0x1234);
    CHECK_EQ(h.facts.lmp, 0x0a);
    CHECK_EQ(h.facts.maker, 0xffff);
    CHECK_EQ(h.facts.subversion, 0x5678);
    CHECK_EQ(h.facts.power, 6);
    CHECK(h.facts.paced);
    CHECK_EQ(c->acl_size, 251);
    CHECK_EQ(c->acl_count, 4);
    CHECK(c->connection_update && c->set_data_length && c->resolving_list_add && c->resolving_list_clear &&
          c->address_resolution);
    /* 7.3.1 and 7.8.1: each event that the adapter understands, and no other. */
    CHECK(m.mask == (1ull << 4 | 1ull << 7 | 1ull << 15 | 1ull << 25 | 1ull << 47 | 1ull << 61));
    CHECK(m.le_mask == (1ull << 0 | 1ull << 2 | 1ull << 4 | 1ull << 6 | 1ull << 9));
    /* What it says it can take, the ring from it can hold: every packet of the
     * longest kind, with room for events. */
    CHECK_EQ(m.host_size, 251);
    CHECK(m.host_count >= 4 && m.host_count * (251u + 5 + VH_OVERHEAD) + 512 <= sizeof from_data);
}

/* Without what is optional, and with other buffers. */
static void variants(void)
{
    begin();
    m.commands[27] = m.commands[33] = m.commands[34] = m.commands[35] = 0;
    m.acl_size = 27;
    m.acl_count = 200;
    m.credits = 5;
    start();
    settle();
    FINE();
    CHECK(!c->connection_update && !c->set_data_length && !c->resolving_list_add && !c->resolving_list_clear &&
          !c->address_resolution);
    CHECK_EQ(c->acl_size, 27);
    CHECK(c->acl_count * (27u + 5 + VH_OVERHEAD) + 256 <= sizeof to_data && c->acl_count > 20);

    begin();
    m.acl_size = 1021;                  /* more than a packet of the ring holds */
    start();
    settle();
    FINE();
    CHECK_EQ(c->acl_size, 255);
    CHECK_EQ(c->acl_count, 4);

    for (int dbm = -24; dbm <= 9; dbm += 3) {   /* never stronger than power.h allows */
        begin();
        m.power = (int8_t)dbm;
        start();
        settle();
        CHECK_EQ(h.facts.power, dbm);
        if (dbm <= 6)
            FINE();
        else
            BROKEN(VH_UNSUITABLE, 0x2007, 0);
    }

    static const uint16_t pacing[] = {0x0c33, 0x0c31};
    for (unsigned i = 0; i < 2; ++i) {
        begin();
        m.refuse = pacing[i];
        m.status = 0x01;
        start();
        settle();
        FINE();
        CHECK(!h.facts.paced);
        connect();
        CHECK(model_data(&m, 2, "abc", 3));
        unsigned taken = m.taken;
        settle();
        CHECK_EQ(in_packets, 1);
        CHECK_EQ(m.taken, taken);       /* and nothing is returned */
    }
}

static void fails_to_start(void)
{
    static const uint16_t order[] = {0x0c03, 0x1001, 0x1002, 0x0c01, 0x2001, 0x2002};
    for (unsigned i = 0; i < 6; ++i) {
        begin();
        m.refuse = order[i];
        m.status = 0x03;
        start();
        settle();
        BROKEN(VH_REFUSED, order[i], 0x03);
    }
    begin();
    m.acl_size = 0;                     /* it would share its buffers with BR/EDR */
    start();
    settle();
    BROKEN(VH_UNSUITABLE, 0x2002, 0);
    begin();
    m.acl_count = 0;
    start();
    settle();
    BROKEN(VH_UNSUITABLE, 0x2002, 0);

    /* Silence, from the first command on or later. */
    begin();
    m.stopped = true;
    start();
    pass(VH_ANSWER_MS - 1, 1, true);
    CHECK_EQ(h.facts.state, VH_STARTING);
    pass(1, 1, true);
    BROKEN(VH_NO_ANSWER, 0x0c03, 0);

    /* An answer without its parameters. */
    begin();
    m.stopped = true;
    start();
    model_raw(&m, "\x04\x0e\x04\x01\x03\x0c\x00", 7);
    poll();
    model_raw(&m, "\x04\x0e\x06\x01\x01\x10\x00\x0a\x34", 9);
    poll();
    BROKEN(VH_BAD_PACKET, 0x1001, 0);
    begin();
    m.stopped = true;
    start();
    model_raw(&m, "\x04\x0e\x03\x01\x03\x0c", 6);
    poll();
    BROKEN(VH_BAD_PACKET, 0x0c03, 0);
}

/* What a controller still says from before the reset, while the adapter
 * starts anew. */
static void again(void)
{
    ready();
    connect();
    CHECK(c->acl_send(c->context, m.handle, 0, KEY, 16));
    CHECK(model_data(&m, 2, "old", 3));
    model_completed(&m, 1);
    got = in_packets = 0;
    start();                            /* those have come and are thrown away */
    CHECK_EQ(from.head, from.tail);
    model_event(&m, 0x05, (const uint8_t *)"\0\x40\0\x13", 4);  /* this one comes before the answer */
    CHECK(model_data(&m, 2, "old", 3));
    model_event(&m, 0x10, (const uint8_t *)"\1", 1);
    settle();
    FINE();
    CHECK_EQ(got + in_packets, 0);
    CHECK_EQ(m.resets, 2);
    CHECK_EQ(h.in_flight, 0);
    connect();
    CHECK(c->acl_send(c->context, m.handle, 0, KEY, 16));
    settle();
    FINE();
}

/* ---- Commands */

static void commands(void)
{
    ready();
    static const ble_advertising_t a = {.interval_min = 0x30, .interval_max = 0x40, .type = 2, .own_type = 1,
                                        .channel_map = 5, .filter = 3};
    static uint8_t long_data[32];
    CHECK(c->set_random_address(c->context, (const uint8_t *)"\1\2\3\4\5\xc0"));
    CHECK(c->set_advertising_parameters(c->context, &a));
    CHECK(c->set_advertising_data(c->context, (const uint8_t *)"\2\1\6", 3));
    CHECK(c->set_scan_response(c->context, (const uint8_t *)"\3\x09hi", 4));
    CHECK(c->set_scan_response(c->context, NULL, 0));
    CHECK(c->set_advertising_data(c->context, long_data, 31));
    CHECK(!c->set_advertising_data(c->context, long_data, 32));
    CHECK(c->set_advertising_data(c->context, (const uint8_t *)"\2\1\6", 3));
    CHECK(advertise(true));
    /* All of them were given at once, and one goes at a time. */
    CHECK_EQ(m.taken, 9);
    CHECK_EQ(h.facts.commands, 10);
    settle();
    FINE();
    CHECK_EQ(m.taken, 17);
    CHECK(!memcmp(m.parameters, "\x30\0\x40\0\2\1\0\0\0\0\0\0\0\5\3", 15));
    CHECK(!memcmp(m.data, "\3\2\1\6\0", 5));
    CHECK_EQ(m.response[0], 0);
    CHECK(m.advertising && m.random);
    CHECK(advertise(false));
    settle();
    CHECK(!m.advertising);
    CHECK(c->address_resolution(c->context, false));
    CHECK(c->resolving_list_clear(c->context));
    CHECK(c->resolving_list_add(c->context, 1, PEER, KEY, OTHER));
    CHECK(c->address_resolution(c->context, true));
    settle();
    FINE();
    CHECK_EQ(m.list, 1);
    CHECK(m.resolving);
    CHECK(!memcmp(m.peer_irk, KEY, 16) && !memcmp(m.local_irk, OTHER, 16));
}

static void credits(void)
{
    /* None for a while, then an event that brings one and nothing else. */
    ready();
    m.credits = 0;
    CHECK(advertise(false));
    CHECK(advertise(false));
    CHECK(advertise(false));
    unsigned taken = m.taken;
    settle();
    CHECK_EQ(m.taken, taken + 1);
    CHECK_EQ(m.wrongs, 0);
    pass(VH_ANSWER_MS - 100, 10, true);
    CHECK_EQ(m.taken, taken + 1);
    m.allowed = m.credits = 1;
    model_event(&m, 0x0e, (const uint8_t *)"\1\0\0", 3);
    settle();
    CHECK_EQ(m.taken, taken + 3);
    /* The same by a Command Status. */
    m.credits = 0;
    CHECK(advertise(false));
    settle();
    CHECK(advertise(false));
    settle();
    CHECK_EQ(m.taken, taken + 4);
    m.allowed = m.credits = 1;
    model_event(&m, 0x0f, (const uint8_t *)"\0\1\0\0", 4);
    settle();
    CHECK_EQ(m.taken, taken + 5);
    FINE();
    CHECK_EQ(h.facts.unknown, 0);
    /* Never again: the command that waits has its limit too. */
    m.credits = 0;
    CHECK(advertise(false));
    settle();
    CHECK(c->resolving_list_clear(c->context));
    pass(VH_ANSWER_MS, 10, true);
    BROKEN(VH_NO_CREDIT, 0x2029, 0);
    CHECK_EQ(m.wrongs, 0);
    /* Many: still one at a time, so that every answer is known. And they do
     * not add up: each answer says how many there are now. */
    begin();
    m.credits = 20;
    start();
    settle();
    m.credits = 0;
    CHECK(advertise(false));
    settle();
    taken = m.taken;
    CHECK(advertise(false));
    settle();
    CHECK_EQ(m.taken, taken);
    /* An answer to the command that still waits, and to one that nobody gave. */
    model_event(&m, 0x0e, (const uint8_t *)"\0\x0a\x20\0", 4);
    settle();
    CHECK_EQ(h.facts.unknown, 1);
    CHECK_EQ(m.taken, taken);
    model_event(&m, 0x0e, (const uint8_t *)"\1\x29\x20\0", 4);
    m.credits = m.allowed = 1;
    settle();
    CHECK_EQ(h.facts.unknown, 2);
    CHECK_EQ(m.taken, taken + 1);
    FINE();
    /* The same while another one is under way. */
    m.stopped = true;
    CHECK(advertise(false));
    model_event(&m, 0x0e, (const uint8_t *)"\1\x29\x20\x0c", 4);
    settle();
    CHECK(h.asked);
    CHECK_EQ(h.facts.unknown, 3);
    m.stopped = false;
    settle();
    CHECK(!h.asked);
    FINE();

    begin();
    m.credits = 20;
    start();
    settle();
    m.stopped = true;
    CHECK(advertise(false));
    CHECK(advertise(false));
    poll();
    CHECK_EQ(h.facts.commands, 10);
}

static void refusals(void)
{
    ready();
    m.refuse = 0x2006;
    m.status = 0x12;
    static const ble_advertising_t a = {.interval_min = 48, .interval_max = 64, .own_type = 1, .channel_map = 7};
    CHECK(c->set_advertising_parameters(c->context, &a));
    settle();
    BROKEN(VH_REFUSED, 0x2006, 0x12);

    ready();
    CHECK(advertise(true));             /* without an address of its own to send */
    m.parameters[5] = 1;
    settle();
    BROKEN(VH_REFUSED, 0x200a, 0x12);

    /* What changes nothing for us. */
    ready();
    static const uint16_t list[] = {0x2022, 0x2027, 0x2029, 0x202d};
    for (unsigned i = 0; i < 4; ++i) {
        m.refuse = list[i];
        m.status = 0x07;
        CHECK(i == 0   ? c->set_data_length(c->context, 1, 251, 2120)
              : i == 1 ? c->resolving_list_add(c->context, 0, PEER, KEY, KEY)
              : i == 2 ? c->resolving_list_clear(c->context)
                       : c->address_resolution(c->context, true));
        settle();
        FINE();
        CHECK_EQ(h.facts.forgiven, i + 1);
    }
    m.refuse = 0x200a;
    m.status = 0x0c;
    CHECK(advertise(false));
    settle();
    FINE();
    m.refuse = 0x200a;
    m.status = 0x0c;
    CHECK(advertise(true));
    settle();
    BROKEN(VH_REFUSED, 0x200a, 0x0c);

    ready();
    connect();
    CHECK(c->disconnect(c->context, m.handle, 0x13));
    m.refuse = 0x0406;
    m.status = 0x12;                    /* the reason was no good: that is our fault */
    settle();
    BROKEN(VH_REFUSED, 0x0406, 0x12);
}

static void queue_is_full(void)
{
    ready();
    m.stopped = true;
    unsigned n = 0;
    while (n < 100 && c->resolving_list_add(c->context, 0, PEER, KEY, KEY))
        ++n;
    CHECK_EQ(n, VH_QUEUE / 42);
    BROKEN(VH_FULL, 0x2027, 0);
    for (unsigned i = 0; i < sizeof h.queue; ++i)
        CHECK_EQ(h.queue[i], 0);        /* no key stays behind */
}

/* ---- The link */

static void link(void)
{
    ready();
    CHECK(c->set_random_address(c->context, (const uint8_t *)"\1\2\3\4\5\xc0"));
    CHECK(advertise(true));
    settle();
    model_connect(&m, PEER, 200);
    settle();
    FINE();
    CHECK_EQ(got, 1);
    CHECK_EQ(events[0].type, BLE_EVENT_CONNECTED);
    CHECK_EQ(events[0].status, 0);
    CHECK_EQ(events[0].handle, MODEL_HANDLE);
    CHECK_EQ(events[0].connected.role, 1);
    CHECK_EQ(events[0].connected.peer_type, 1);
    CHECK(!memcmp(events[0].connected.peer, PEER, 6));
    CHECK(!events[0].connected.resolved);
    CHECK_EQ(events[0].connected.interval, 24);
    CHECK_EQ(events[0].connected.latency, 0);
    CHECK_EQ(events[0].connected.timeout, 200);
    got = 0;

    static const ble_parameters_t q = {.interval_min = 9, .interval_max = 12, .latency = 30, .timeout = 400};
    CHECK(c->connection_update(c->context, m.handle, &q));
    CHECK(c->set_data_length(c->context, m.handle, 251, 2120));
    settle();
    CHECK(m.update_asked);
    CHECK_EQ(got, 0);                   /* that it was taken is no news */
    model_le_event(&m, 0x03, (const uint8_t *)"\0\x40\0\x0c\0\x1e\0\x90\x01", 9);
    model_le_event(&m, 0x07, (const uint8_t *)"\x40\0\xfb\0\x48\x08\xfb\0\x48\x08", 10);
    model_ask_key(&m, KEY, 0x1234);
    settle();
    CHECK_EQ(got, 3);
    CHECK_EQ(events[0].type, BLE_EVENT_UPDATED);
    CHECK_EQ(events[0].status, 0);
    CHECK_EQ(events[0].updated.interval, 12);
    CHECK_EQ(events[0].updated.latency, 30);
    CHECK_EQ(events[0].updated.timeout, 400);
    CHECK_EQ(events[1].type, BLE_EVENT_DATA_LENGTH);
    CHECK_EQ(events[1].data_length.tx_octets, 251);
    CHECK_EQ(events[1].data_length.rx_octets, 251);
    CHECK_EQ(events[2].type, BLE_EVENT_LTK_REQUEST);
    CHECK_EQ(events[2].handle, MODEL_HANDLE);
    CHECK_EQ(events[2].ltk_request.ediv, 0x1234);
    CHECK(!memcmp(events[2].ltk_request.rand, KEY, 8));
    CHECK(c->ltk_reply(c->context, m.handle, KEY));
    settle();
    CHECK(m.key_given && !memcmp(m.key, KEY, 16));
    model_encrypted(&m, 0);
    model_event(&m, 0x30, (const uint8_t *)"\0\x40\0", 3);
    settle();
    CHECK_EQ(got, 5);
    CHECK_EQ(events[3].type, BLE_EVENT_ENCRYPTION);
    CHECK(events[3].encryption.enabled && !events[3].encryption.refresh);
    CHECK_EQ(events[3].encryption.key_size, 16);
    CHECK(events[4].encryption.enabled && events[4].encryption.refresh);
    model_event(&m, 0x08, (const uint8_t *)"\0\x40\0\0", 4);        /* no longer */
    settle();
    CHECK_EQ(got, 6);
    CHECK(!events[5].encryption.enabled);
    model_ask_key(&m, KEY, 0);
    settle();
    CHECK(c->ltk_reply(c->context, m.handle, NULL));
    settle();
    CHECK(!m.key_given);
    /* The key is in none of our buffers any more. */
    static const uint8_t none[16];
    CHECK(!memcmp(h.queue, none, 16) && !memcmp(h.packet, none, 16));
    for (unsigned i = 0; i + 16 <= sizeof to_data; ++i)
        CHECK(memcmp(to_data + i, KEY, 16));

    /* An update that the controller refuses at once ends for the host too. */
    static const ble_parameters_t bad = {.interval_min = 9, .interval_max = 12, .latency = 30, .timeout = 1};
    got = 0;
    CHECK(c->connection_update(c->context, m.handle, &bad));
    settle();
    CHECK_EQ(got, 1);
    CHECK_EQ(events[0].type, BLE_EVENT_UPDATED);
    CHECK_EQ(events[0].status, 0x12);
    CHECK_EQ(events[0].handle, MODEL_HANDLE);
    CHECK_EQ(h.facts.state, VH_READY);
}

/* Both forms of the event, with an address that the controller resolved. */
static void resolved(void)
{
    ready();
    static const uint8_t body[30] = {0, 0x40, 0x20, 1, 3, 1, 2, 3, 4, 5, 6, 0, 0, 0, 0, 0, 0,
                                     7, 8, 9, 10, 11, 0x4c, 24, 0, 1, 0, 200, 0, 0};
    model_le_event(&m, 0x0a, body, sizeof body);
    poll();
    CHECK_EQ(got, 1);
    CHECK_EQ(events[0].handle, 0x40);   /* the upper bits are for later versions */
    CHECK(events[0].connected.resolved);
    CHECK_EQ(events[0].connected.identity_type, 1);
    CHECK(!memcmp(events[0].connected.identity, body + 5, 6));
    CHECK_EQ(events[0].connected.peer_type, 1);
    CHECK(!memcmp(events[0].connected.peer, body + 17, 6));
    CHECK_EQ(events[0].connected.interval, 24);
    CHECK_EQ(events[0].connected.latency, 1);
    CHECK_EQ(events[0].connected.timeout, 200);
}

static bool send(unsigned n, uint8_t what)
{
    uint8_t p[251];
    memset(p, what, sizeof p);
    return c->acl_send(c->context, m.handle, 0, p, (uint16_t)n);
}

static void data_out(void)
{
    ready();
    CHECK(!send(5, 1));                 /* no link */
    connect();
    CHECK(!send(0, 1));
    CHECK(!c->acl_send(c->context, m.handle + 1, 0, KEY, 5));
    CHECK(!c->acl_send(c->context, m.handle, 0, KEY, 252));
    for (uint8_t i = 1; i <= 4; ++i)
        CHECK(send(251, i));
    CHECK(!send(1, 5));                 /* its buffers are all taken */
    settle();
    FINE();
    CHECK_EQ(m.outstanding, 4);
    CHECK_EQ(got, 0);
    model_completed(&m, 2);
    settle();
    CHECK_EQ(got, 1);
    CHECK_EQ(events[0].type, BLE_EVENT_COMPLETED);
    CHECK_EQ(events[0].completed.count, 2);
    CHECK(send(20, 5));
    CHECK(c->acl_send(c->context, m.handle, BLE_ACL_CONTINUE, KEY, 16));
    CHECK(!send(1, 7));
    settle();
    FINE();
    CHECK_EQ(m.flags, BLE_ACL_CONTINUE);
    CHECK_EQ(m.sent_size, 4 * 251 + 36);
    CHECK_EQ(m.sent[251], 2);
    CHECK_EQ(m.sent[4 * 251], 5);
    /* More than there were, and for others. */
    model_completed(&m, 9);
    settle();
    CHECK_EQ(events[1].completed.count, 4);
    CHECK_EQ(h.facts.excess, 5);
    CHECK(send(3, 6));
    model_event(&m, 0x13, (const uint8_t *)"\2\x41\0\1\0\x40\0\0\0", 9);
    settle();
    CHECK_EQ(got, 2);
    CHECK_EQ(h.in_flight, 1);
    FINE();
    model_completed(&m, 1);
    settle();
    CHECK_EQ(got, 3);
    /* Data goes on while a command waits for its answer. */
    m.stopped = true;
    CHECK(advertise(false));
    CHECK(send(3, 8));
    CHECK_EQ(h.in_flight, 1);
}

static void data_in(void)
{
    ready();
    connect();
    uint8_t p[251];
    memset(p, 0x5a, sizeof p);
    unsigned sent = 0;
    while (model_data(&m, 2, p, sizeof p))
        ++sent;
    CHECK_EQ(sent, m.host_count);       /* now it holds back */
    CHECK_EQ(vh_refused(&from), 0);
    settle();
    FINE();
    CHECK_EQ(in_packets, sent);
    CHECK_EQ(in_size, 251 * sent);
    CHECK_EQ(in_flags, 2);
    CHECK_EQ(m.host_used, 0);           /* all returned, in one packet */
    CHECK_EQ(m.last, 0x0c35);
    CHECK(model_data(&m, 1, "end", 3));
    settle();
    CHECK_EQ(in_flags, 1);
    CHECK(!memcmp(in + in_size - 3, "end", 3));
    FINE();
    /* What belongs to no link still gets to the host, and is not returned. */
    unsigned taken = m.taken;
    model_disconnect(&m, 0x13);
    model_data(&m, 2, "late", 4);
    settle();
    CHECK_EQ(m.taken, taken);
}

/* ---- Its end */

static void ends(void)
{
    /* With packets in the controller. */
    ready();
    connect();
    CHECK(send(251, 1) && send(251, 2) && send(251, 3));
    model_run(&m);
    model_disconnect(&m, 0x08);
    model_connect(&m, PEER, 300);       /* the next one has the same handle */
    settle();
    CHECK_EQ(got, 2);
    CHECK_EQ(events[0].type, BLE_EVENT_DISCONNECTED);
    CHECK_EQ(events[0].disconnected.reason, 0x08);
    CHECK_EQ(events[0].status, 0);
    CHECK_EQ(events[1].type, BLE_EVENT_CONNECTED);
    CHECK(h.facts.links == 2 && h.facts.ends == 1 && h.facts.end == 0x08);
    CHECK_EQ(h.in_flight, 0);
    for (uint8_t i = 1; i <= 4; ++i)
        CHECK(send(10, i));             /* all buffers are there again */
    settle();
    FINE();

    /* Data came just before it: its buffer went with the link. */
    ready();
    connect();
    CHECK(model_data(&m, 2, "last", 4));
    model_disconnect(&m, 0x08);
    unsigned taken = m.taken;
    settle();
    CHECK_EQ(in_packets, 1);
    CHECK_EQ(m.taken, taken);

    /* Another link's end is none of ours. An end that did not happen is a fault. */
    ready();
    connect();
    model_event(&m, 0x05, (const uint8_t *)"\0\x41\0\x13", 4);
    settle();
    CHECK(h.up && !h.facts.ends && send(3, 1));
    model_event(&m, 0x05, (const uint8_t *)"\x0c\x40\0\x13", 4);
    settle();
    BROKEN(VH_REFUSED, 0x0406, 0x0c);

    /* With packets still in the ring: they were for the old link. */
    ready();
    connect();
    CHECK(send(251, 1) && send(251, 2));
    model_disconnect(&m, 0x13);
    settle();
    FINE();
    CHECK_EQ(m.sent_size, 0);
    CHECK(!send(1, 1));

    /* We close it. Its end may take as long as the link's timeout. */
    ready();
    connect();                          /* 2000 ms */
    CHECK(send(251, 1));
    CHECK(c->disconnect(c->context, m.handle, 0x13));
    settle();
    pass(2000 + VH_END_MS - 20, 10, true);
    FINE();
    model_disconnect(&m, 0);
    settle();
    CHECK_EQ(got, 1);
    CHECK_EQ(events[0].disconnected.reason, 0x16);
    pass(5000, 100, true);
    FINE();
    /* It never comes. */
    connect();
    CHECK(c->disconnect(c->context, m.handle, 0x13));
    settle();
    pass(1000, 10, true);
    CHECK(c->disconnect(c->context, m.handle, 0x13));   /* asking again wins no time */
    settle();
    pass(1000 + VH_END_MS - 10, 10, true);
    FINE();
    pass(20, 10, true);
    BROKEN(VH_NO_END, 0x0406, 0);
    /* The timeout is the one that was agreed on last. */
    ready();
    connect();
    model_le_event(&m, 0x03, (const uint8_t *)"\0\x40\0\x0c\0\x1e\0\x90\x01", 9);
    CHECK(c->disconnect(c->context, m.handle, 0x13));
    settle();
    pass(4000 + VH_END_MS - 10, 10, true);
    FINE();
    pass(20, 10, true);
    BROKEN(VH_NO_END, 0x0406, 0);
}

/* The link ends or begins while commands for the other case are under way. */
static void crossings(void)
{
    ready();
    connect();
    m.stopped = true;
    static const ble_parameters_t q = {.interval_min = 9, .interval_max = 12, .timeout = 400};
    CHECK(c->ltk_reply(c->context, m.handle, KEY));
    CHECK(c->ltk_reply(c->context, m.handle, NULL));
    CHECK(c->set_data_length(c->context, m.handle, 251, 2120));
    CHECK(c->connection_update(c->context, m.handle, &q));
    CHECK(c->disconnect(c->context, m.handle, 0x13));
    m.stopped = false;
    model_disconnect(&m, 0x08);
    settle();
    FINE();
    CHECK_EQ(h.facts.forgiven, 5);
    CHECK_EQ(events[got - 1].type, BLE_EVENT_UPDATED);
    CHECK_EQ(events[got - 1].status, 0x02);

    /* The host stops advertising and begins anew just as somebody connects.
     * The controller must not advertise beside the link. */
    ready();
    CHECK(c->set_random_address(c->context, (const uint8_t *)"\1\2\3\4\5\xc0"));
    CHECK(advertise(true));
    settle();
    m.stopped = true;
    CHECK(advertise(false));
    CHECK(c->set_advertising_data(c->context, (const uint8_t *)"\2\1\6", 3));
    CHECK(advertise(true));
    model_connect(&m, PEER, 200);
    poll();
    m.stopped = false;
    settle();
    FINE();
    CHECK(!m.advertising);
    CHECK_EQ(m.advertisements, 1);
    CHECK_EQ(m.data[1], 2);             /* the others were carried out */

    /* The command that is under way stays, whatever it is: its answer comes. */
    ready();
    m.stopped = true;
    CHECK(advertise(true));
    model_connect(&m, PEER, 200);
    settle();
    CHECK(h.up && h.asked);
    model_event(&m, 0x0e, (const uint8_t *)"\1\x0a\x20\0", 4);
    settle();
    CHECK(!h.asked && !h.queued);
    CHECK_EQ(h.facts.unknown, 0);

    /* Somebody tried and failed: the next one gets the link. */
    ready();
    uint8_t body[30] = {0x3e, 0x44, 0, 1, 1};
    model_le_event(&m, 0x0a, body, sizeof body);
    settle();
    CHECK_EQ(events[0].status, 0x3e);
    connect();
    CHECK(send(3, 1));
    settle();
    CHECK_EQ(m.sent_size, 3);
    FINE();

    /* A link of another role is not ours. The host sends it away. */
    ready();
    model_le_event(&m, 0x01, (const uint8_t *)"\0\x40\0\0\1\1\2\3\4\5\6\x18\0\0\0\xc8\0\0", 18);
    m.le_mask |= 1;
    settle();
    CHECK(!h.up);
}

/* ---- Trouble */

static void bad_packets(void)
{
    static const struct {
        const char *bytes;
        uint8_t size, first;
    } list[] = {
        {"\x04\x0e\x04\x01\x03\x0c", 6, 4},             /* shorter than it says */
        {"\x04\x0e\x02\x01\x03\x0c", 6, 4},             /* longer */
        {"\x04\x0e", 2, 4},
        {"\x04\x0e\x02\x01\x03", 5, 4},                 /* right, but too little */
        {"\x04\x0f\x03\0\1\3", 6, 4},
        {"\x04\x05\x03\0\x40\0", 6, 4},
        {"\x04\x08\x03\0\x40\0", 6, 4},
        {"\x04\x30\x02\0\x40", 5, 4},
        {"\x04\x13\x00", 3, 4},
        {"\x04\x13\x05\2\x40\0\1\0", 8, 4},             /* two links, numbers of one */
        {"\x04\x3e\x00", 3, 4},
        {"\x04\x3e\x04\1\0\x40\0", 7, 4},
        {"\x04\x3e\x13\x0a\0\x40\0\1\1\1\2\3\4\5\6\x18\0\0\0\xc8\0\0", 22, 4},  /* the short form's length */
        {"\x04\x3e\x09\3\0\x40\0\x0c\0\0\0\1", 12, 4},
        {"\x04\x3e\x0c\5\x40\0\1\2\3\4\5\6\7\x08\1", 15, 4},
        {"\x04\x3e\x0a\7\x40\0\xfb\0\x48\x08\xfb\0\x48", 13, 4},
        {"\x02\x40\x20\x03\0ab", 7, 2},
        {"\x02\x40\x20\x01\0ab", 7, 2},
        {"\x02\x40\x20", 3, 2},
        {"\x03\x40\x20\x01", 4, 3},                     /* voice */
        {"\x00", 1, 0},
    };
    for (unsigned i = 0; i < sizeof list / sizeof list[0]; ++i) {
        ready();
        connect();
        model_raw(&m, list[i].bytes, list[i].size);
        CHECK(model_data(&m, 2, "after", 5));
        poll();
        if (h.facts.state != VH_BROKEN || got || in_packets)
            printf("packet %u\n", i), ++test_failures;
        BROKEN(VH_BAD_PACKET, 0, list[i].first);
    }
}

static void unknown(void)
{
    ready();
    connect();
    model_raw(&m, "\x04\x57\x03" "abc", 6);
    model_raw(&m, "\x04\xff\x00", 3);
    model_raw(&m, "\x04\x3e\x02\x40\x00", 5);
    model_raw(&m, "\x04\x0e\x04\x01\x99\x20\x00", 7);   /* the answer to what nobody asked */
    settle();
    FINE();
    CHECK_EQ(got, 0);
    CHECK_EQ(h.facts.unknown, 4);
    CHECK(advertise(false));
    settle();
    FINE();
}

static void faults(void)
{
    ready();
    connect();
    model_event(&m, 0x10, (const uint8_t *)"\x42", 1);
    settle();
    BROKEN(VH_HARDWARE, 0, 0x42);
    /* What follows from it does not take the place of the first reason. */
    ready();
    model_event(&m, 0x10, (const uint8_t *)"\x42", 1);
    static uint8_t long_one[VH_PACKET + 1];
    CHECK(!vh_push(&from, long_one, sizeof long_one, NULL, 0));
    poll();
    BROKEN(VH_HARDWARE, 0, 0x42);

    ready();
    model_event(&m, 0x1a, (const uint8_t *)"\1", 1);
    settle();
    BROKEN(VH_LOST, 0, 0);

    /* The ring from it was full once. */
    ready();
    static uint8_t much[255];
    while (vh_push(&from, "\x04\x57\xff", 3, much, 255)) {}
    poll();
    BROKEN(VH_LOST, 0, 0);
    /* The next start does not hold that against it. */
    start();
    settle();
    CHECK_EQ(h.facts.state, VH_READY);

    /* It answers no more: a command that the host gives, or, when the host is
     * quiet, the question whether it is there. */
    ready();
    m.mute = true;
    CHECK(advertise(false));
    model_run(&m);
    pass(VH_ANSWER_MS - 10, 10, true);
    CHECK_EQ(h.facts.state, VH_READY);
    pass(10, 10, true);
    BROKEN(VH_NO_ANSWER, 0x200a, 0);
    ready();
    unsigned taken = m.taken;
    pass(VH_QUIET_MS - 10, 10, true);
    CHECK_EQ(m.taken, taken);
    pass(60, 10, true);
    CHECK_EQ(m.taken, taken + 1);
    FINE();
    pass(VH_QUIET_MS - 1000, 10, true);
    CHECK_EQ(m.taken, taken + 1);       /* the answer was a sign of life */
    m.mute = true;
    pass(1900, 10, true);
    CHECK_EQ(h.facts.state, VH_READY);
    pass(200, 10, true);
    BROKEN(VH_NO_ANSWER, 0x1001, 0);
}

/* Packets that nobody on the other side takes. */
static void stuck(void)
{
    ready();
    connect();
    CHECK(send(20, 1));
    settle();
    pass(VH_STUCK_MS / 2, 10, true);
    model_completed(&m, 0);             /* no progress */
    CHECK(send(20, 2));
    settle();
    CHECK_EQ(m.ending, false);
    pass(VH_STUCK_MS / 2 - 20, 10, true);
    CHECK_EQ(m.ending, false);
    CHECK_EQ(h.facts.stuck, 0);
    pass(100, 10, true);
    CHECK(m.ending);
    CHECK_EQ(h.facts.stuck, 1);
    pass(100, 10, true);
    CHECK_EQ(h.facts.stuck, 1);
    model_disconnect(&m, 0);
    settle();
    FINE();
    /* With progress it may go on for ever. */
    connect();
    CHECK(send(20, 1) && send(20, 2));
    settle();
    pass(VH_STUCK_MS - 1000, 100, true);
    model_completed(&m, 1);
    pass(VH_STUCK_MS - 1000, 100, true);
    CHECK(!m.ending);
    FINE();
}

/* A pause of the whole system, an erase of the flash for example, is no
 * proof against the controller, which stood still as well. */
static void pauses(void)
{
    ready();
    connect();
    CHECK(advertise(false));
    now += 60000;
    poll();
    CHECK_EQ(h.facts.state, VH_READY);
    settle();
    FINE();
    /* And one after the other, it still ends. */
    m.mute = true;
    CHECK(advertise(false));
    now += 60000;
    poll();
    CHECK_EQ(h.facts.state, VH_READY);
    now += 60000;
    poll();
    BROKEN(VH_NO_ANSWER, 0x200a, 0);
}

/* The time to wait: never longer than the next limit, for ever at none. */
static void waits(void)
{
    ready();
    CHECK_EQ(poll(), VH_QUIET_MS);
    now += 100;
    CHECK_EQ(poll(), VH_QUIET_MS - 100);
    connect();
    CHECK(send(1, 1));
    settle();
    now += 1;
    CHECK(poll() <= VH_QUIET_MS);
    CHECK(advertise(false));
    CHECK(poll() <= VH_ANSWER_MS);
    settle();
    CHECK(c->disconnect(c->context, m.handle, 0x13));
    settle();
    CHECK(poll() <= VH_ANSWER_MS);
    /* Whoever sleeps that long each time finds the fault in time. */
    m.mute = true;
    uint32_t from_ = now;
    while (h.facts.state == VH_READY && now - from_ < 20000) {
        uint32_t wait = poll();
        now += wait == UINT32_MAX ? 0 : wait;
    }
    CHECK_EQ(h.facts.state, VH_BROKEN);
    CHECK_EQ(h.facts.reason, VH_NO_END);
    CHECK(now - from_ <= 2000 + VH_END_MS + VH_ANSWER_MS);
}

int main(void)
{
    starts();
    variants();
    fails_to_start();
    again();
    commands();
    credits();
    refusals();
    queue_is_full();
    link();
    resolved();
    data_out();
    data_in();
    ends();
    crossings();
    bad_packets();
    unknown();
    faults();
    stuck();
    pauses();
    waits();
    TEST_END();
}
