/* Advertising and connection events on the ESP32-S3's Bluetooth LE core.
 * Empty without S3_BLE_TX. Offsets as in core.c. Facts, sources and
 * evidence levels are in ../radio/notes/ble.md. */
#include "peripheral.h"
#if S3_BLE_TX
#include <stddef.h>

enum {
    CONTROL = BLE_CORE_BASE + 0x000,
    VERSION = BLE_CORE_BASE + 0x004,
    INT_ENABLE = BLE_CORE_BASE + 0x00c,
    INT_STATUS = BLE_CORE_BASE + 0x010,
    INT_CLEAR = BLE_CORE_BASE + 0x018,
    CLOCK = BLE_CORE_BASE + 0x01c,
    FINE = BLE_CORE_BASE + 0x020,
    RX_POINTER = BLE_CORE_BASE + 0x024,
    DIAGNOSTIC = BLE_CORE_BASE + 0x050,
    ERROR_TYPE = BLE_CORE_BASE + 0x060,
    FREQUENCY_TABLE = BLE_CORE_BASE + 0x078,
    RF_TEST = BLE_CORE_BASE + 0x0d0,
    TIMER = BLE_CORE_BASE + 0x0ec,       /* half slot */
    TIMER_FINE = BLE_CORE_BASE + 0x0f0,  /* 624 - half us */
    KICK = BLE_CORE_BASE + 0x100,
    COEX = BLE_CORE_BASE + 0x150,
    MAP = BLE_CORE_BASE + 0x204,
    MAP_ENABLE = BLE_CORE_BASE + 0x2c4,
    RX_LONGEST = BLE_CORE_BASE + 0x2d4,
    HOP_CHANNEL = 0x6000e0c4,
};
enum {
    ENABLE = 1u << 8,
    ADVERTISING_ABORT = 1u << 25,
    DEFAULT_WINDOW = 0xf,
    COEX_ON = 3,
    HOP_SOFTWARE = 1u << 25,
    HOP_STEPS = 0xff << 16,
    HOP_STEPS_OURS = 0x42 << 16, /* receive 2 MHz above what we send on */
    INT_RX = 1u << 2, INT_END = 1u << 5, INT_SKIP = 1u << 6, INT_ERROR = 1u << 8,
    INT_TIMER = 1u << 11,
    INT_ALWAYS = INT_RX | INT_END | INT_SKIP | INT_ERROR,
};
static const uint32_t TOP = 1u << 31; /* reset, sample and kick */

/* Exchange memory: the library's offsets, as in core.c. Transmit descriptors
 * and their payloads have segments of their own. */
enum {
    SEGMENT_TABLE = 0, SEGMENT_CONTROL = 1, SEGMENT_RING = 3, SEGMENT_SEND = 4,
    SEGMENT_PAYLOAD = 5, SEGMENT_BUFFER = 18, SEGMENTS = 40,
    AT_FREQUENCIES = 0x0100, AT_NOTHING = 0x0128,
    AT_CONTROL = 0x0400, AT_RING = 0x1000, AT_SEND = 0x1400, AT_PAYLOAD = 0x1c00,
    AT_BUFFER = 0x7800, STEP = 0x400,
    BUFFER_HEAD = 5, BUFFER_SIZE = 0x110, LONGEST = 255, CANARY = 0xa5,
    SEND_SIZE = 14, PAYLOAD_SIZE = 40,
};

/* Control structure, in 16-bit units. */
enum {
    CS_FORMAT = 0, CS_LINK = 1, CS_RATE = 2, CS_OWN = 3, CS_ACCESS = 6, CS_CRC = 8,
    CS_CHANNEL = 11, CS_SEQUENCE = 12, CS_WINDOW = 13, CS_SEND = 14, CS_DURATION = 16,
    CS_MAP = 17, CS_LONGEST = 20, CS_KEY = 22, CS_IV = 30, CS_SENT = 34, CS_RECEIVED = 37,
    CS_UNITS = 45,
    PERIPHERAL = 3, ADVERTISING = 4,
    OWN_RANDOM = 1 << 7, DECRYPT = 1 << 8, ENCRYPT = 1 << 9,
    RATE_LINK = 1 << 8, RATE_1M = 1 << 12,
    CHANNEL_STEP = 1 << 15,
    HOP = 5,
    NESN = 1 << 12, SN = 1 << 13, LAST_EMPTY = 1 << 14,
    IN_SLOTS = 1 << 15,
};

/* Event entry and descriptors, in 16-bit units. */
enum {
    ENTRIES = 16, ENTRY_UNITS = 8, ENTRY_LE = 2, ENTRY_STATE = 7 << 3, ENTRY_IDLE = 3 << 3,
    ENTRY_BEGUN = 2 << 3, /* 0 ready and 1, seen for late ones: not begun */
    ENTRY_PRIORITY = 1 << 11, ENTRY_LEVELS = 3 << 13 | 1, ENTRY_COEX = 15 << 8,
    DONE = 1 << 15, MORE = 1 << 4,
    RX_NEXT = 0, RX_STATUS = 1, RX_HEADER = 2, RX_SLOT = 4, RX_FINE = 6, RX_DATA = 9,
    RX_NOT_WRITTEN = 1 << 15, RX_NOTHING = 1 << 0, RX_BAD_MIC = 1 << 4, RX_ERRORS = 0x602d,
};

/* Times in us. */
enum {
    /* The core ran events kicked 155 us before their start and forgot those
     * at 150 us [measured]. The library never goes below 175. */
    KICK_US = 175,
    PREPARE_US = 25,      /* from the timer's interrupt to the kick */
    TIMER_US = 20,        /* no timer nearer than this */
    PREAMBLE_US = 40,     /* and access address: what a timestamp comes after */
    T_IFS_US = 150,
    ANCHOR_US = 150,      /* a timestamp's delay, at most */
    END_US = 60,          /* the core ends an event this long before its limit */
    EXCHANGE_US = 40 + 328 + 150 + 328, /* a packet of 27 octets and our answer */
    ADVERTISING_SLOTS = 8, /* the library's; the event ends by itself before */
    /* The window's field counted 2 us in a scan [measured]. In a connection
     * nobody has looked, so it is filled as if it counted 1: at 2 a silent event
     * listens twice as long as asked, never too short. */
    WINDOW_LONGEST = 0x3fff,
    SLOT_US = 625,
    HALF_SLOT = 625,      /* in half us */
    FAR = 3000000,        /* half slots, a quarter of an hour: fits after * 625 */
    RESET_SLOTS = 64,     /* half slots, 20 ms: no reset takes longer */
    GUARD = 8,            /* half slots after its limit: an event stalled */
};
_Static_assert((int)BLE_PERIPHERAL_DEAF_US < (int)T_IFS_US, "the core would not hear any answer");
static const uint32_t CLOCK_MASK = 0x0fffffffu;

enum { OFF, IDLE, WAITING, MISSED, RUNNING };

typedef struct {
    uint32_t address, mask, value;
} field_t;

/* The receive side, word for word that of scan.c. ble_quiet.py compares them. */
static const field_t ARBITER = {0x60035084u, 0x0f000000u, 12u << 24};
enum { LADDER_TOP = 76, LADDER_BASE = 82 - LADDER_TOP };
static const field_t BASEBAND[] = {
    {0x60011008u, 0x1f800000u, 4u << 23},             /* receive path */
    {0x6001c0a4u, 0x003f8000u, LADDER_TOP << 15},
    {0x6001c0d0u, 0x01fe0000u, LADDER_BASE << 17},
    {0x60011848u, 0x00ff0000u, LADDER_BASE << 16},
};
static const ble_core_field_t TIMING[] = {
    {0x070, 0xffffffffu, 0},                /* no radio on a serial port */
    {0x074, 0x00003ff0u, 0x00001020u},      /* correlator and radio interface */
    {0x078, 0x00070000u, 0},                /* no wrong bit in the access address */
    {0x080, 0x00ff0000u, 64u << 16},        /* receiver on 64 us before the window */
    {0x0e0, 0x03ff01ffu, 500u << 16 | 300}, /* fetch 150 us before, give up at 250 us */
};

static uint32_t rd(const ble_peripheral_t *p, uint32_t address)
{
    if (p->config.io)
        return p->config.io->read(p->config.context, address);
    return *(volatile uint32_t *)(uintptr_t)address;
}

static void wr(const ble_peripheral_t *p, uint32_t address, uint32_t value)
{
    if (p->config.io)
        p->config.io->write(p->config.context, address, value);
    else
        *(volatile uint32_t *)(uintptr_t)address = value;
}

static void put(const ble_peripheral_t *p, uint32_t address, uint32_t mask, uint32_t value)
{
    wr(p, address, (rd(p, address) & ~mask) | (value & mask));
}

static uint32_t hold(const ble_peripheral_t *p)
{
    return p->config.hold(p->config.context);
}

static void restore(const ble_peripheral_t *p, uint32_t held)
{
    p->config.restore(p->config.context, held);
}

static void spin(const ble_peripheral_t *p)
{
    if (p->config.spin)
        p->config.spin(p->config.context);
}

/* Exchange memory first, then the register that makes the core read it. */
static void settle(void)
{
    __sync_synchronize();
}

static bool cleared(const ble_peripheral_t *p, uint32_t address, uint32_t bit)
{
    for (unsigned i = 0; i < BLE_CORE_SPIN; i++) {
        if (!(rd(p, address) & bit))
            return true;
        spin(p);
    }
    return false;
}

/* The clock. Called with the interrupt held. */

static bool read_clock(const ble_peripheral_t *p, uint32_t *slots)
{
    wr(p, CLOCK, TOP);
    if (!cleared(p, CLOCK, TOP))
        return false;
    *slots = rd(p, CLOCK) & CLOCK_MASK;
    return true;
}

static void sample(ble_peripheral_t *p)
{
    uint32_t slots;
    if (p->state == OFF || !read_clock(p, &slots))
        return; /* the time stands still */
    uint32_t fine = rd(p, FINE) & 0x3ff;
    p->slots += (slots - p->clock) & CLOCK_MASK;
    p->clock = slots;
    p->up = fine < HALF_SLOT ? HALF_SLOT - 1 - fine : 0;
}

static uint32_t microseconds(uint64_t slots, uint32_t up)
{
    return (uint32_t)((slots * HALF_SLOT + up) >> 1);
}

/* Half slot and half us, `us` after the last sample. */
static void later(const ble_peripheral_t *p, uint32_t us, uint32_t out[2])
{
    uint32_t odd = (uint32_t)(p->slots * HALF_SLOT + p->up) & 1;
    uint32_t t = p->up + 2 * us - (us ? odd : 0);
    out[0] = (p->clock + t / HALF_SLOT) & CLOCK_MASK;
    out[1] = t % HALF_SLOT;
}

/* Half us from the last sample to a time near it. */
static int32_t distance(const ble_peripheral_t *p, const uint32_t at[2])
{
    uint32_t slots = (at[0] - p->clock) & CLOCK_MASK;
    int32_t near = slots > CLOCK_MASK / 2 ? (int32_t)slots - (int32_t)CLOCK_MASK - 1 : (int32_t)slots;
    if (near > FAR || near < -FAR)
        near = near > 0 ? FAR : -FAR;
    return near * HALF_SLOT + (int32_t)at[1] - (int32_t)p->up;
}

static void timer_off(const ble_peripheral_t *p)
{
    wr(p, INT_ENABLE, INT_ALWAYS);
    wr(p, INT_CLEAR, INT_TIMER);
}

/* A target that has passed would not come for a day: check and move it. */
static void timer(ble_peripheral_t *p, const uint32_t target[2])
{
    uint32_t at[2] = {target[0], target[1]};
    for (unsigned i = 0; i < 100; i++) {
        timer_off(p);
        wr(p, TIMER, at[0]);
        wr(p, TIMER_FINE, HALF_SLOT - 1 - at[1]);
        wr(p, INT_ENABLE, INT_ALWAYS | INT_TIMER);
        sample(p);
        if (distance(p, at) > 0 || rd(p, INT_STATUS) & INT_TIMER)
            return;
        later(p, TIMER_US, at);
    }
}

/* Set-up. */

static uint32_t segment_start(unsigned m)
{
    if (m >= SEGMENT_BUFFER + BLE_PERIPHERAL_BUFFERS)
        return AT_BUFFER + STEP * BLE_PERIPHERAL_BUFFERS;
    if (m >= SEGMENT_BUFFER)
        return AT_BUFFER + STEP * (m - SEGMENT_BUFFER);
    if (m > SEGMENT_PAYLOAD)
        return AT_PAYLOAD + STEP;
    return m == SEGMENT_PAYLOAD ? AT_PAYLOAD : STEP * (m ? m + (m >= SEGMENT_RING) : 0);
}
_Static_assert(AT_CONTROL == STEP && AT_RING == STEP * 4 && AT_SEND == STEP * 5, "segment_start()");
_Static_assert(SEGMENT_BUFFER + BLE_PERIPHERAL_BUFFERS <= 32, "one enable register");

static const volatile void *segment_memory(const ble_peripheral_memory_t *memory, unsigned m)
{
    switch (m) {
    case SEGMENT_TABLE: return memory->table;
    case SEGMENT_CONTROL: return memory->control;
    case SEGMENT_RING: return memory->ring;
    case SEGMENT_SEND: return memory->send;
    case SEGMENT_PAYLOAD: return memory->payload;
    }
    return m >= SEGMENT_BUFFER && m < SEGMENT_BUFFER + BLE_PERIPHERAL_BUFFERS
               ? memory->buffer[m - SEGMENT_BUFFER] : NULL;
}

enum {
    MAPPED = 1 << SEGMENT_TABLE | 1 << SEGMENT_CONTROL | 1 << SEGMENT_RING | 1 << SEGMENT_SEND |
             1 << SEGMENT_PAYLOAD | ((1 << BLE_PERIPHERAL_BUFFERS) - 1) << SEGMENT_BUFFER,
};

static void unmap(const ble_peripheral_t *p)
{
    wr(p, MAP_ENABLE, 0);
    wr(p, MAP_ENABLE + 4, 0);
}

static ble_core_status_t map(const ble_peripheral_t *p)
{
    unmap(p);
    for (unsigned m = 0; m < SEGMENTS; m++) {
        const volatile void *part = segment_memory(p->memory, m);
        uint32_t at = 0;
        if (part) {
            at = p->config.address ? p->config.address(p->config.context, part)
                                   : (uint32_t)(uintptr_t)part;
            if (at < 0x3fc00000u || at > 0x3fd00000u - BUFFER_SIZE - 0x38 || at & 3)
                return BLE_CORE_BAD_ARGS;
        }
        uint32_t word = segment_start(m) << 16 | (at >> 2 & 0x3ffffu);
        wr(p, MAP + 4 * m, word);
        if (rd(p, MAP + 4 * m) != word)
            return BLE_CORE_NOT_MAPPED;
    }
    wr(p, MAP_ENABLE, MAPPED);
    return rd(p, MAP_ENABLE) == MAPPED && rd(p, MAP_ENABLE + 4) == 0 ? BLE_CORE_OK
                                                                      : BLE_CORE_NOT_MAPPED;
}

/* Give a receive buffer to the core. The finished bit goes last. */
static void arm(const ble_peripheral_t *p, unsigned i)
{
    volatile uint16_t *d = p->memory->ring[i];
    for (unsigned k = 1; k <= 4; k++)
        p->memory->buffer[i][BUFFER_SIZE - k] = CANARY;
    d[RX_DATA] = (uint16_t)(AT_BUFFER + STEP * i + BUFFER_HEAD);
    d[RX_STATUS] = RX_NOT_WRITTEN;
    settle();
    d[RX_NEXT] = (uint16_t)(AT_RING + sizeof p->memory->ring[0] * ((i + 1) % BLE_PERIPHERAL_BUFFERS));
}

static void clear(ble_peripheral_memory_t *m)
{
    for (unsigned i = 0; i < sizeof m->table / 2; i++)
        m->table[i] = 0;
    for (unsigned i = 0; i < sizeof m->control / 2; i++)
        m->control[i] = 0;
    for (unsigned i = 0; i < ENTRIES; i++)
        m->table[ENTRY_UNITS * i] = ENTRY_IDLE;
    for (unsigned i = 0; i < BLE_PERIPHERAL_SENDS; i++)
        for (unsigned k = 0; k < sizeof m->send[0] / 2; k++)
            m->send[i][k] = k ? 0 : DONE;
}

static void prepare(ble_peripheral_t *p)
{
    ble_peripheral_memory_t *m = p->memory;
    clear(m);
    for (unsigned i = 0; i < 40; i += 2) /* MHz above 2402, one octet per RF channel */
        m->table[(AT_FREQUENCIES + i) / 2] = (uint16_t)(2 * i | (2 * i + 2) << 8);
    /* A PDU that waits for the link layer stays: the peer has its
     * acknowledgement. */
    for (unsigned n = p->pending; n < BLE_PERIPHERAL_BUFFERS; n++) {
        unsigned i = (p->head + n) % BLE_PERIPHERAL_BUFFERS;
        for (unsigned k = 0; k < sizeof m->ring[0] / 2; k++)
            m->ring[i][k] = 0;
        arm(p, i);
    }
    p->entry = 0;
}

static bool reset(const ble_peripheral_t *p)
{
    wr(p, INT_ENABLE, 0);
    put(p, CONTROL, ENABLE, 0);
    put(p, CONTROL, TOP, TOP);
    bool done = cleared(p, CONTROL, TOP);
    wr(p, INT_ENABLE, 0);
    wr(p, INT_CLEAR, 0xffffffffu);
    return done;
}

/* From a reset to an idle core. What a reset does to the core's
 * clock is not known. If it ran on, the time the reset took is counted and a
 * connection goes on. If it began anew, that time is lost, and the connection
 * with it, but ours never goes back. */
static ble_core_status_t bring_up(ble_peripheral_t *p)
{
    static const uint16_t LISTS[] = {0x130, 0x138, 0x170};
    if (rd(p, VERSION) != BLE_CORE_VERSION)
        return BLE_CORE_WRONG_CORE;
    prepare(p);
    ble_core_status_t s = map(p);
    if (s != BLE_CORE_OK)
        return s;
    wr(p, RF_TEST, 0);
    wr(p, DIAGNOSTIC, 0);
    wr(p, CONTROL, DEFAULT_WINDOW);
    for (unsigned i = 0; i < sizeof LISTS / sizeof LISTS[0]; i++) {
        wr(p, BLE_CORE_BASE + LISTS[i], AT_NOTHING);
        wr(p, BLE_CORE_BASE + LISTS[i] + 4u, AT_NOTHING);
    }
    put(p, RX_LONGEST, 0x1ff, LONGEST);
    wr(p, RX_POINTER, AT_RING + sizeof p->memory->ring[0] * ((p->head + p->pending) % BLE_PERIPHERAL_BUFFERS));
    for (unsigned i = 0; i < p->config.timing_count; i++)
        put(p, BLE_CORE_BASE + p->config.timing[i].offset, p->config.timing[i].mask,
            p->config.timing[i].value);
    for (unsigned i = 0; i < sizeof TIMING / sizeof TIMING[0]; i++)
        put(p, BLE_CORE_BASE + TIMING[i].offset, TIMING[i].mask, TIMING[i].value);
    put(p, FREQUENCY_TABLE, 0x3fff, AT_FREQUENCIES);
    for (unsigned i = 0; i < sizeof BASEBAND / sizeof BASEBAND[0]; i++)
        put(p, BASEBAND[i].address, BASEBAND[i].mask, BASEBAND[i].value);
    put(p, COEX, COEX_ON, COEX_ON);
    put(p, ARBITER.address, ARBITER.mask, ARBITER.value);
    put(p, CONTROL, ENABLE, ENABLE);
    uint32_t first, now;
    if (!read_clock(p, &first))
        return BLE_CORE_NO_CLOCK;
    for (unsigned i = 0;; i++) {
        if (i == BLE_CORE_SPIN || !read_clock(p, &now))
            return BLE_CORE_NO_CLOCK;
        if (now != first)
            break;
    }
    uint32_t passed = (now - p->clock) & CLOCK_MASK;
    p->slots += passed <= RESET_SLOTS ? passed : 1;
    p->clock = now;
    p->up = 0;
    timer_off(p);
    return BLE_CORE_OK;
}

/* Everything off, the transmitter first. */
static ble_core_status_t off(ble_peripheral_t *p, ble_core_status_t why)
{
    p->config.silence(p->config.context);
    reset(p);
    unmap(p);
    clear(p->memory);
    for (unsigned i = 0; i < BLE_PERIPHERAL_SENDS; i++)
        for (unsigned k = 0; k < PAYLOAD_SIZE; k++)
            p->memory->payload[i][k] = 0;
    put(p, ARBITER.address, ARBITER.mask, p->arbiter);
    p->state = OFF;
    p->event = NULL;
    p->on = false;
    return why;
}

/* An event of the core. */

static unsigned rf_channel(unsigned index)
{
    return index < 11 ? index + 1 : index < 37 ? index + 2 : index == 37 ? 0 : index == 38 ? 12 : 39;
}

static bool vouched(const ble_peripheral_t *p, unsigned index)
{
    int power = p->config.power(p->config.context, 2402 + 2 * rf_channel(index), p->config.gain);
    return power > BLE_PERIPHERAL_NO_POWER && power <= BLE_PERIPHERAL_CEILING;
}

static void counter(volatile uint16_t *to, uint64_t value)
{
    for (unsigned i = 0; i < 3; i++)
        to[i] = (uint16_t)(value >> (16 * i));
}

static uint64_t counted(const volatile uint16_t *from)
{
    return from[0] | (uint64_t)from[1] << 16 | (uint64_t)(from[2] & 0x7f) << 32;
}

static void octets(volatile uint16_t *to, const uint8_t *from, unsigned size)
{
    for (unsigned i = 0; i < size; i += 2)
        to[i / 2] = (uint16_t)(from[i] | from[i + 1] << 8);
}

/* A PDU to send. In a connection a length counts the MIC. */
static void load(const ble_peripheral_t *p, unsigned i, unsigned next, const uint8_t *pdu,
                 unsigned flags, unsigned mic)
{
    volatile uint16_t *d = p->memory->send[i];
    for (unsigned k = 0; k < pdu[1] && k < PAYLOAD_SIZE; k++)
        p->memory->payload[i][k] = pdu[2 + k];
    d[1] = (uint16_t)(pdu[0] | flags | (pdu[1] + mic) << 8);
    d[2] = (uint16_t)(AT_PAYLOAD + PAYLOAD_SIZE * i);
    d[0] = (uint16_t)(AT_SEND + SEND_SIZE * next);
}

static void describe(ble_peripheral_t *p, const ble_radio_event_t *e)
{
    volatile uint16_t *cs = p->memory->control;
    bool link = e->kind == BLE_RADIO_CONNECTION;
    /* Our address stays from the advertising event before a connection. */
    for (unsigned i = 0; i < CS_UNITS; i++)
        if (!link || i < CS_OWN || i >= CS_OWN + 3)
            cs[i] = 0;
    cs[CS_ACCESS] = (uint16_t)e->access;
    cs[CS_ACCESS + 1] = (uint16_t)(e->access >> 16);
    cs[CS_CRC] = (uint16_t)e->crc_init;
    cs[CS_CRC + 1] = (uint16_t)(e->crc_init >> 16 & 0xff);
    cs[CS_SEND] = AT_SEND;
    cs[CS_SEQUENCE] = p->config.gain;
    if (!link) {
        cs[CS_FORMAT] = ADVERTISING;
        cs[CS_LINK] = e->tx[0][0] & 0x40 ? OWN_RANDOM : 0;
        cs[CS_RATE] = RATE_1M;
        octets(cs + CS_OWN, e->tx[0] + 2, 6);
        /* One channel only, named in the map and as the one after CH_IDX. */
        cs[CS_CHANNEL] = (uint16_t)(CHANNEL_STEP | (e->channel == 37 ? 39 : e->channel - 1));
        cs[CS_MAP + 2] = (uint16_t)(1u << (5 + e->channel - 37));
        cs[CS_DURATION] = ADVERTISING_SLOTS;
        load(p, 0, 1, e->tx[0], 0, 0);
        load(p, 1, 0, e->tx[1], 0, 0);
        return;
    }
    const ble_radio_link_t *l = e->link;
    cs[CS_FORMAT] = PERIPHERAL;
    cs[CS_LINK] = (uint16_t)((l->decrypt ? DECRYPT : 0) | (l->encrypt ? ENCRYPT : 0));
    cs[CS_RATE] = RATE_1M | RATE_LINK;
    /* The core adds a hop and applies a map. Undone beforehand, both leave
     * the channel the link layer chose. */
    cs[CS_CHANNEL] = (uint16_t)(CHANNEL_STEP | HOP << 8 | (e->channel + 37 - HOP) % 37);
    cs[CS_MAP] = cs[CS_MAP + 1] = 0xffff;
    cs[CS_MAP + 2] = 0x1f;
    cs[CS_LONGEST] = 251;
    /* With no buffer free a packet leaves no descriptor, and after two of them SN
     * is back where it was. So the bit for a sent empty PDU starts at 0: set again,
     * it says that we answered. With nothing else to send the core sends the same
     * empty PDU either way. */
    p->blind = p->pending == BLE_PERIPHERAL_BUFFERS && !e->tx_count;
    cs[CS_SEQUENCE] |= (uint16_t)((l->nesn ? NESN : 0) | (l->sn ? SN : 0) |
                                  (l->last == 1 && !p->blind ? LAST_EMPTY : 0));
    uint32_t window = BLE_PERIPHERAL_DEAF_US + e->window;
    /* What the field means in slots is open, so that form is the last resort. */
    cs[CS_WINDOW] = (uint16_t)(window <= WINDOW_LONGEST ? window
                               : window <= 2 * WINDOW_LONGEST ? WINDOW_LONGEST
                                   : IN_SLOTS | (window + SLOT_US - 1) / SLOT_US);
    /* Down to whole slots, but never too short for one exchange at the end
     * of the window. */
    uint32_t slots = (BLE_PERIPHERAL_DEAF_US + e->limit) / SLOT_US;
    uint32_t least = (window + EXCHANGE_US + END_US + SLOT_US - 1) / SLOT_US;
    cs[CS_DURATION] = (uint16_t)(slots > least ? slots : least);
    octets(cs + CS_KEY, l->key, 16);
    octets(cs + CS_IV, l->iv, 8);
    counter(cs + CS_SENT, l->sent);
    counter(cs + CS_RECEIVED, l->received);
    for (unsigned i = 0; i < e->tx_count; i++)
        load(p, i, i + 1, e->tx[i], i + 1u < e->tx_count ? MORE : 0, l->encrypt ? 4 : 0);
    /* The end of the list: a descriptor the core has nothing to do with. */
    p->memory->send[e->tx_count][0] = (uint16_t)(DONE | (AT_SEND + SEND_SIZE * e->tx_count));
}

/* From here on ble_ll_done() with `missed` follows from the timer. */
static void miss(ble_peripheral_t *p)
{
    uint32_t at[2];
    p->state = MISSED;
    sample(p);
    later(p, TIMER_US, at);
    timer(p, at);
}

/* What the core is about to do is what describe() asked for. */
static bool proper(const ble_peripheral_t *p)
{
    const volatile uint16_t *cs = p->memory->control;
    const ble_radio_event_t *e = p->event;
    bool link = e->kind == BLE_RADIO_CONNECTION;
    return rd(p, RF_TEST) == 0 && rd(p, MAP_ENABLE) == MAPPED && !(rd(p, HOP_CHANNEL) & HOP_SOFTWARE) &&
           (rd(p, HOP_CHANNEL) & HOP_STEPS) == HOP_STEPS_OURS &&
           (cs[CS_FORMAT] & 0x1f) == (link ? PERIPHERAL : ADVERTISING) &&
           (!link || !e->link->encrypt || cs[CS_LINK] & ENCRYPT) && vouched(p, e->channel);
}

static void kick(ble_peripheral_t *p)
{
    bool good = proper(p);
    p->stats.refused += !good;
    sample(p);
    if (!good || distance(p, p->opening) < 2 * KICK_US) {
        miss(p);
        return;
    }
    unsigned slots = p->memory->control[CS_DURATION];
    volatile uint16_t *t = &p->memory->table[ENTRY_UNITS * p->entry];
    t[1] = (uint16_t)p->opening[0];
    t[2] = (uint16_t)(p->opening[0] >> 16);
    t[3] = (uint16_t)(HALF_SLOT - 1 - p->opening[1]);
    t[4] = AT_CONTROL / 2;
    t[5] = (uint16_t)(IN_SLOTS | slots);
    t[6] = ENTRY_LEVELS;
    t[7] = ENTRY_COEX;
    t[0] = ENTRY_LE | ENTRY_PRIORITY;
    settle();
    p->programmed = p->entry;
    p->entry = (p->entry + 1) % ENTRIES;
    p->state = RUNNING;
    wr(p, KICK, TOP | p->programmed);
    const uint32_t end[2] = {(p->opening[0] + 2 * slots + GUARD) & CLOCK_MASK, p->opening[1]};
    timer(p, end);
}

/* The oldest buffer goes back to the core. */
static void release(ble_peripheral_t *p)
{
    arm(p, p->head);
    p->head = (p->head + 1) % BLE_PERIPHERAL_BUFFERS;
    p->pending--;
}

static void start(void *context, const ble_radio_event_t *event)
{
    ble_peripheral_t *p = context;
    if (p->state != IDLE)
        return; /* off or broken: no event ever ends */
    p->event = event;
    p->result = (ble_radio_result_t){.missed = false};
    p->quietly = false;
    if (event->link) {
        p->sn = event->link->sn;
        p->nesn = event->link->nesn;
    }
    while (!event->link && p->pending)
        release(p); /* what an earlier link never took */
    describe(p, event);
    sample(p);
    uint32_t early = event->kind == BLE_RADIO_CONNECTION ? BLE_PERIPHERAL_DEAF_US : 0;
    int32_t ahead = (int32_t)(event->start - early - microseconds(p->slots, p->up));
    if (ahead < KICK_US) {
        miss(p);
        return;
    }
    later(p, (uint32_t)ahead, p->opening);
    int32_t wait = ahead - KICK_US - PREPARE_US - p->config.latency;
    if (wait < TIMER_US) {
        kick(p);
        return;
    }
    uint32_t at[2];
    p->state = WAITING;
    later(p, (uint32_t)wait, at);
    timer(p, at);
}

/* Received packets. */

/* The end of a packet's access address, on our clock. */
static uint32_t stamped(const ble_peripheral_t *p, const volatile uint16_t *d)
{
    uint32_t slot = (d[RX_SLOT] | (uint32_t)d[RX_SLOT + 1] << 16) & CLOCK_MASK, fine = d[RX_FINE] & 0x3ff;
    return microseconds(p->slots - ((p->clock - slot) & CLOCK_MASK),
                        fine < HALF_SLOT ? HALF_SLOT - 1 - fine : 0);
}

/* The length to hand over, 0 for a packet that ends here. */
static unsigned inspect(ble_peripheral_t *p, unsigned i)
{
    const volatile uint16_t *d = p->memory->ring[i];
    const volatile uint8_t *b = p->memory->buffer[i];
    ble_radio_result_t *r = &p->result;
    bool link = p->event->kind == BLE_RADIO_CONNECTION;
    unsigned status = d[RX_STATUS], head = d[RX_HEADER] & 0xff, size = d[RX_HEADER] >> 8;
    for (unsigned k = 1; k <= 4; k++)
        if (b[BUFFER_SIZE - k] != CANARY) {
            p->stats.overrun++;
            r->mic_failed = link; /* the peer thinks we have it: end the link */
            return 0;
        }
    if (status & RX_NOTHING || r->mic_failed)
        return 0;
    if (link && !r->synced) {
        /* The preamble began 40 us before the timestamp. The core may keep
         * quiet about a first packet that it had before. The next one comes
         * 460 us later at the earliest and is no anchor. */
        uint32_t time = stamped(p, d) - PREAMBLE_US;
        r->synced = (int32_t)(time - p->event->start - p->event->window) <= ANCHOR_US;
        if (r->synced)
            r->time = time;
    }
    if (status & RX_ERRORS)
        return 0;
    if (!link) {
        if ((head & 0xf) != 5 || size != 34 || r->valid)
            return 0; /* a SCAN_REQ, which the core has answered */
        r->valid = true;
        r->time = stamped(p, d) + (2 + 34 + 3) * 8;
        return size;
    }
    r->valid = true;
    if ((head >> 2 & 1) != p->sn) {
        p->sn ^= 1;
        r->confirmed = true;
    }
    if ((head >> 3 & 1) != p->nesn)
        return 0; /* sent again: our acknowledgement was lost */
    if (status & RX_BAD_MIC || (size && size < 5 && p->event->link->decrypt)) {
        r->mic_failed = true;
        return 0;
    }
    p->nesn ^= 1;
    return size && p->event->link->decrypt ? size - 4 : size;
}

/* Look at what has arrived, then hand over from the oldest on. What finds no
 * buffer of the link layer waits in the ring for the next event. The ring is
 * longer than the link layer's list, so that acknowledgements still arrive.
 * The caller has just read the clock, before a reset if there was one. */
static void drain(ble_peripheral_t *p)
{
    ble_peripheral_memory_t *m = p->memory;
    ble_radio_result_t *r = &p->result;
    while (p->pending < BLE_PERIPHERAL_BUFFERS) {
        unsigned i = (p->head + p->pending) % BLE_PERIPHERAL_BUFFERS;
        if (!(m->ring[i][RX_NEXT] & DONE) || m->ring[i][RX_STATUS] & RX_NOT_WRITTEN)
            break;
        settle();
        p->keep[i] = (uint8_t)inspect(p, i);
        p->pending++;
    }
    while (p->pending) {
        unsigned i = p->head, size = p->keep[i];
        if (size) {
            if (r->received == p->event->rx_count)
                break;
            uint8_t *to = p->event->rx[r->received++];
            to[0] = (uint8_t)m->ring[i][RX_HEADER];
            to[1] = (uint8_t)size;
            for (unsigned k = 0; k < size && k < BLE_RADIO_SLOT - 2; k++)
                to[2 + k] = m->buffer[i][BUFFER_HEAD + k];
        }
        release(p);
    }
}

static void done(ble_peripheral_t *p)
{
    ble_radio_result_t result = p->result;
    bool tell = !p->quietly;
    timer_off(p);
    p->state = IDLE;
    p->event = NULL;
    if (result.missed)
        p->stats.missed++;
    else
        p->stats.events++;
    if (tell)
        ble_ll_done(p->config.ll, &result); /* usually calls start() */
}

/* The core is through with the event. */
static void finish(ble_peripheral_t *p)
{
    const volatile uint16_t *cs = p->memory->control;
    ble_radio_link_t *l = p->event->link;
    drain(p);
    p->memory->table[ENTRY_UNITS * p->programmed] = ENTRY_IDLE;
    if (l) {
        while (p->result.acked < p->event->tx_count && p->memory->send[p->result.acked][0] & DONE)
            p->result.acked++;
        /* With every buffer full a packet leaves no descriptor, only this. */
        uint8_t sn = cs[CS_SEQUENCE] & SN ? 1 : 0;
        if (p->result.acked || sn != l->sn)
            p->result.confirmed = p->result.valid = true;
        p->result.valid |= p->blind && cs[CS_SEQUENCE] & LAST_EMPTY;
        l->nesn = cs[CS_SEQUENCE] & NESN ? 1 : 0;
        l->sn = sn;
        bool answered = p->result.synced || p->result.valid;
        l->last = cs[CS_SEQUENCE] & LAST_EMPTY ? 1 : answered && p->result.acked < p->event->tx_count ? 2
                : p->blind && !answered ? l->last : 0;
        l->sent = counted(cs + CS_SENT);
        l->received = counted(cs + CS_RECEIVED);
    }
}

/* The core did not do what it should: take the event back by a reset, so
 * that it cannot begin later. */
static void recover(ble_peripheral_t *p)
{
    bool begun = (p->memory->table[ENTRY_UNITS * p->programmed] & ENTRY_STATE) >= ENTRY_BEGUN;
    bool idle = reset(p);
    if (begun)
        finish(p);
    else
        p->result.missed = true;
    if (!idle || bring_up(p) != BLE_CORE_OK) {
        off(p, BLE_CORE_FAULT);
        p->on = true; /* stop() still has to run */
        p->broken = true;
        p->config.notify(p->config.context);
        return;
    }
    done(p);
}

void ble_peripheral_interrupt(ble_peripheral_t *p)
{
    if (p->state == OFF)
        return;
    uint32_t status = rd(p, INT_STATUS) & (INT_ALWAYS | INT_TIMER);
    if (!status)
        return;
    wr(p, INT_CLEAR, status);
    if (status & INT_ERROR)
        p->stats.error = rd(p, ERROR_TYPE);
    if (p->state != RUNNING) {
        if (!(status & INT_TIMER))
            return;
        if (p->state == WAITING) {
            kick(p);
        } else if (p->state == MISSED) {
            p->result.missed = true;
            done(p);
        }
        return;
    }
    sample(p);
    if (status & INT_SKIP) {
        p->memory->table[ENTRY_UNITS * p->programmed] = ENTRY_IDLE;
        p->result.missed = true;
        done(p);
    } else if (status & INT_END) {
        finish(p);
        done(p);
    } else if (status & (INT_ERROR | INT_TIMER)) {
        p->stats.stalled++;
        recover(p);
    } else {
        drain(p);
    }
}

/* The rest of ble_radio_t. */

static uint32_t now(void *context)
{
    ble_peripheral_t *p = context;
    uint32_t held = hold(p);
    sample(p);
    uint32_t us = microseconds(p->slots, p->up);
    restore(p, held);
    return us;
}

static bool cancel(void *context, bool wait)
{
    ble_peripheral_t *p = context;
    uint32_t held = hold(p);
    bool gone = p->state == WAITING || p->state == MISSED;
    if (gone) {
        timer_off(p);
        p->state = IDLE;
        p->event = NULL;
    } else if (wait && p->state == RUNNING) {
        p->quietly = true;
        put(p, CONTROL, ADVERTISING_ABORT, ADVERTISING_ABORT);
    }
    restore(p, held);
    if (!wait)
        return gone;
    /* The event's own time limit ends this if nothing else does. */
    while (p->state == RUNNING) {
        held = hold(p);
        ble_peripheral_interrupt(p);
        restore(p, held);
        spin(p);
    }
    if (!gone && p->state == IDLE)
        put(p, CONTROL, ADVERTISING_ABORT, 0);
    return true;
}

static void lock(void *context)
{
    ble_peripheral_t *p = context;
    p->held = hold(p);
}

static void unlock(void *context)
{
    ble_peripheral_t *p = context;
    restore(p, p->held);
}

static void notify(void *context)
{
    ble_peripheral_t *p = context;
    p->config.notify(p->config.context);
}

/* start() and stop(). */

static bool fits(const ble_peripheral_config_t *c)
{
    if (!c->ll || !c->hold || !c->restore || !c->notify || !c->fill || !c->vouch || !c->power ||
        !c->silence || !c->timing || !c->timing_count || c->latency > 5000)
        return false;
    /* Power-up times and path delays only, and only their transmit half. */
    for (unsigned i = 0; i < c->timing_count; i++) {
        const ble_core_field_t *f = &c->timing[i];
        if (f->offset < 0x080 || f->offset > 0x09c || f->offset & 3 || f->value & ~f->mask)
            return false;
    }
    return true;
}

ble_core_status_t ble_peripheral_start(ble_peripheral_t *p, const ble_peripheral_config_t *config,
                                       ble_peripheral_memory_t *memory, ble_radio_t *radio)
{
    if (!p)
        return BLE_CORE_BAD_ARGS;
    *p = (ble_peripheral_t){.state = OFF};
    if (!config || !memory || !radio || !fits(config))
        return BLE_CORE_BAD_ARGS;
    p->config = *config;
    p->memory = memory;
    p->arbiter = rd(p, ARBITER.address);
    config->silence(config->context);
    if (!reset(p))
        return off(p, BLE_CORE_NO_RESET);
    /* The fill ends every statement of power, so the PHY vouches after it. */
    if (!config->fill(config->context) || !config->vouch(config->context) ||
        rd(p, HOP_CHANNEL) & HOP_SOFTWARE || (rd(p, HOP_CHANNEL) & HOP_STEPS) != HOP_STEPS_OURS)
        return off(p, BLE_CORE_NO_RADIO);
    for (unsigned i = 0; i < 40; i++)
        if (!vouched(p, i))
            return off(p, BLE_CORE_NO_RADIO);
    ble_core_status_t s = bring_up(p);
    if (s != BLE_CORE_OK)
        return off(p, s);
    p->slots = p->clock;
    p->state = IDLE;
    p->on = true;
    *radio = (ble_radio_t){
        .context = p,
        .ppm = config->ppm,
        .lead = (uint16_t)(BLE_PERIPHERAL_DEAF_US + KICK_US + PREPARE_US + TIMER_US + config->latency),
        .now = now, .start = start, .cancel = cancel, .lock = lock, .unlock = unlock, .notify = notify,
    };
    return BLE_CORE_OK;
}

void ble_peripheral_stop(ble_peripheral_t *p)
{
    if (!p->on)
        return;
    uint32_t held = hold(p);
    off(p, BLE_CORE_OK);
    restore(p, held);
}
#endif
