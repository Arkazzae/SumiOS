/* The passive Bluetooth LE receiver, and the scan on top of it, against a model of the core: its
 * registers, the unit that maps exchange memory to RAM, the event table
 * and the receive ring, as ../radio/notes/ble.md describes them. The
 * model reaches memory only through the mapping registers the driver
 * wrote. It counts as loud every event other than a passive scan, every
 * transmit descriptor and every write to a register the receiver has no
 * business with. What the notes get wrong, the model gets wrong too. */
#include "test.h"
#include "../ble/scan.h"
#include <string.h>

enum { DEVICE = 0x3fc90000u, WRAP = 0x10000000u };

static ble_core_memory_t memory;
static ble_core_t core;
static ble_scan_t scan;

static struct {
    uint32_t regs[0x400 / 4];
    uint32_t time;             /* half slots */
    unsigned tuned;            /* MHz */
    unsigned kicks, dropped;
    uint32_t moved;            /* added to every device address */
    bool stuck_reset, stopped_clock, deaf_mapping, refuse_tune, refuse_baseband, hang;
    unsigned late;             /* half slots lost between clock and kick */
    void (*tamper)(void);      /* runs when the driver samples the clock */
    bool active;
    uint32_t start, end;
    uint16_t entry, ring;
    unsigned channel;
    /* Only with a scan: the front end around the core. */
    bool scanning;
    uint32_t arbiter[3], agc;
    unsigned refuse_mhz, deaf;
} hw;

/* Over the whole program. All three must stay 0. */
static unsigned loud, foreign, unmapped;

static struct {
    unsigned count;
    ble_core_rx_t last;
    uint8_t payload[255];
    uint8_t order[64];
} heard;

static uint32_t to_device(void *context, const volatile void *p)
{
    (void)context;
    return DEVICE + hw.moved + (uint32_t)((const volatile uint8_t *)p - (const volatile uint8_t *)&memory);
}

/* Exchange memory as the core sees it. */
static volatile uint8_t *em(unsigned offset)
{
    for (unsigned m = 0; m < 40; m++) {
        if (!(hw.regs[(0x2c4 + m / 32 * 4) / 4] >> m % 32 & 1))
            continue;
        uint32_t word = hw.regs[(0x204 + 4 * m) / 4];
        uint32_t first = word >> 18 << 2, next = hw.regs[(0x208 + 4 * m) / 4] >> 18 << 2;
        if (offset < first || offset >= next)
            continue;
        uint32_t at = (0x3fc00000u | (word & 0x3ffffu) << 2) + (offset - first);
        if (at >= DEVICE && at < DEVICE + sizeof memory)
            return (volatile uint8_t *)&memory + (at - DEVICE);
    }
    unmapped++;
    static uint8_t nowhere[2];
    return nowhere;
}

static unsigned em16(unsigned offset)
{
    return em(offset)[0] | em(offset + 1)[0] << 8;
}

static void em16_set(unsigned offset, unsigned value)
{
    em(offset)[0] = (uint8_t)value;
    em(offset + 1)[0] = (uint8_t)(value >> 8);
}

static bool expected(unsigned offset)
{
    static const uint16_t OTHERS[] = {0x000, 0x00c, 0x018, 0x01c, 0x024, 0x050, 0x0d0, 0x0e0,
                                      0x100, 0x130, 0x134, 0x138, 0x13c, 0x170, 0x174,
                                      0x2c4, 0x2c8, 0x2d4};
    for (unsigned i = 0; i < sizeof OTHERS / sizeof OTHERS[0]; i++)
        if (offset == OTHERS[i])
            return true;
    if (hw.scanning && (offset == 0x150 || offset == 0x15c || offset == 0x160))
        return true;
    return (offset >= 0x070 && offset <= 0x09c) || (offset >= 0x204 && offset < 0x204 + 160);
}

static void finish(unsigned state, uint32_t status)
{
    em16_set(hw.entry, (em16(hw.entry) & ~0x38u) | state << 3);
    hw.regs[0x010 / 4] |= status;
    hw.active = false;
}

static void kick(uint32_t value)
{
    hw.kicks++;
    hw.entry = (uint16_t)(16 * (value & 0xf));
    unsigned cs = 2 * em16(hw.entry + 8);
    /* What would transmit, or could. */
    if ((em16(cs) & 0x1f) != 8 || em16(cs + 28) || em16(cs + 52) || hw.regs[0x0d0 / 4] ||
        hw.regs[0x2c4 / 4] >> 4 & 1)
        loud++;
    CHECK(!hw.active);
    CHECK(value >> 31);
    CHECK(hw.regs[0] >> 8 & 1);
    CHECK_EQ(em16(hw.entry) & 7, 2);
    CHECK_EQ(em16(hw.entry) >> 3 & 7, 0);
    CHECK_EQ(em16(cs + 12) | (uint32_t)em16(cs + 14) << 16, 0x8e89bed6u);
    CHECK_EQ(em16(cs + 16) | em16(cs + 18) << 16, 0x555555);
    CHECK_EQ(em16(cs + 4) & 0xf, 0); /* 1 Mbit/s both ways */
    CHECK_EQ(em16(cs + 20), 0);      /* no filter */
    unsigned hop = em16(cs + 22), index = hop & 0x3f;
    hw.channel = !(hop >> 15) ? index : index == 39 ? 37 : index + 1;
    unsigned rf = hw.channel == 37 ? 0 : hw.channel == 38 ? 12 : 39;
    CHECK_EQ(2402 + *em((hw.regs[0x078 / 4] & 0x3fff) + rf) + (hw.scanning ? 2 : 0), hw.tuned);
    unsigned length = em16(cs + 32);
    CHECK_EQ(em16(cs + 26), 0x8000 | length);
    hw.start = em16(hw.entry + 2) | (uint32_t)em16(hw.entry + 4) << 16;
    CHECK(hw.start < WRAP);
    unsigned fine = em16(hw.entry + 6); /* counts down from 0x270 */
    CHECK_EQ(fine, 0x270);
    CHECK_EQ(em16(hw.entry + 10), 0x8000 | length);
    hw.end = (hw.start + 2 * length) % WRAP;
    hw.time = (hw.time + hw.late) % WRAP;
    hw.active = true;
    uint32_t ahead = (hw.start - hw.time) % WRAP;
    if (ahead < 2 || ahead > WRAP / 2)
        finish(6, 1u << 6);
}

static void advance(uint32_t half_slots)
{
    hw.time = (hw.time + half_slots) % WRAP;
    if (hw.active && !hw.hang && (hw.time - hw.end) % WRAP < WRAP / 2)
        finish(3, 1u << 5);
}

static uint32_t reg_read(void *context, unsigned offset)
{
    (void)context;
    if (offset == 0x004)
        return hw.regs[1];
    return hw.regs[offset / 4];
}

static void reg_write(void *context, unsigned offset, uint32_t value)
{
    (void)context;
    if (!expected(offset)) {
        foreign++;
        return;
    }
    if (offset == 0x000 && value >> 31) {
        hw.active = false;
        if (!hw.stuck_reset)
            value = 0;
        hw.regs[0x150 / 4] = 0x10;
        hw.regs[0x15c / 4] = hw.regs[0x160 / 4] = 0;
    }
    if (offset == 0x018) {
        hw.regs[0x010 / 4] &= ~value;
        return;
    }
    if (offset == 0x01c) {
        if (!hw.stopped_clock && hw.regs[0] >> 8 & 1)
            advance(1);
        value = hw.time;
        if (hw.tamper)
            hw.tamper();
    }
    if (offset == 0x024)
        hw.ring = (uint16_t)value;
    if (offset == 0x204 && hw.deaf_mapping)
        return;
    hw.regs[offset / 4] = value;
    if (offset == 0x100)
        kick(value);
}

static const ble_core_io_t IO = {reg_read, reg_write};

/* Bluetooth has the front end: the core's side and the arbiter's. */
static bool owned(void)
{
    return (hw.regs[0x150 / 4] & 0xf3) == 0xf3 && hw.regs[0x15c / 4] == 0x8888888fu &&
           !hw.regs[0x160 / 4] && (hw.arbiter[0] & 0x0fffff01u) == 0x0c003c01u &&
           hw.arbiter[1] >> 16 == 1600 && hw.arbiter[2] == 0x00140064u;
}

/* A PDU arrives. `error` are the bits the core sets in the status. */
static void arrive(unsigned header, const uint8_t *payload, int rssi, unsigned error)
{
    if (!hw.active)
        return;
    if (hw.scanning && !owned()) {
        hw.deaf++;
        return;
    }
    unsigned d = hw.ring, next = em16(d), size = header >> 8;
    if (next >> 15) {
        hw.dropped++;
        return;
    }
    CHECK(em16(d + 2) >> 15);
    unsigned data = em16(d + 18);
    for (unsigned i = 0; i < size; i++)
        *em(data + i) = payload[i];
    em16_set(d + 4, header);
    em16_set(d + 6, (rssi & 0xff) | hw.channel << 8);
    em16_set(d + 2, error);
    em16_set(d, next | 0x8000);
    hw.ring = (uint16_t)next;
    hw.regs[0x010 / 4] |= 1u << 2;
}

static bool baseband(void *context)
{
    (void)context;
    return !hw.refuse_baseband;
}

static bool tune(void *context, unsigned mhz)
{
    (void)context;
    hw.tuned = mhz;
    return !hw.refuse_tune;
}

static void receive(void *sink, const ble_core_rx_t *rx)
{
    CHECK(sink == &heard);
    heard.last = *rx;
    memcpy(heard.payload, rx->payload, rx->size);
    if (heard.count < sizeof heard.order && rx->size)
        heard.order[heard.count] = rx->payload[0];
    heard.count++;
}

/* Made-up values: the real ones are not measured yet. */
static const ble_core_field_t FIELDS[] = {{0x080, 0xff, 0x11}, {0x0e0, 0x3ff, 0x123}};

static ble_core_config_t config(void)
{
    return (ble_core_config_t){.sink = &heard, .io = &IO, .address = to_device,
                               .baseband = baseband, .tune = tune, .receive = receive,
                               .radio = FIELDS, .radio_count = 2};
}

static void power_up(void)
{
    memset(&hw, 0, sizeof hw);
    memset(&heard, 0, sizeof heard);
    memset((void *)&memory, 0xee, sizeof memory);
    hw.regs[1] = BLE_CORE_VERSION;
    hw.regs[0x0d0 / 4] = 0xffffffffu;
    hw.regs[0x080 / 4] = 0xabcdef00u;
}

static ble_core_status_t start(void)
{
    ble_core_config_t c = config();
    return ble_core_start(&core, &c, &memory);
}

/* The core can no longer reach memory or run an event. */
static void check_off(void)
{
    CHECK(!core.on && !core.running);
    CHECK_EQ(hw.regs[0x2c4 / 4] | hw.regs[0x2c8 / 4], 0);
    CHECK_EQ(hw.regs[0] >> 8 & 1, 0);
    CHECK(!hw.active);
    CHECK_EQ(ble_core_listen(&core, 37, 10), BLE_CORE_OFF);
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_OFF);
}

static void test_start(void)
{
    power_up();
    CHECK_EQ(start(), BLE_CORE_OK);
    CHECK_EQ(hw.regs[0x0d0 / 4], 0);
    CHECK_EQ(hw.regs[0x080 / 4], 0xabcdef11u);
    CHECK_EQ(hw.regs[0x2c4 / 4], 0x03fc000bu);
    CHECK_EQ(hw.regs[0x2c8 / 4], 0);
    for (unsigned m = 1; m < 40; m++) /* ascending, in steps of 1 KiB */
        CHECK(hw.regs[(0x204 + 4 * m) / 4] >> 18 >= hw.regs[(0x200 + 4 * m) / 4] >> 18);
    CHECK_EQ(hw.regs[(0x204 + 4 * 4) / 4] >> 18 << 2, 0x1400); /* the ring's segment ends here */
    CHECK_EQ(hw.regs[0] & 0x600, 0); /* damaged PDUs are reported */
    /* The lists are empty and lie in zeroed memory. */
    CHECK_EQ(hw.regs[0x130 / 4] >> 16, 0);
    CHECK_EQ(em16(hw.regs[0x130 / 4]), 0);
    CHECK_EQ(hw.kicks, 0);

    power_up();
    hw.stuck_reset = true;
    CHECK_EQ(start(), BLE_CORE_NO_RESET);
    power_up();
    hw.regs[1]++;
    CHECK_EQ(start(), BLE_CORE_WRONG_CORE);
    check_off();
    power_up();
    hw.stopped_clock = true;
    CHECK_EQ(start(), BLE_CORE_NO_CLOCK);
    check_off();
    power_up();
    hw.deaf_mapping = true;
    CHECK_EQ(start(), BLE_CORE_NOT_MAPPED);
    check_off();
    power_up();
    hw.refuse_baseband = true;
    CHECK_EQ(start(), BLE_CORE_NO_RADIO);
    check_off();
}

static void test_bad_config(void)
{
    /* Memory outside the mapping unit's 1 MiB, or not aligned. */
    static const uint32_t MOVED[] = {0x00080000u, (uint32_t)-0x000a0000, 0x00070000u - 0x200, 2};
    for (unsigned i = 0; i < sizeof MOVED / sizeof MOVED[0]; i++) {
        power_up();
        hw.moved = MOVED[i];
        CHECK_EQ(start(), BLE_CORE_BAD_ARGS);
        check_off();
    }
    power_up();
    ble_core_config_t c = config();
    c.radio_count = 0;
    CHECK_EQ(ble_core_start(&core, &c, &memory), BLE_CORE_BAD_ARGS);
    c = config();
    c.tune = NULL;
    CHECK_EQ(ble_core_start(&core, &c, &memory), BLE_CORE_BAD_ARGS);
    /* Only radio registers may be set from outside. */
    static const ble_core_field_t WRONG[] = {{0x0d0, 1, 1}, {0x100, ~0u, 1}, {0x06c, 1, 1},
                                             {0x0a0, 1, 1}, {0x081, 1, 1}, {0x080, 1, 2}};
    for (unsigned i = 0; i < sizeof WRONG / sizeof WRONG[0]; i++) {
        power_up();
        c = config();
        c.radio = &WRONG[i];
        c.radio_count = 1;
        CHECK_EQ(ble_core_start(&core, &c, &memory), BLE_CORE_BAD_ARGS);
        CHECK_EQ(hw.regs[0x0d0 / 4], 0);
        CHECK_EQ(hw.kicks, 0);
    }
}

static void test_receive(void)
{
    uint8_t pdu[255];
    for (unsigned i = 0; i < sizeof pdu; i++)
        pdu[i] = (uint8_t)(i + 1);
    power_up();
    hw.time = WRAP - 90; /* the clock wraps during the run */
    CHECK_EQ(start(), BLE_CORE_OK);
    for (unsigned n = 0; n < 40; n++) {
        unsigned channel = 37 + n % 3;
        CHECK_EQ(ble_core_listen(&core, channel, 10), BLE_CORE_OK);
        CHECK_EQ(hw.tuned, channel == 37 ? 2402 : channel == 38 ? 2426 : 2480);
        CHECK_EQ(hw.channel, channel);
        CHECK_EQ(ble_core_listen(&core, channel, 10), BLE_CORE_BUSY);
        arrive(0x2540, pdu, -61, 0); /* 37 octets, TxAdd */
        CHECK_EQ(ble_core_poll(&core), BLE_CORE_OK);
        CHECK(core.running);
        CHECK_EQ(heard.count, n + 1);
        CHECK_EQ(heard.last.channel, channel);
        CHECK_EQ(heard.last.rssi, -61);
        CHECK_EQ(heard.last.size, 37);
        CHECK(heard.last.tx_random && !heard.last.rx_random);
        CHECK(!memcmp(heard.payload, pdu, 37));
        advance(40);
        CHECK_EQ(ble_core_poll(&core), BLE_CORE_OK);
        CHECK(!core.running);
    }
    CHECK_EQ(core.stats.events, 40);
    CHECK_EQ(core.stats.good, 40);

    /* Extremes: the longest PDU, an empty one, the last PDU of an event. */
    CHECK_EQ(ble_core_listen(&core, 37, BLE_CORE_SLOTS), BLE_CORE_OK);
    arrive(0xff87, pdu, -128, 0);
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_OK);
    CHECK_EQ(heard.last.type, 7);
    CHECK(heard.last.rx_random && !heard.last.tx_random);
    CHECK_EQ(heard.last.rssi, -128);
    CHECK(!memcmp(heard.payload, pdu, 255));
    arrive(0x0000, pdu, 5, 0);
    advance(2 * BLE_CORE_SLOTS + 8);
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_OK);
    CHECK(!core.running);
    CHECK_EQ(heard.last.size, 0);
    CHECK_EQ(heard.last.rssi, 5);
    CHECK_EQ(core.stats.overrun, 0);
}

static void test_errors(void)
{
    uint8_t pdu[255] = {0};
    power_up();
    CHECK_EQ(start(), BLE_CORE_OK);
    CHECK_EQ(ble_core_listen(&core, 38, 100), BLE_CORE_OK);
    arrive(0x0600, pdu, -90, 1 << 3);
    arrive(0x0600, pdu, -90, 1 << 0);
    arrive(0x0600, pdu, -90, 1 << 3 | 1 << 2);
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_OK);
    CHECK_EQ(core.stats.bad_crc, 1);
    CHECK_EQ(core.stats.bad, 2);
    CHECK_EQ(heard.count, 0);

    /* A full ring loses the newest PDUs, keeps the order and recovers. */
    for (unsigned i = 0; i < BLE_CORE_BUFFERS + 2; i++) {
        pdu[0] = (uint8_t)(i + 1);
        arrive(0x0600, pdu, -70, 0);
    }
    CHECK_EQ(hw.dropped, 2);
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_OK);
    CHECK_EQ(heard.count, BLE_CORE_BUFFERS);
    for (unsigned i = 0; i < BLE_CORE_BUFFERS; i++)
        CHECK_EQ(heard.order[i], i + 1);
    arrive(0x0600, pdu, -70, 0);
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_OK);
    CHECK_EQ(heard.count, BLE_CORE_BUFFERS + 1);

    /* The core wrote more than it should have. */
    memory.buffer[core.head][0x110 - 4] ^= 1;
    arrive(0x0600, pdu, -70, 0);
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_OK);
    CHECK_EQ(core.stats.overrun, 1);
    CHECK_EQ(heard.count, BLE_CORE_BUFFERS + 1);
}

static void test_events(void)
{
    power_up();
    CHECK_EQ(start(), BLE_CORE_OK);
    CHECK_EQ(ble_core_listen(&core, 36, 10), BLE_CORE_BAD_ARGS);
    CHECK_EQ(ble_core_listen(&core, 40, 10), BLE_CORE_BAD_ARGS);
    CHECK_EQ(ble_core_listen(&core, 37, 0), BLE_CORE_BAD_ARGS);
    CHECK_EQ(ble_core_listen(&core, 37, BLE_CORE_SLOTS + 1), BLE_CORE_BAD_ARGS);
    CHECK_EQ(hw.kicks, 0);
    hw.refuse_tune = true;
    CHECK_EQ(ble_core_listen(&core, 37, 10), BLE_CORE_NO_RADIO);
    CHECK_EQ(hw.kicks, 0);
    hw.refuse_tune = false;

    hw.late = 10;
    CHECK_EQ(ble_core_listen(&core, 37, 10), BLE_CORE_OK);
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_OK);
    CHECK(!core.running);
    CHECK_EQ(core.stats.missed, 1);
    CHECK_EQ(core.stats.events, 0);
    hw.late = 0;

    hw.hang = true;
    CHECK_EQ(ble_core_listen(&core, 37, 10), BLE_CORE_OK);
    advance(30);
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_OK);
    advance(60);
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_STALLED);
    check_off();

    power_up();
    CHECK_EQ(start(), BLE_CORE_OK);
    CHECK_EQ(ble_core_listen(&core, 37, 10), BLE_CORE_OK);
    hw.regs[0x060 / 4] = 0x1234;
    hw.regs[0x010 / 4] |= 1u << 8;
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_FAULT);
    CHECK_EQ(core.stats.error, 0x1234);
    check_off();

    power_up();
    CHECK_EQ(start(), BLE_CORE_OK);
    CHECK_EQ(ble_core_listen(&core, 39, 10), BLE_CORE_OK);
    ble_core_stop(&core);
    check_off();
}

/* Each of these makes the control structure or the core able to
 * transmit after the driver wrote it and before the kick. */
static void active_scan(void) { memory.control[0] = 9 | 0x20; }
static void advertising(void) { memory.control[0] = 4; }
static void descriptor(void) { memory.control[14] = 0x1400; }
static void second_descriptor(void) { memory.control[26] = 0x1400; }
static void test_mode(void) { hw.regs[0x0d0 / 4] = 1u << 15; }
static void transmit_segment(void) { hw.regs[0x2c4 / 4] |= 1u << 4; }
static void other_entry(void) { memory.table[8 * 9] = 2; memory.table[8 * 9 + 4] = 0x22d; }

static void test_quiet(void)
{
    static void (*const TAMPER[])(void) = {active_scan, advertising, descriptor,
                                           second_descriptor, test_mode, transmit_segment,
                                           other_entry};
    for (unsigned i = 0; i < sizeof TAMPER / sizeof TAMPER[0]; i++) {
        power_up();
        CHECK_EQ(start(), BLE_CORE_OK);
        hw.tamper = TAMPER[i];
        CHECK_EQ(ble_core_listen(&core, 37, 10), BLE_CORE_LOUD);
        CHECK_EQ(hw.kicks, 0);
        hw.tamper = NULL;
        check_off();
    }
    /* A transmit interrupt switches the core off at once. */
    power_up();
    CHECK_EQ(start(), BLE_CORE_OK);
    CHECK_EQ(ble_core_listen(&core, 37, 10), BLE_CORE_OK);
    hw.regs[0x010 / 4] |= 1u << 1;
    CHECK_EQ(ble_core_poll(&core), BLE_CORE_SENT);
    check_off();
}

/* ---- the scan ---- */
static uint32_t *around(uint32_t a)
{
    return a == 0x60035084u ? &hw.arbiter[0] : a == 0x60035098u ? &hw.arbiter[1] :
           a == 0x6003509cu ? &hw.arbiter[2] : a == 0x6001c010u ? &hw.agc : NULL;
}

static uint32_t scan_read(void *context, uint32_t a)
{
    if (a >= BLE_CORE_BASE && a < BLE_CORE_BASE + 0x400)
        return reg_read(context, a - BLE_CORE_BASE);
    if (around(a))
        return *around(a);
    foreign++;
    return 0;
}

static void scan_write(void *context, uint32_t a, uint32_t value)
{
    if (a >= BLE_CORE_BASE && a < BLE_CORE_BASE + 0x400)
        reg_write(context, a - BLE_CORE_BASE, value);
    else if (around(a))
        *around(a) = value;
    else
        foreign++;
}

static bool scan_tune(void *context, unsigned mhz)
{
    CHECK(context == &hw);
    hw.tuned = mhz;
    return mhz != hw.refuse_mhz;
}

static const uint32_t FOUND[3] = {0xa0003202u, 0x00001234u, 0x55u};
static const ble_scan_field_t AGC[] = {{0x6001c010u, 0x0ff0u, 0x0120u}};

static ble_scan_config_t scan_config(void)
{
    static const ble_scan_io_t SCAN_IO = {scan_read, scan_write};
    return (ble_scan_config_t){.context = &hw, .sink = &heard, .io = &SCAN_IO, .address = to_device,
                               .tune = scan_tune, .receive = receive, .baseband = AGC,
                               .baseband_count = 1, .channels = BLE_SCAN_ALL, .slots = 10};
}

static ble_core_status_t scan_start(unsigned channels)
{
    ble_scan_config_t c = scan_config();
    c.channels = channels;
    return ble_scan_start(&scan, &c, &memory);
}

static void scan_power_up(void)
{
    power_up();
    hw.scanning = true;
    memcpy(hw.arbiter, FOUND, sizeof FOUND);
    hw.agc = 0xf00fu;
}

static void check_scan_off(void)
{
    CHECK(!scan.on && !scan.core.on);
    CHECK(!memcmp(hw.arbiter, FOUND, sizeof FOUND));
    CHECK(!hw.active);
    CHECK_EQ(hw.regs[0] >> 8 & 1, 0);
    CHECK_EQ(ble_scan_poll(&scan), BLE_CORE_OFF);
}

static void test_scan(void)
{
    static const uint8_t PDU[6] = {1, 2, 3, 4, 5, 6};
    static const struct { unsigned mask, count, channel[3]; } PLAN[] = {
        {BLE_SCAN_ALL, 3, {37, 38, 39}}, {BLE_SCAN_37 | BLE_SCAN_39, 2, {37, 39}}, {BLE_SCAN_38, 1, {38}}};
    for (unsigned p = 0; p < sizeof PLAN / sizeof PLAN[0]; p++) {
        scan_power_up();
        CHECK_EQ(scan_start(PLAN[p].mask), BLE_CORE_OK);
        CHECK_EQ(hw.agc, 0xf12fu);
        CHECK_EQ(hw.arbiter[0], 0xac003c03u); /* its other bits stay */
        CHECK_EQ(hw.arbiter[1], 0x06401234u);
        CHECK_EQ(hw.regs[0x080 / 4], 0xab40ef00u);
        CHECK_EQ(hw.regs[0x0e0 / 4], 0x01f4012cu);
        for (unsigned n = 0; n < 7; n++) {
            unsigned channel = PLAN[p].channel[n % PLAN[p].count];
            CHECK_EQ(hw.channel, channel);
            CHECK_EQ(hw.tuned, channel == 37 ? 2404 : channel == 38 ? 2428 : 2482);
            CHECK_EQ(scan.channel, channel);
            arrive(0x0600, PDU, -70, 0);
            CHECK_EQ(ble_scan_poll(&scan), BLE_CORE_OK);
            CHECK_EQ(heard.count, n + 1);
            CHECK_EQ(heard.last.channel, channel);
            CHECK_EQ(hw.kicks, n + 1);
            advance(40);
            CHECK_EQ(ble_scan_poll(&scan), BLE_CORE_OK);
            CHECK_EQ(hw.kicks, n + 2);
        }
        CHECK_EQ(scan.core.stats.good, 7);
        CHECK_EQ(hw.deaf, 0);
        ble_scan_stop(&scan);
        check_scan_off();
    }
}

static void test_scan_failures(void)
{
    static const ble_scan_field_t WRONG[] = {
        {0x6001100cu, 1, 1}, {0x60011018u, 1, 1}, {0x60011008u, 1u << 17, 0}, {0x60011008u, 1u << 22, 0},
        {0x60006120u, 1, 1}, {0x60031100u, 1, 1}, {0x600110e0u, 1, 1}, {0x6001c1ccu, 1, 1},
        {0x6001c011u, 1, 1}, {0x6001c010u, 1, 3}};
    for (unsigned i = 0; i < sizeof WRONG / sizeof WRONG[0]; i++) {
        scan_power_up();
        ble_scan_config_t c = scan_config();
        c.baseband = &WRONG[i];
        CHECK_EQ(ble_scan_start(&scan, &c, &memory), BLE_CORE_BAD_ARGS);
        check_scan_off();
    }
    scan_power_up();
    CHECK_EQ(scan_start(0), BLE_CORE_BAD_ARGS);
    CHECK_EQ(scan_start(8), BLE_CORE_BAD_ARGS);
    ble_scan_config_t c = scan_config();
    c.slots = 0;
    CHECK_EQ(ble_scan_start(&scan, &c, &memory), BLE_CORE_BAD_ARGS);
    c = scan_config();
    c.tune = NULL;
    CHECK_EQ(ble_scan_start(&scan, &c, &memory), BLE_CORE_BAD_ARGS);
    check_scan_off();

    hw.regs[1]++;
    CHECK_EQ(scan_start(BLE_SCAN_ALL), BLE_CORE_WRONG_CORE);
    check_scan_off();
    scan_power_up();
    hw.refuse_mhz = 2404;
    CHECK_EQ(scan_start(BLE_SCAN_ALL), BLE_CORE_NO_RADIO);
    CHECK_EQ(hw.kicks, 0);
    check_scan_off();
    /* A later channel cannot be tuned. */
    scan_power_up();
    hw.refuse_mhz = 2428;
    CHECK_EQ(scan_start(BLE_SCAN_ALL), BLE_CORE_OK);
    advance(40);
    CHECK_EQ(ble_scan_poll(&scan), BLE_CORE_NO_RADIO);
    CHECK_EQ(hw.kicks, 1);
    check_scan_off();
    /* The core fails, and a transmit interrupt. */
    for (unsigned bit = 1; bit <= 8; bit += 7) {
        scan_power_up();
        CHECK_EQ(scan_start(BLE_SCAN_ALL), BLE_CORE_OK);
        hw.regs[0x010 / 4] |= 1u << bit;
        CHECK_EQ(ble_scan_poll(&scan), bit == 1 ? BLE_CORE_SENT : BLE_CORE_FAULT);
        check_scan_off();
    }
}

int main(void)
{
    test_start();
    test_bad_config();
    test_receive();
    test_errors();
    test_events();
    test_quiet();
    test_scan();
    test_scan_failures();
    CHECK_EQ(loud, 0);
    CHECK_EQ(foreign, 0);
    CHECK_EQ(unmapped, 0);
    TEST_END();
}
