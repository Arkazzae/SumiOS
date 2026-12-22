/* ESP32-S3 Bluetooth LE core, receive only. Register offsets are from
 * BLE_CORE_BASE, exchange memory offsets are the core's own. Facts,
 * sources and evidence levels are in ../radio/notes/ble.md. */
#include "core.h"
#include <stddef.h>

enum {
    CONTROL = 0x000,
    VERSION = 0x004,
    INT_ENABLE = 0x00c,
    INT_STATUS = 0x010,
    INT_CLEAR = 0x018,
    CLOCK = 0x01c,            /* half slots of 312.5 us; bit 31 samples it */
    RX_POINTER = 0x024,
    DIAGNOSTIC = 0x050,
    ERROR_TYPE = 0x060,
    RADIO_FIRST = 0x070,
    RADIO_LAST = 0x09c,
    FREQUENCY_TABLE = 0x078,  /* bits 13:0, offset of the table */
    RF_TEST = 0x0d0,          /* 0: no endless carrier, no test packets */
    PREFETCH = 0x0e0,
    KICK = 0x100,             /* bit 31 and the event entry */
    MAP = 0x204,              /* + 4 * segment */
    MAP_ENABLE = 0x2c4,       /* one bit per segment, two registers */
    RX_LONGEST = 0x2d4,       /* bits 8:0 */
};

/* CONTROL */
enum {
    ENABLE = 1u << 8,
    SCAN_ABORT = 1u << 24,
    DEFAULT_WINDOW = 0xf,
};
static const uint32_t RESET = 1u << 31; /* also the sample and the kick bit */

/* Interrupt status. The core's line is not routed to the CPU; the bits
 * are enabled because only enabled ones are known to latch. */
enum {
    INT_TX = 1u << 1,
    INT_RX = 1u << 2,
    INT_END = 1u << 5,
    INT_SKIP = 1u << 6,
    INT_ERROR = 1u << 8,
    INT_ALL = INT_TX | INT_RX | INT_END | INT_SKIP | INT_ERROR,
};

/* Exchange memory. The offsets are ours to choose as far as the core
 * allows. These are the library's, until a device has tried others.
 * SEGMENT_TX is where the library keeps transmit
 * descriptors: here nothing is ever mapped there. */
enum {
    SEGMENT_TABLE = 0, SEGMENT_CONTROL = 1, SEGMENT_RING = 3, SEGMENT_TX = 4,
    SEGMENT_BUFFER = 18, SEGMENTS = 40,
    AT_TABLE = 0x0000,
    AT_FREQUENCIES = 0x0100,
    AT_NOTHING = 0x0128,      /* mapped, always zero */
    AT_CONTROL = 0x0400,
    AT_RING = 0x1000,
    AT_BUFFER = 0x7800,       /* + 0x400 * buffer */
    BUFFER_STEP = 0x400,
    BUFFER_HEAD = 5,          /* room the library leaves before the data */
    BUFFER_SIZE = 0x110,
    LONGEST = 255,
    CANARY = 0xa5,
};

/* Control structure, in 16-bit units. */
enum {
    CS_FORMAT = 0,
    CS_LINK = 1,
    CS_RATE = 2,
    CS_ACCESS = 6,
    CS_CRC = 8,
    CS_CHANNEL = 11,
    CS_WINDOW = 13,
    CS_TX = 14,               /* transmit descriptor */
    CS_DURATION = 16,
    CS_TX_SECOND = 26,        /* second transmit descriptor of a scan */
    CS_UNITS = 45,
    PASSIVE_SCAN = 8,         /* bits 4:0 of CS_FORMAT */
    FORMAT_ALWAYS = 1 << 5,   /* set by the library in every scan */
    LINK_ALWAYS = 1 << 11,
    RATE_1M = 1 << 12,        /* 1 Mbit/s and a receive threshold of 1 */
    CHANNEL_STEP = 1 << 15,   /* the core steps to the next channel first */
    IN_SLOTS = 1 << 15,       /* window and priority time in slots */
};

/* Event entry, in 16-bit units. */
enum {
    ENTRIES = 16,
    ENTRY_UNITS = 8,
    ENTRY_LE = 2,
    ENTRY_STATE = 7 << 3,     /* 0 ready, 3 idle or done, 6 skipped */
    ENTRY_IDLE = 3 << 3,
    ENTRY_PRIORITY = 1 << 11,
    ENTRY_LEVELS = 3 << 13 | 1,
    ENTRY_COEX = 15 << 8,
    FINE_ZERO = 0x270,        /* the fine counter runs down from here */
    LEAD = 4,                 /* half slots from now to the event */
    MARGIN = 32,              /* half slots after its end: it stalled */
};
static const uint32_t CLOCK_MASK = 0x0fffffffu;

/* Receive descriptor, in 16-bit units. */
enum {
    RX_NEXT = 0,              /* bit 15: finished */
    RX_STATUS = 1,            /* bit 15: not written yet */
    RX_HEADER = 2,
    RX_SIGNAL = 3,            /* bits 7:0 RSSI, 13:8 channel index */
    RX_DATA = 9,
    RX_FLAG = 1 << 15,
    RX_BAD_CRC = 1 << 3,
    RX_ERRORS = 0x602d,
};

static uint32_t rd(ble_core_t *c, unsigned offset)
{
    if (c->config.io)
        return c->config.io->read(c->config.context, offset);
    return *(volatile uint32_t *)(uintptr_t)(BLE_CORE_BASE + offset);
}

static void wr(ble_core_t *c, unsigned offset, uint32_t value)
{
    if (c->config.io)
        c->config.io->write(c->config.context, offset, value);
    else
        *(volatile uint32_t *)(uintptr_t)(BLE_CORE_BASE + offset) = value;
}

/* The core reads the exchange memory on its own: everything written to
 * it must be there before the register write that follows. */
static void settle(void)
{
    __sync_synchronize();
}

/* Wait until `bit` of a register is clear. */
static bool cleared(ble_core_t *c, unsigned offset, uint32_t bit)
{
    for (unsigned i = 0; i < BLE_CORE_SPIN; i++) {
        if (!(rd(c, offset) & bit))
            return true;
        if (c->config.spin)
            c->config.spin(c->config.context);
    }
    return false;
}

static bool now(ble_core_t *c, uint32_t *half_slots)
{
    wr(c, CLOCK, RESET);
    if (!cleared(c, CLOCK, RESET))
        return false;
    *half_slots = rd(c, CLOCK) & CLOCK_MASK;
    return true;
}

static bool ticking(ble_core_t *c)
{
    uint32_t first, later;
    if (!now(c, &first))
        return false;
    for (unsigned i = 0; i < BLE_CORE_SPIN; i++)
        if (!now(c, &later))
            return false;
        else if (later != first)
            return true;
    return false;
}

static bool reset(ble_core_t *c)
{
    wr(c, INT_ENABLE, 0);
    wr(c, CONTROL, rd(c, CONTROL) & ~(uint32_t)ENABLE);
    wr(c, CONTROL, rd(c, CONTROL) | RESET);
    bool done = cleared(c, CONTROL, RESET);
    wr(c, INT_ENABLE, 0);
    wr(c, INT_CLEAR, 0xffffffffu);
    return done;
}

static ble_core_status_t off(ble_core_t *c, ble_core_status_t why)
{
    reset(c);
    /* Without a mapping the core cannot reach any memory of ours. */
    wr(c, MAP_ENABLE, 0);
    wr(c, MAP_ENABLE + 4, 0);
    c->on = c->running = false;
    return why;
}

/* First offset of a segment. An unused one starts 1 KiB after the last
 * used one before it. So no used segment reaches further than 1 KiB, also
 * if the core takes the next register for its end. */
static uint32_t segment_start(unsigned m)
{
    if (m >= SEGMENT_BUFFER + BLE_CORE_BUFFERS)
        return AT_BUFFER + BUFFER_STEP * BLE_CORE_BUFFERS;
    if (m >= SEGMENT_BUFFER)
        return AT_BUFFER + BUFFER_STEP * (m - SEGMENT_BUFFER);
    if (m > SEGMENT_RING)
        return AT_RING + 0x400;
    if (m == SEGMENT_RING)
        return AT_RING;
    return AT_CONTROL * m;
}

static const volatile void *segment_memory(const ble_core_memory_t *memory, unsigned m)
{
    if (m == SEGMENT_TABLE)
        return memory->table;
    if (m == SEGMENT_CONTROL)
        return memory->control;
    if (m == SEGMENT_RING)
        return memory->ring;
    if (m >= SEGMENT_BUFFER && m < SEGMENT_BUFFER + BLE_CORE_BUFFERS)
        return memory->buffer[m - SEGMENT_BUFFER];
    return NULL;
}

static uint32_t mapped(unsigned bank)
{
    uint32_t low = 1u << SEGMENT_TABLE | 1u << SEGMENT_CONTROL | 1u << SEGMENT_RING |
                   ((1u << BLE_CORE_BUFFERS) - 1) << SEGMENT_BUFFER;
    return bank ? 0 : low;
}
_Static_assert(SEGMENT_BUFFER + BLE_CORE_BUFFERS <= 27, "no room for the buffers");

static ble_core_status_t map(ble_core_t *c)
{
    wr(c, MAP_ENABLE, 0);
    wr(c, MAP_ENABLE + 4, 0);
    for (unsigned m = 0; m < SEGMENTS; m++) {
        const volatile void *p = segment_memory(c->memory, m);
        uint32_t at = 0;
        if (p) {
            at = c->config.address ? c->config.address(c->config.context, p)
                                   : (uint32_t)(uintptr_t)p;
            if (at < 0x3fc00000u || at > 0x3fd00000u - BUFFER_SIZE - 0x38 || at & 3)
                return BLE_CORE_BAD_ARGS;
        }
        uint32_t word = segment_start(m) << 16 | (at >> 2 & 0x3ffffu);
        wr(c, MAP + 4 * m, word);
        if (rd(c, MAP + 4 * m) != word)
            return BLE_CORE_NOT_MAPPED;
    }
    for (unsigned bank = 0; bank < 2; bank++) {
        wr(c, MAP_ENABLE + 4 * bank, mapped(bank));
        if (rd(c, MAP_ENABLE + 4 * bank) != mapped(bank))
            return BLE_CORE_NOT_MAPPED;
    }
    return BLE_CORE_OK;
}

/* Give a buffer to the core. The finished bit goes last. */
static void arm(ble_core_t *c, unsigned i)
{
    volatile uint16_t *d = c->memory->ring[i];
    for (unsigned k = 1; k <= 4; k++)
        c->memory->buffer[i][BUFFER_SIZE - k] = CANARY;
    d[RX_DATA] = (uint16_t)(AT_BUFFER + BUFFER_STEP * i + BUFFER_HEAD);
    d[RX_STATUS] = RX_FLAG;
    settle();
    d[RX_NEXT] = (uint16_t)(AT_RING + sizeof c->memory->ring[0] * ((i + 1) % BLE_CORE_BUFFERS));
}

static void prepare(ble_core_t *c)
{
    ble_core_memory_t *m = c->memory;
    for (unsigned i = 0; i < sizeof m->table / 2; i++)
        m->table[i] = 0;
    for (unsigned i = 0; i < sizeof m->control / 2; i++)
        m->control[i] = 0;
    for (unsigned i = 0; i < ENTRIES; i++)
        m->table[ENTRY_UNITS * i] = ENTRY_IDLE;
    /* One octet per RF channel: MHz above 2402. */
    for (unsigned i = 0; i < 40; i += 2)
        m->table[(AT_FREQUENCIES + i) / 2] = (uint16_t)(2 * i | (2 * i + 2) << 8);
    for (unsigned i = 0; i < BLE_CORE_BUFFERS; i++) {
        for (unsigned k = 0; k < sizeof m->ring[0] / 2; k++)
            m->ring[i][k] = 0;
        arm(c, i);
    }
    c->head = c->entry = 0;
}

static bool radio(ble_core_t *c)
{
    for (unsigned i = 0; i < c->config.radio_count; i++) {
        const ble_core_field_t *f = &c->config.radio[i];
        if (((f->offset < RADIO_FIRST || f->offset > RADIO_LAST) && f->offset != PREFETCH) ||
            f->offset & 3 || f->value & ~f->mask)
            return false;
    }
    for (unsigned i = 0; i < c->config.radio_count; i++) {
        const ble_core_field_t *f = &c->config.radio[i];
        wr(c, f->offset, (rd(c, f->offset) & ~f->mask) | f->value);
    }
    wr(c, FREQUENCY_TABLE, (rd(c, FREQUENCY_TABLE) & ~0x3fffu) | AT_FREQUENCIES);
    return true;
}

ble_core_status_t ble_core_start(ble_core_t *c, const ble_core_config_t *config,
                                 ble_core_memory_t *memory)
{
    /* Address lists: white list, a second one, resolving list. Each has a
     * register with the count in bits 23:16 and a current pointer. */
    static const uint16_t LISTS[] = {0x130, 0x138, 0x170};

    if (!c || !config || !memory || !config->baseband || !config->tune || !config->radio ||
        !config->radio_count)
        return BLE_CORE_BAD_ARGS;
    *c = (ble_core_t){.config = *config, .memory = memory};
    if (!reset(c))
        return off(c, BLE_CORE_NO_RESET);
    if (rd(c, VERSION) != BLE_CORE_VERSION)
        return off(c, BLE_CORE_WRONG_CORE);
    prepare(c);
    ble_core_status_t s = map(c);
    if (s != BLE_CORE_OK)
        return off(c, s);

    wr(c, RF_TEST, 0);
    wr(c, DIAGNOSTIC, 0);
    /* Bits 9 and 10, which the library sets, stay clear. Bit 9 is
     * believed to hide damaged PDUs, and the damaged ones are counted. */
    wr(c, CONTROL, DEFAULT_WINDOW);
    for (unsigned i = 0; i < sizeof LISTS / sizeof LISTS[0]; i++) {
        wr(c, LISTS[i], AT_NOTHING);
        wr(c, LISTS[i] + 4u, AT_NOTHING);
    }
    wr(c, RX_LONGEST, (rd(c, RX_LONGEST) & ~0x1ffu) | LONGEST);
    wr(c, RX_POINTER, AT_RING);
    if (!radio(c))
        return off(c, BLE_CORE_BAD_ARGS);
    if (!c->config.baseband(c->config.context))
        return off(c, BLE_CORE_NO_RADIO);

    wr(c, CONTROL, rd(c, CONTROL) | ENABLE);
    if (!ticking(c))
        return off(c, BLE_CORE_NO_CLOCK);
    wr(c, INT_CLEAR, 0xffffffffu);
    wr(c, INT_ENABLE, INT_ALL);
    c->on = true;
    return BLE_CORE_OK;
}

/* The control structure of a passive scan. Everything not named here is
 * zero, also both transmit descriptors. */
static void passive_scan(ble_core_t *c, unsigned channel, unsigned slots)
{
    volatile uint16_t *cs = c->memory->control;
    for (unsigned i = 0; i < CS_UNITS; i++)
        cs[i] = 0;
    cs[CS_FORMAT] = PASSIVE_SCAN | FORMAT_ALWAYS;
    cs[CS_LINK] = LINK_ALWAYS;
    cs[CS_RATE] = RATE_1M;
    cs[CS_ACCESS] = 0xbed6;
    cs[CS_ACCESS + 1] = 0x8e89;
    cs[CS_CRC] = 0x5555;
    cs[CS_CRC + 1] = 0x55;
    cs[CS_CHANNEL] = (uint16_t)(CHANNEL_STEP | (channel == 37 ? 39 : channel - 1));
    cs[CS_WINDOW] = (uint16_t)(IN_SLOTS | slots);
    cs[CS_DURATION] = (uint16_t)slots;
}

bool ble_core_quiet(ble_core_t *c)
{
    const volatile uint16_t *cs = c->memory->control;
    if (rd(c, RF_TEST) != 0 || rd(c, MAP_ENABLE) != mapped(0) || rd(c, MAP_ENABLE + 4) != mapped(1))
        return false;
    if ((cs[CS_FORMAT] & 0x1f) != PASSIVE_SCAN || cs[CS_TX] != 0 || cs[CS_TX_SECOND] != 0)
        return false;
    /* No entry may lead to another control structure. */
    for (unsigned i = 0; i < ENTRIES; i++) {
        const volatile uint16_t *e = &c->memory->table[ENTRY_UNITS * i];
        if ((e[0] & ENTRY_STATE) != ENTRY_IDLE && e[4] != AT_CONTROL / 2)
            return false;
    }
    return true;
}

ble_core_status_t ble_core_listen(ble_core_t *c, unsigned channel, unsigned slots)
{
    if (channel < 37 || channel > 39 || slots < 1 || slots > BLE_CORE_SLOTS)
        return BLE_CORE_BAD_ARGS;
    if (!c->on)
        return BLE_CORE_OFF;
    if (c->running)
        return BLE_CORE_BUSY;
    unsigned mhz = channel == 37 ? 2402 : channel == 38 ? 2426 : 2480;
    if (!c->config.tune(c->config.context, mhz))
        return BLE_CORE_NO_RADIO;
    passive_scan(c, channel, slots);

    uint32_t start;
    if (!now(c, &start))
        return off(c, BLE_CORE_NO_CLOCK);
    start = (start + LEAD) & CLOCK_MASK;
    volatile uint16_t *e = &c->memory->table[ENTRY_UNITS * c->entry];
    e[1] = (uint16_t)start;
    e[2] = (uint16_t)(start >> 16);
    e[3] = FINE_ZERO;
    e[4] = AT_CONTROL / 2;
    e[5] = (uint16_t)(IN_SLOTS | slots);
    e[6] = ENTRY_LEVELS;
    e[7] = ENTRY_COEX;
    e[0] = ENTRY_LE | ENTRY_PRIORITY;
    settle();
    if (!ble_core_quiet(c))
        return off(c, BLE_CORE_LOUD);
    c->programmed = c->entry;
    c->entry = (c->entry + 1) % ENTRIES;
    c->deadline = (start + 2 * slots + MARGIN) & CLOCK_MASK;
    c->running = true;
    wr(c, KICK, RESET | c->programmed);
    return BLE_CORE_OK;
}

static void take(ble_core_t *c, unsigned i)
{
    const volatile uint16_t *d = c->memory->ring[i];
    uint8_t *b = (uint8_t *)c->memory->buffer[i];
    unsigned status = d[RX_STATUS] & RX_ERRORS, header = d[RX_HEADER], signal = d[RX_SIGNAL];
    for (unsigned k = 1; k <= 4; k++)
        if (b[BUFFER_SIZE - k] != CANARY) {
            c->stats.overrun++;
            return;
        }
    if (status) {
        if (status == RX_BAD_CRC)
            c->stats.bad_crc++;
        else
            c->stats.bad++;
        return;
    }
    c->stats.good++;
    ble_core_rx_t rx = {
        .channel = signal >> 8 & 0x3f,
        .type = header & 0xf,
        .tx_random = header >> 6 & 1,
        .rx_random = header >> 7 & 1,
        .rssi = (int8_t)(signal & 0xff),
        .size = (uint8_t)(header >> 8),
        .payload = b + BUFFER_HEAD,
    };
    if (c->config.receive)
        c->config.receive(c->config.sink, &rx);
}
_Static_assert(BUFFER_HEAD + LONGEST + 4 <= BUFFER_SIZE - 4, "a PDU fits in front of the canary");

static void drain(ble_core_t *c)
{
    for (unsigned n = 0; n < BLE_CORE_BUFFERS; n++) {
        const volatile uint16_t *d = c->memory->ring[c->head];
        if (!(d[RX_NEXT] & RX_FLAG) || d[RX_STATUS] & RX_FLAG)
            return;
        settle();
        take(c, c->head);
        arm(c, c->head);
        c->head = (c->head + 1) % BLE_CORE_BUFFERS;
    }
}

ble_core_status_t ble_core_poll(ble_core_t *c)
{
    if (!c->on)
        return BLE_CORE_OFF;
    uint32_t status = rd(c, INT_STATUS) & INT_ALL;
    /* First of all: this must never be seen. */
    if (status & INT_TX)
        return off(c, BLE_CORE_SENT);
    if (status & INT_ERROR) {
        c->stats.error = rd(c, ERROR_TYPE);
        return off(c, BLE_CORE_FAULT);
    }
    if (status)
        wr(c, INT_CLEAR, status);
    drain(c);
    if (!c->running)
        return BLE_CORE_OK;
    if (status & (INT_END | INT_SKIP)) {
        /* Whatever state the core left, the entry is ours again. */
        c->memory->table[ENTRY_UNITS * c->programmed] = ENTRY_IDLE;
        c->running = false;
        if (status & INT_END)
            c->stats.events++;
        else
            c->stats.missed++;
        return BLE_CORE_OK;
    }
    uint32_t t;
    if (!now(c, &t))
        return off(c, BLE_CORE_NO_CLOCK);
    if (((t - c->deadline) & CLOCK_MASK) < CLOCK_MASK / 2)
        return off(c, BLE_CORE_STALLED);
    return BLE_CORE_OK;
}

void ble_core_stop(ble_core_t *c)
{
    if (!c->on)
        return;
    if (c->running)
        wr(c, CONTROL, rd(c, CONTROL) | SCAN_ABORT);
    off(c, BLE_CORE_OK);
}
