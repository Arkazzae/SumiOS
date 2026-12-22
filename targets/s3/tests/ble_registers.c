#include "ble_registers.h"
#if S3_BLE_TX
#include <assert.h>
#include <string.h>

enum { DEVICE = 0x3fc90000u, WRAP = 0x10000000, TIFS = 300, RUNNING = 4 /* the driver's */ };
#define NEVER UINT64_MAX

registers_t hw;
uint32_t registers_epoch;
ble_peripheral_t driver;
ble_peripheral_memory_t driver_memory;
static core_t *core_;

static uint32_t *reg(unsigned offset)
{
    return &hw.regs[offset / 4];
}

/* Exchange memory as the core sees it. */
static volatile uint8_t *em(unsigned offset)
{
    static uint8_t nowhere[2];
    for (unsigned m = 0; m < 40; m++) {
        if (!(*reg(0x2c4 + m / 32 * 4) >> m % 32 & 1))
            continue;
        uint32_t word = *reg(0x204 + 4 * m), first = word >> 18 << 2, next = *reg(0x208 + 4 * m) >> 18 << 2;
        uint32_t at = (0x3fc00000u | (word & 0x3ffffu) << 2) + (offset - first);
        if (offset >= first && offset < next && at >= DEVICE && at < DEVICE + sizeof driver_memory)
            return (volatile uint8_t *)&driver_memory + (at - DEVICE);
    }
    hw.unmapped++;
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

static uint32_t slots_at(uint64_t half_us)
{
    return (uint32_t)((half_us / 625 + hw.base) % WRAP);
}

static void state(unsigned value)
{
    em16_set(hw.entry, (em16(hw.entry) & ~0x38u) | value << 3);
}

/* Only enabled bits latch, as far as anybody knows. */
static void raise_(uint32_t bit)
{
    if (!(*reg(0x00c) & bit))
        return;
    if (!*reg(0x010))
        hw.raised = hw.now;
    *reg(0x010) |= bit;
}

static bool due(void)
{
    return *reg(0x010) & *reg(0x00c) && !hw.held && !hw.serving;
}

static void serve(void)
{
    while (due() && hw.now >= hw.raised + hw.latency) {
        hw.serving = true;
        ble_peripheral_interrupt(&driver);
        hw.serving = false;
        hw.raised = hw.now;
    }
}

/* Whoever sends goes through here. */
static void air(void)
{
    hw.sent++;
    if (!hw.vouched || hw.silent || (hw.hop >> 16 & 0xff) != 0x42 || hw.hop >> 25 & 1 || *reg(0x0d0) ||
        hw.power > 32)
        hw.loud++;
}

static bool counts_down(unsigned *left)
{
    return *left && !--*left;
}

static void end(void)
{
    hw.active = false;
    if (hw.hanging)
        return;
    state(hw.aborted ? 4 : 3);
    raise_(1u << 5);
}

static uint64_t time_of(unsigned bytes) /* half us, with the preamble */
{
    return (bytes + 1) * 16;
}

static uint8_t mapped_channel(unsigned hop, unsigned low, unsigned high, unsigned last)
{
    /* The core steps and applies the map. */
    uint8_t map[5] = {(uint8_t)low, (uint8_t)(low >> 8), (uint8_t)high, (uint8_t)(high >> 8), (uint8_t)(last & 0x1f)};
    return ble_channel_1((uint8_t)(((hop & 0x3f) + (hop >> 15 ? hop >> 8 & 0x1f : 0)) % 37), map);
}

static void open_event(void)
{
    unsigned cs = hw.cs, hop = em16(cs + 22), format = em16(cs) & 0x1f;
    hw.scheduled = false;
    hw.active = true;
    hw.synced = hw.more = false;
    hw.bad = 0;
    hw.hanging = counts_down(&hw.hang);
    hw.limit = hw.opening + em16(cs + 32) * 1250u - 120;
    hw.send = (uint16_t)em16(cs + 28);
    state(2);
    /* The front end is Bluetooth's and set up. */
    if ((*reg(0x150) & 3) != 3 || (hw.arbiter >> 24 & 15) != 12 || (hw.path >> 23 & 63) != 4 ||
        (hw.top >> 15 & 127) != 76 || (hw.agc_base >> 17 & 255) != 6 || (hw.ladder >> 16 & 255) != 6)
        hw.loud++;
    if (counts_down(&hw.fault)) {
        *reg(0x060) = 0x20;
        hw.active = false;
        raise_(1u << 8);
        return;
    }
    if (format == 4) {
        unsigned index = hop & 0x3f, map = em16(cs + 38) >> 5 & 7;
        hw.channel = !(hop >> 15) ? (uint8_t)index : index == 39 ? 37 : (uint8_t)(index + 1);
        if (map != 1u << (hw.channel - 37))
            hw.loud++;
        air();
        unsigned size = em16(hw.send + 2) >> 8;
        hw.expected = hw.opening + time_of(4 + 2 + size + 3) + TIFS;
        hw.close = hw.lingers ? hw.limit : hw.expected + 160;
    } else if (format == 3) {
        unsigned window = em16(cs + 26);
        hw.channel = mapped_channel(hop, em16(cs + 34), em16(cs + 36), em16(cs + 38));
        hw.close = hw.opening + (window >> 15 ? (window & 0x3fff) * 1250ull : window * 2ull * hw.window_unit);
        if (hw.close > hw.limit)
            hw.close = hw.limit;
    } else {
        hw.loud++;
    }
    unsigned c = hw.channel, rf = c == 37 ? 0 : c == 38 ? 12 : c == 39 ? 39 : c < 11 ? c + 1 : c + 2;
    if (*em((*reg(0x078) & 0x3fff) + rf) != 2 * rf)
        hw.loud++;
}

static void descriptor(unsigned status, const uint8_t *pdu, uint64_t stamp)
{
    unsigned d = hw.ring, next = em16(d), size = pdu ? pdu[1] : 0, data = em16(d + 18);
    assert(em16(d + 2) >> 15 && !(next >> 15));
    for (unsigned i = 0; i < size; i++)
        *em(data + i) = pdu[2 + i];
    if (hw.overrun) {
        *em(data - 5 + 0x10f) = 0;
        hw.overrun = false;
    }
    em16_set(d + 4, pdu ? pdu[0] | pdu[1] << 8 : 0);
    em16_set(d + 6, hw.channel << 8);
    uint32_t slots = slots_at(stamp);
    em16_set(d + 8, slots & 0xffff);
    em16_set(d + 10, slots >> 16);
    em16_set(d + 12, 624 - (unsigned)(stamp % 625));
    em16_set(d + 2, status);
    em16_set(d, next | 0x8000);
    hw.ring = (uint16_t)next;
    raise_(1u << 2);
}

static bool room(void)
{
    return !(em16(hw.ring) >> 15);
}

static uint64_t next_change(void)
{
    uint64_t next = NEVER;
    if (hw.timing && hw.timer_at < next)
        next = hw.timer_at;
    if (hw.scheduled && hw.opening < next)
        next = hw.opening;
    if (hw.active && !hw.hanging && hw.close < next)
        next = hw.close;
    if (due() && hw.raised + hw.latency < next)
        next = hw.raised + hw.latency;
    if (hw.act && !hw.held && !hw.serving && hw.moment < next)
        next = hw.moment;
    return next < hw.now ? hw.now : next;
}

void registers_run(uint64_t until)
{
    for (;;) {
        uint64_t next = next_change();
        if (next > until)
            break;
        hw.now = next;
        if (hw.act && !hw.held && !hw.serving && hw.now >= hw.moment) {
            void (*act)(void) = hw.act;
            hw.act = NULL;
            act();
        } else if (hw.timing && hw.now >= hw.timer_at) {
            hw.timing = false;
            raise_(1u << 11);
        } else if (hw.scheduled && hw.now >= hw.opening) {
            open_event();
        } else if (hw.active && !hw.hanging && hw.now >= hw.close) {
            if ((em16(hw.cs) & 0x1f) == 3 && !hw.synced && room())
                descriptor(0x1041, NULL, hw.now);
            end();
        }
        serve();
    }
    if (until > hw.now)
        hw.now = until;
    if (core_) {
        core_->clock = (uint32_t)(hw.now >> 1);
        if (hw.restarts_clock) /* as the driver counts it */
            core_->clock = (uint32_t)(((driver.slots + (slots_at(hw.now) - driver.clock) % WRAP) * 625 +
                                       hw.now % 625) >> 1);
        core_->event = driver.event;
        core_->running = driver.state == RUNNING && !hw.scheduled; /* also until the interrupt */
    }
}

static void kick(uint32_t value)
{
    hw.kicks++;
    assert(value >> 31 && *reg(0) >> 8 & 1);
    assert(!hw.active && !hw.scheduled);
    hw.left += hw.armed || *reg(0) >> 25 & 1;
    hw.entry = (uint16_t)(16 * (value & 15));
    unsigned word = em16(hw.entry), fine = em16(hw.entry + 6);
    hw.cs = (uint16_t)(2 * em16(hw.entry + 8));
    assert((word & 7) == 2 && !(word >> 3 & 7) && fine <= 624);
    uint32_t ahead = ((em16(hw.entry + 2) | (uint32_t)em16(hw.entry + 4) << 16) - slots_at(hw.now)) % WRAP;
    int64_t slots = ahead > WRAP / 2 ? (int64_t)ahead - WRAP : ahead;
    hw.opening = (hw.now / 625 + (uint64_t)slots) * 625 + 624 - fine;
    if (counts_down(&hw.skip)) {
        state(6);
        raise_(1u << 6);
        return;
    }
    if ((int64_t)(hw.opening - hw.now) < 2 * 153 || counts_down(&hw.forget)) {
        /* Measured: not a word, and the entry stays in state 1. That it can
         * still begin later is the assumption to be safe with. */
        hw.late++;
        hw.armed = true;
        state(1);
        return;
    }
    hw.aborted = false;
    hw.scheduled = true;
    state(1);
}

static uint32_t read_(void *context, uint32_t address)
{
    (void)context;
    switch (address) {
    case 0x60035084u: return hw.arbiter;
    case 0x60011008u: return hw.path;
    case 0x6001c0a4u: return hw.top;
    case 0x6001c0d0u: return hw.agc_base;
    case 0x60011848u: return hw.ladder;
    case 0x6000e0c4u: return hw.hop;
    }
    assert(address >= BLE_CORE_BASE && address < BLE_CORE_BASE + 0x400);
    if (address == BLE_CORE_BASE + 0x004 && hw.wrong_core)
        return 0;
    return *reg(address - BLE_CORE_BASE);
}

/* The bits a field may change; the rest must be written back as found. */
static void field(uint32_t *word, uint32_t mask, uint32_t value)
{
    hw.foreign += ((*word ^ value) & ~mask) != 0;
    *word = value;
}

static bool expected(unsigned offset)
{
    static const uint16_t OTHERS[] = {0x000, 0x00c, 0x018, 0x01c, 0x024, 0x050, 0x0d0, 0x0e0, 0x0ec, 0x0f0, 0x100,
                                      0x130, 0x134, 0x138, 0x13c, 0x150, 0x170, 0x174, 0x2c4, 0x2c8, 0x2d4};
    for (unsigned i = 0; i < sizeof OTHERS / sizeof OTHERS[0]; i++)
        if (offset == OTHERS[i])
            return true;
    return (offset >= 0x070 && offset <= 0x09c) || (offset >= 0x204 && offset < 0x204 + 160);
}

static void write_(void *context, uint32_t address, uint32_t value)
{
    (void)context;
    switch (address) {
    case 0x60035084u: field(&hw.arbiter, 0x0f000000u, value); return;
    case 0x60011008u: field(&hw.path, 0x1f800000u, value); return;
    case 0x6001c0a4u: field(&hw.top, 0x003f8000u, value); return;
    case 0x6001c0d0u: field(&hw.agc_base, 0x01fe0000u, value); return;
    case 0x60011848u: field(&hw.ladder, 0x00ff0000u, value); return;
    }
    unsigned offset = address - BLE_CORE_BASE;
    if (address < BLE_CORE_BASE || offset >= 0x400 || !expected(offset)) {
        hw.foreign++;
        return;
    }
    if (offset == 0x018) {
        *reg(0x010) &= ~value;
        return;
    }
    if (offset == 0x000) {
        if (value >> 31) {
            hw.resets++;
            hw.cut += hw.active && !hw.silent;
            hw.active = hw.scheduled = hw.armed = hw.timing = hw.hanging = false;
            *reg(0x010) = 0;
            *reg(0x150) = 0x10;
            if (hw.restarts_clock)
                hw.base = WRAP - hw.now / 625 % WRAP;
            value = hw.stuck_reset ? value : 0;
        }
        if (value >> 25 & 1 && hw.active && !hw.ignores_abort && !hw.aborted) {
            hw.aborted = true;
            hw.close = hw.now + 40;
        }
    }
    if (offset == 0x01c) {
        /* Reading the time takes time: half a us. */
        if (!hw.stopped_clock && *reg(0) >> 8 & 1)
            registers_run(hw.now + 1);
        value = slots_at(hw.now);
        *reg(0x020) = 624 - (uint32_t)(hw.now % 625);
    }
    if (offset == 0x024)
        hw.ring = (uint16_t)value;
    if (offset == 0x204 && hw.deaf_mapping)
        return;
    *reg(offset) = value;
    if (offset == 0x0f0 && hw.stalls && (*reg(0x0ec) - slots_at(hw.now)) % WRAP <= 1 && ++hw.settings % 2)
        registers_run(hw.now + 1250);
    if (offset == 0x00c && value >> 11 & 1) {
        uint32_t ahead = (*reg(0x0ec) - slots_at(hw.now)) % WRAP;
        uint64_t at = (hw.now / 625 + ahead) * 625 + 624 - *reg(0x0f0);
        hw.timer_at = at > hw.now ? at : at + 625ull * WRAP; /* missed: a day later */
        hw.timing = true;
    } else if (offset == 0x00c) {
        hw.timing = false;
    }
    if (offset == 0x100)
        kick(value);
}

/* The hooks. */

static const ble_scan_io_t IO = {read_, write_};

static uint32_t to_device(void *context, const volatile void *p)
{
    (void)context;
    return DEVICE + (uint32_t)((const volatile uint8_t *)p - (const volatile uint8_t *)&driver_memory);
}

static uint32_t hold(void *context)
{
    (void)context;
    return hw.held++;
}

static void restore(void *context, uint32_t held)
{
    (void)context;
    assert(hw.held == held + 1);
    hw.held = held;
    serve();
}

static void notify(void *context)
{
    (void)context;
    if (core_)
        core_->notified++;
}

static void spin(void *context)
{
    (void)context;
    if (!hw.held)
        registers_run(hw.now + 2);
}

/* As phy_hop_fill: it ends every statement of power. */
static bool fill(void *context)
{
    (void)context;
    hw.vouched = false;
    hw.loud += !hw.silent; /* the transmitter must be held off meanwhile */
    if (hw.no_fill)
        return false;
    hw.hop = (hw.hop & ~0x02ff0000u) | (hw.software_tunes ? 1u << 25 : 0) | 0x42u << 16;
    return true;
}

static bool vouch(void *context)
{
    (void)context;
    hw.vouched = true;
    hw.silent = false;
    return !hw.no_vouch; /* what a failure leaves behind is up to the driver */
}

static int power(void *context, unsigned mhz, unsigned gain)
{
    (void)context;
    assert(mhz >= 2402 && mhz <= 2480 && !(mhz & 1) && gain == 7);
    return hw.vouched && !hw.silent && !hw.no_power ? hw.power : BLE_PERIPHERAL_NO_POWER;
}

static void silence(void *context)
{
    (void)context;
    hw.silent = true;
    hw.vouched = false;
}

/* Made-up values: the real ones are not measured. */
static const ble_core_field_t SENDING[] = {{0x080, 0xff, 0x11}, {0x090, 0x7f, 0x22}};

ble_peripheral_config_t registers_config(ble_ll_t *ll)
{
    return (ble_peripheral_config_t){
        .ll = ll, .io = &IO, .address = to_device, .hold = hold, .restore = restore, .notify = notify,
        .spin = spin, .fill = fill, .vouch = vouch, .power = power, .silence = silence,
        .timing = SENDING, .timing_count = 2, .gain = 7, .ppm = 100, .latency = 30};
}

void registers_reset(void)
{
    memset(&hw, 0, sizeof hw);
    memset((void *)&driver_memory, 0xee, sizeof driver_memory);
    hw.now = 625ull * registers_epoch;
    hw.window_unit = 1;
    hw.deaf = 100;
    hw.latency = 6;
    hw.silent = true;
    hw.hop = 0xc3440000u;
    hw.arbiter = 0xa0003202u;
    hw.path = hw.top = hw.agc_base = hw.ladder = 0x5a5a5a5au;
    *reg(0x004) = BLE_CORE_VERSION;
    *reg(0x0d0) = 0xffffffffu;
    core_ = NULL;
}

bool registers_off(void)
{
    static const uint8_t none[sizeof driver_memory.control];
    return !*reg(0x2c4) && !*reg(0x2c8) && !(*reg(0) >> 8 & 1) && !*reg(0x00c) && !hw.active && !hw.scheduled &&
           !hw.armed && hw.silent && !hw.vouched && (hw.arbiter >> 24 & 15) == 0 &&
           !memcmp((const void *)driver_memory.control, none, sizeof none);
}

/* What ble_core.h promises. */

void core_init(core_t *core, ble_ll_t *ll, ble_radio_t *radio, uint16_t ppm, uint16_t lead)
{
    (void)lead; /* the driver knows its own */
    memset(core, 0, sizeof *core);
    core->ll = ll;
    registers_reset();
    core_ = core;
    ble_peripheral_config_t c = registers_config(ll);
    c.ppm = ppm;
    ble_core_status_t s = ble_peripheral_start(&driver, &c, &driver_memory, radio);
    assert(s == BLE_CORE_OK);
    (void)s;
}

static uint64_t half_us(const core_t *core, uint32_t time)
{
    return hw.now + (int64_t)(int32_t)(time - core->clock) * 2 - (hw.now & 1);
}

void core_goto(core_t *core, uint32_t time)
{
    registers_run((int32_t)(time - core->clock) > 0 ? half_us(core, time) : hw.now);
}

static void frame(core_packet_t *out, const uint8_t *pdu, uint64_t at)
{
    unsigned cs = hw.cs;
    core_frame(out, em16(cs + 12) | (uint32_t)em16(cs + 14) << 16, em16(cs + 16) | (uint32_t)em16(cs + 18) << 16,
               hw.channel, pdu, 2u + pdu[1]);
    out->time = (uint32_t)(at >> 1);
}

static void fetch(unsigned d, uint8_t *pdu)
{
    unsigned word = em16(d + 2), data = em16(d + 4);
    pdu[0] = (uint8_t)word;
    pdu[1] = (uint8_t)(word >> 8);
    for (unsigned i = 0; i < pdu[1]; i++)
        pdu[2 + i] = *em(data + i);
}

bool core_begin(core_t *core, core_packet_t *out)
{
    const ble_radio_event_t *e = driver.event;
    assert(e);
    uint64_t at = half_us(core, e->start);
    registers_run(at);
    assert(driver.event == e && hw.active && "the event did not begin");
    if (e->kind != BLE_RADIO_ADVERTISE)
        return false;
    uint8_t pdu[2 + 255];
    fetch(hw.send, pdu);
    frame(out, pdu, at);
    core->earliest = (uint32_t)(hw.expected >> 1);
    return true;
}

static uint64_t count(unsigned at)
{
    return em16(at) | (uint64_t)em16(at + 2) << 16 | (uint64_t)em16(at + 4) << 32;
}

static void count_up(unsigned at)
{
    uint64_t v = count(at) + 1;
    for (unsigned i = 0; i < 3; i++)
        em16_set(at + 2 * i, (unsigned)(v >> 16 * i) & 0xffff);
}

static void cipher(uint8_t key[16], uint8_t iv[8])
{
    for (unsigned i = 0; i < 16; i++)
        key[i] = *em(hw.cs + 44 + i);
    for (unsigned i = 0; i < 8; i++)
        iv[i] = *em(hw.cs + 60 + i);
}

/* 4.5.9 with what lies in the control structure. False: a wrong MIC. */
static bool accept(uint8_t *pdu, uint64_t stamp)
{
    unsigned sequence = em16(hw.cs + 24), link = em16(hw.cs + 2);
    bool fits = room(), right = true;
    if (!fits && hw.ignores_when_full)
        return true;
    if ((pdu[0] >> 2 & 1u) != (sequence >> 13 & 1)) {
        sequence ^= 1u << 13;
        if (!(sequence >> 14 & 1) && !(em16(hw.send) >> 15)) {
            if (link >> 9 & 1)
                count_up(hw.cs + 68);
            unsigned next = em16(hw.send);
            em16_set(hw.send, next | 0x8000);
            hw.send = (uint16_t)next;
        }
        sequence &= ~(1u << 14);
    }
    bool fresh = (pdu[0] >> 3 & 1u) == (sequence >> 12 & 1);
    if (fresh && fits) {
        uint8_t plain[2 + 255], key[16], iv[8];
        memcpy(plain, pdu, 2u + pdu[1]);
        if (pdu[1] && link >> 8 & 1) {
            cipher(key, iv);
            right = pdu[1] > 4 && ble_ccm_open(key, iv, count(hw.cs + 74), true, pdu[0], plain + 2, pdu[1] - 4u,
                                               plain + 2 + pdu[1] - 4);
            if (right)
                count_up(hw.cs + 74);
        }
        descriptor(right ? 0 : 1u << 4, plain, stamp);
        if (right)
            sequence ^= 1u << 12;
    } else if (fits && !hw.hides_repeats) {
        descriptor(0, pdu, stamp);
    }
    em16_set(hw.cs + 24, sequence);
    return right;
}

static void answer(core_packet_t *out, uint64_t at)
{
    uint8_t pdu[2 + 255 + 4] = {1, 0}, key[16], iv[8];
    unsigned sequence = em16(hw.cs + 24);
    if (!(sequence >> 14 & 1) && !(em16(hw.send) >> 15)) {
        fetch(hw.send, pdu);
        assert(!(pdu[0] & 0xEC) && pdu[1]);
        if (em16(hw.cs + 2) >> 9 & 1) {
            assert(pdu[1] > 4);
            cipher(key, iv);
            ble_ccm_seal(key, iv, count(hw.cs + 68), false, pdu[0], pdu + 2, pdu[1] - 4u, pdu + 2 + pdu[1] - 4);
        }
    } else {
        sequence |= 1u << 14;
        /* More after an empty one that is sent again. */
        pdu[0] |= em16(hw.send) >> 15 ? 0 : 1 << 4;
    }
    hw.more = pdu[0] >> 4 & 1;
    em16_set(hw.cs + 24, sequence);
    pdu[0] |= (uint8_t)((sequence >> 12 & 1) << 2 | (sequence >> 13 & 1) << 3);
    air();
    frame(out, pdu, at);
}

bool core_receive(core_t *core, const core_packet_t *in, core_packet_t *out)
{
    if (!hw.active)
        return false;
    unsigned cs = hw.cs, size = in->size - 7u;
    bool link = (em16(cs) & 0x1f) == 3, first = !hw.synced;
    uint64_t at = half_us(core, in->time), over = at + time_of(in->size);
    if (at > hw.now)
        registers_run(at);
    /* An answer that falls into the deaf time is not heard. */
    if (!hw.active || in->channel != hw.channel || in->size < 9 || (!link || !first ? hw.deaf >= 150 : false) ||
        (link && first ? at < hw.opening + 2 * hw.deaf : at + 8 < hw.expected || at > hw.expected + 8)) {
        hw.unheard++;
        return false;
    }
    for (unsigned i = 0; i < 4; i++)
        if (in->bytes[i] != *em(cs + 12 + i))
            return false;
    hw.close = NEVER;
    uint64_t stamp = at + 80;
    registers_run(over);
    if (!hw.active)
        return false; /* stopped in the middle */
    uint8_t pdu[CORE_PACKET], crc[3];
    memcpy(pdu, in->bytes + 4, size + 3);
    core_whiten(hw.channel, pdu, size + 3);
    core_crc(em16(cs + 16) | (uint32_t)em16(cs + 18) << 16, pdu, size, crc);
    bool good = !memcmp(crc, pdu + size, 3) && pdu[1] + 2u == size, sends = false;
    hw.synced = true;
    hw.close = over + 20;
    if (!good && room()) {
        uint8_t damaged[2 + 255];
        memcpy(damaged, pdu, size);
        damaged[1] = (uint8_t)(size - 2);
        descriptor(1u << 3, damaged, stamp);
    }
    /* Seen in a scan, perhaps: run 10 had an event without an end. */
    unsigned taken = 0;
    for (unsigned i = 0; i < BLE_PERIPHERAL_BUFFERS; i++)
        taken += driver_memory.ring[i][0] >> 15;
    bool last = hw.wedges_when_full && taken + 1 >= BLE_PERIPHERAL_BUFFERS;
    if (!link && good) {
        bool ours = true;
        for (unsigned i = 0; i < 6; i++)
            ours &= pdu[1] >= 12 && pdu[8 + i] == *em(cs + 6 + i);
        ours &= pdu[0] >> 7 == (em16(cs + 2) >> 7 & 1);
        descriptor(0, pdu, stamp);
        if ((pdu[0] & 15) == 3 && pdu[1] == 12 && ours) {
            uint8_t response[2 + 255];
            hw.send = (uint16_t)em16(hw.send);
            fetch(hw.send, response);
            air();
            frame(out, response, over + TIFS);
            hw.close = over + TIFS + time_of(out->size) + 20;
            sends = true;
        }
        if (hw.lingers)
            hw.close = hw.limit;
    } else if (link) {
        hw.bad = good ? 0 : (uint8_t)(hw.bad + 1);
        if ((!good || accept(pdu, stamp)) && hw.bad < 2) {
            sends = true;
            answer(out, over + TIFS);
            uint64_t end_ = over + TIFS + time_of(out->size);
            hw.expected = end_ + TIFS;
            hw.close = (good && !hw.more && !(pdu[0] & 0x10)) || hw.expected > hw.limit ? end_ + 20 : hw.expected + 160;
        }
    }
    hw.hanging |= last;
    registers_run(over + 1);
    return sends;
}

void core_end(core_t *core)
{
    const unsigned kicks = hw.kicks;
    (void)core;
    uint64_t from = hw.now;
    while ((hw.active || driver.state == RUNNING) && hw.kicks == kicks) {
        assert(hw.now - from < 200000000 && "an event without an end");
        registers_run(hw.now + 100);
    }
}

/* The event cannot run: the core has it and skips it, or the interrupt comes
 * too late to hand it over. */
void core_miss(core_t *core)
{
    const ble_radio_event_t *e = driver.event;
    unsigned was = hw.latency, missed = driver.stats.missed;
    assert(e);
    if (hw.active || hw.scheduled) {
        hw.active = hw.scheduled = false;
        state(6);
        raise_(1u << 6);
    } else {
        hw.latency = 100000;
        registers_run(half_us(core, e->start));
        hw.latency = was;
    }
    for (unsigned i = 0; i < 1000 && driver.stats.missed == missed; i++)
        registers_run(hw.now + 10);
    assert(driver.stats.missed == missed + 1);
}
#endif
