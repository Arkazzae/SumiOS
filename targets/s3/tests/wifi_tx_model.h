/* A model of the ESP32-S3 Wi-Fi MAC for host tests of the transmit
 * driver: registers, the RX ring, one TX queue and a clock in
 * microseconds. The offsets and rules are written from
 * ../radio/notes/wifi-mac.md, not from the driver. It proves that the
 * driver follows the notes, not that the notes are right.
 *
 * A broken rule is counted in hw.broken and printed.
 *
 * With WIFI_MODEL_MEMORY, an array, the driver lays out its own memory there
 * and sets its own channel (wifi_path_chip.c). */
#pragma once
#include "../wifi/mac_tx.h"
#include <stdio.h>
#include <string.h>

#ifdef WIFI_MODEL_MEMORY
enum { RX_COUNT = 1, RX_SIZE = WIFI_MAC_BUFFER, TX_COUNT = 1, DEVICE = 0x3fca0000 };
#else
enum { RX_COUNT = 4, RX_SIZE = 1700, TX_COUNT = 3, DEVICE = 0x3fca0000 };
#endif

/* What happens to an attempt. */
typedef enum {
    AIR_ACK,        /* arrives, acknowledged */
    AIR_LOST,       /* does not arrive */
    AIR_ACK_LOST,   /* arrives, the ACK does not */
    AIR_COLLISION,  /* the queue reports a collision, nothing is sent */
    AIR_BUSY,       /* the medium never gets free; the lifetime ends */
    AIR_SILENT,     /* never starts and never reports */
    AIR_STUCK,      /* leaves, and never reports */
    AIR_LATE,       /* leaves, and reports 80 ms later */
    AIR_INSTANT,    /* arrives and reports before the next register access */
    AIR_ERROR,      /* result 4 with hw.code */
    AIR_ODD,        /* a result value ESP-IDF does not use */
} outcome_t;

typedef struct {
    uint8_t bytes[WIFI_FRAME_MAX + 4];
    unsigned size, rate, channel, response, backoff, key;
    bool arrived, answering;
    uint64_t at;
} on_air_t;

static struct {
    wifi_mac_desc_t rx[RX_COUNT], tx[TX_COUNT];
    uint8_t rx_buffers[WIFI_MAC_BUFFERS(RX_COUNT, RX_SIZE)] __attribute__((aligned(4)));
    uint8_t tx_buffers[WIFI_TX_BUFFERS(TX_COUNT)] __attribute__((aligned(4)));
    uint8_t end[4];
} arena;

static struct {
    uint32_t regs[0x1400 / 4];
    uint64_t us;
    uint32_t cur, last;         /* next RX descriptor, and the one filled last */
    unsigned channel, broken, writes, tx_writes, dropped, acks;
    bool may_send;              /* the test has opened a run */
    enum { IDLE, WAITING, COLLIDED, ON_AIR, REPORTED, TAKEN } state;
    outcome_t outcome;
    outcome_t script[16];
    unsigned script_size, script_at;
    unsigned code;
    uint64_t begin, finish, held;
    bool result_read, let_go;
    uint16_t order[12];
    unsigned steps;
    on_air_t air[64];
    unsigned sent;              /* attempts on the air */
    unsigned commits;
    void (*heard)(const on_air_t *frame);
    int power;
    unsigned asked;             /* channel of the last power question */
    uint8_t dice;
    bool no_dice;
} hw;

static wifi_mac_t mac;
static wifi_tx_t tx;
static wifi_driver_t driver;

#define RULE(ok, text) do { if (!(ok)) { hw.broken++; \
    fprintf(stderr, "model: %s (line %d, %llu us)\n", text, __LINE__, (unsigned long long)hw.us); } } while (0)
#define REG(offset) hw.regs[(offset) / 4]

#ifndef WIFI_MODEL_MEMORY
#define WIFI_MODEL_MEMORY ((uint8_t *)&arena)
#define OWN_CHANNEL 0
#else
#define OWN_CHANNEL 1
#endif

static void *pointer(uint32_t device)
{
    return WIFI_MODEL_MEMORY + (device - DEVICE);
}

static uint32_t to_device(void *context, const void *p)
{
    (void)context;
    return DEVICE + (uint32_t)((const uint8_t *)p - WIFI_MODEL_MEMORY);
}

static unsigned airtime(unsigned rate, unsigned length)
{
    static const unsigned kbps[16] = {1000, 2000, 5500, 11000, 0, 0, 0, 0,
                                      48000, 24000, 12000, 6000, 54000, 36000, 18000, 9000};
    return (rate < 8 ? 192 : 26) + length * 8000 / kbps[rate];
}

static outcome_t next_outcome(void)
{
    if (!hw.script_size)
        return AIR_ACK;
    return hw.script[hw.script_at++ % hw.script_size];
}

static void script(unsigned n, const outcome_t *list)
{
    hw.script_size = n;
    hw.script_at = 0;
    for (unsigned i = 0; i < n; i++)
        hw.script[i] = list[i];
}
#define SCRIPT(...) do { const outcome_t list[] = {__VA_ARGS__}; \
    script(sizeof list / sizeof list[0], list); } while (0)

/* The frame leaves: read it from memory the way the hardware would. */
static void leave(void)
{
    const wifi_mac_desc_t *d = pointer(0x3fc00000u | (REG(0xd08) & 0xfffff));
    on_air_t *a = &hw.air[hw.sent++ % 64];
    unsigned length = REG(0x12f8) & 0xfff;
    memset(a, 0, sizeof *a);
    a->size = length - 4;
    a->rate = REG(0x12f8) >> 12 & 31;
    a->key = REG(0x12f8) >> 17 & 255;
    a->response = REG(0xd08) >> 24 & 7;
    a->backoff = REG(0xd04) >> 12 & 0x3ff;
    a->channel = hw.channel;
    a->answering = REG(0x064) & 1u << 16;
    a->at = hw.us;
    a->arrived = hw.outcome != AIR_LOST && hw.outcome != AIR_ERROR && hw.outcome != AIR_ODD;
    memcpy(a->bytes, pointer(d->buffer), a->size);
    REG(0xd08) &= ~(1u << 30);
    if (a->arrived && hw.heard)
        hw.heard(a);
}

static void report(void)
{
    bool group = hw.air[(hw.sent - 1) % 64].bytes[4] & 1;
    unsigned result = 0, code = 0;
    if ((hw.outcome == AIR_LOST || hw.outcome == AIR_ACK_LOST) && !group)
        result = 5;
    if (hw.outcome == AIR_ERROR)
        result = 4, code = hw.code;
    if (hw.outcome == AIR_ODD)
        result = 7;
    REG(0x1320) = result << 12 | code;
    REG(0xcb0) |= 1;
    REG(0xc3c) |= 1 << 7;
    hw.result_read = false;
    hw.state = REPORTED;
}

static void progress(void)
{
    if (hw.state == WAITING && hw.us >= hw.begin && !hw.held) {
        if (hw.outcome == AIR_COLLISION) {
            REG(0xca8) |= 1;
            hw.state = COLLIDED;
        } else if (hw.outcome == AIR_BUSY) {
            if (hw.us >= hw.begin + (REG(0xd04) & 0xfff) * 1024u)
                REG(0xca8) |= 1 << 16;
        } else if (hw.outcome != AIR_SILENT) {
            leave();
            hw.state = ON_AIR;
        }
    }
    if (hw.state == ON_AIR && hw.us >= hw.finish && hw.outcome != AIR_STUCK)
        report();
}

/* Both start bits were written: everything must be in place. */
static void commit(uint32_t value)
{
    /* Section 4.5: lifetime, PLCP0, PLCP1, interface, antenna word,
     * duration, HT-SIG, TXOP, coexistence priorities, backoff, start. */
    static const uint16_t order[] = {0xd04, 0xd08, 0x12f8, 0x12fc, 0x1314, 0x1318, 0x1310,
                                     0x1314, 0x12fc, 0xd04, 0xd08};
    const unsigned count = sizeof order / sizeof order[0];
    RULE(hw.steps >= count, "start with registers missing");
    for (unsigned i = 0; hw.steps >= count && i < count; i++)
        RULE(hw.order[hw.steps - count + i] == order[i], "registers written out of order");
    RULE(hw.state == IDLE || hw.state == TAKEN, "start while the queue is in use");
    RULE(!(REG(0xcb0) & 1) && !(REG(0xca8) & 0x10001), "start with an old report pending");
    RULE(!(REG(0xc50) >> 30), "start with the medium held");
    RULE(value >> 30 == 3 && value & 1u << 21 && !(value & 1u << 22), "PLCP0 fixed bits");
    RULE(hw.channel >= 1 && hw.channel <= 13, "channel");
    RULE(OWN_CHANNEL || hw.asked == hw.channel, "power checked for another channel");
    const wifi_mac_desc_t *d = pointer(0x3fc00000u | (value & 0xfffff));
    RULE(OWN_CHANNEL || (d >= arena.tx && d < arena.tx + TX_COUNT), "descriptor address");
    unsigned length = REG(0x12f8) & 0xfff, rate = REG(0x12f8) >> 12 & 31;
    const uint8_t *f = pointer(d->buffer);
    RULE(d->word >> 30 == 3 && !(d->word & 1u << 29) && !d->next, "descriptor flags");
    RULE((d->word >> 12 & 0xfff) == length && (d->word & 0xfff) >= length, "descriptor length");
    RULE(!memcmp(f + length - 4, "\0\0\0\0", 4), "four zero octets after the frame");
    RULE((value >> 24 & 7) == !(f[4] & 1), "expected response");
    RULE((REG(0x12f8) >> 17 & 255) == (f[1] & 0x40 ? 0xc0 : 0), "key selection");
    RULE((REG(0x1310) & 0x7ffff) == length, "length copy");
    RULE((REG(0x1314) >> 5 & 1) && (REG(0x1314) >> 24 & 15) == 0, "PLCP2 fixed bits");
    RULE((REG(0x1314) >> 6 & 255) == (rate < 8 ? rate : 11), "protection rate");
    unsigned duration = f[2] | f[3] << 8;
    RULE(REG(0x1318) == duration * 0x10001u, "duration register");
    RULE(!(REG(0x12fc) & 0xfffffff1u), "interface and priorities");
    RULE((REG(0xd04) >> 24 & 15) == 3, "AIFSN");
    RULE((REG(0xd04) & 0xfff) > 0, "lifetime");
    hw.commits++;
    hw.outcome = next_outcome();
    hw.state = WAITING;
    hw.let_go = false;
    hw.begin = hw.us + 50 + (REG(0xd04) >> 12 & 0x3ff) * 20;
    hw.finish = hw.begin + airtime(rate, length) + (f[4] & 1 ? 0 : 320);
    if (hw.outcome == AIR_LATE)
        hw.finish = hw.begin + 80000;
    if (hw.outcome == AIR_INSTANT)
        hw.begin = hw.finish = hw.us;
}

static uint32_t reg_read(void *context, unsigned offset)
{
    (void)context;
    progress();
    if (offset == 0x08c)
        return hw.cur;
    if (offset == 0x1320)
        hw.result_read = true;
    return REG(offset);
}

static bool queue_register(unsigned offset)
{
    return offset == 0xd04 || offset == 0xd08 || (offset >= 0x12f8 && offset < 0x1344);
}

static void start_word(uint32_t value)
{
    uint32_t old = REG(0xd08);
    if (value >> 30 == 3) {
        REG(0xd08) = value;
        commit(value);
        return;
    }
    RULE(value >> 30 != 1, "valid without enable");
    if (hw.state == WAITING && !(value & 1u << 30)) {
        RULE(hw.held && hw.us - (hw.held - 1) >= 16, "waiting frame withdrawn on a live medium");
        RULE(old & 1u << 30, "start bits");
        hw.state = TAKEN;
    } else if (hw.state == ON_AIR) {
        if (hw.held)
            hw.let_go = true;   /* asked, and it had left already */
        else
            RULE((hw.outcome == AIR_STUCK || hw.outcome == AIR_LATE) && hw.let_go, "queue emptied under a frame");
    } else if (hw.state == COLLIDED || hw.state == REPORTED) {
        RULE(value >> 30 == 0 || hw.held, "start bits left after a report");
        if (hw.state == REPORTED && !(REG(0xcb0) & 1))
            hw.state = IDLE;
        else if (hw.state == COLLIDED && value >> 30 == 0)
            hw.state = IDLE;
    }
    REG(0xd08) = value;
}

static void reg_write(void *context, unsigned offset, uint32_t value)
{
    (void)context;
    progress();
    hw.writes++;
    bool answer = offset >= 0x040 && offset < 0x084 && offset != 0x080 &&
                  !(offset >= 0x064 && (offset - 0x064) % 8 == 0 && !(value & 1u << 16));
    if (queue_register(offset) || answer || offset == 0xc50 || offset == 0xca4 ||
        offset == 0xcac) {
        hw.tx_writes++;
        RULE(hw.may_send, "transmit register written outside a run");
    }
    RULE(offset < 0x400 || offset >= 0x450, "ACK rate register written");
    RULE(offset < 0x800 || offset >= 0x844, "crypto register written");
    RULE(offset < 0x1344 && (offset < 0x1000 || queue_register(offset)), "other queue or key table");
    RULE(offset < 0xcb4 || offset >= 0xd04 || queue_register(offset), "other queue");
    RULE(offset != 0xc34 || !value, "interrupt enabled");
    if (offset >= 0x064 && offset < 0x084 && (value & 1u << 16)) {
        RULE(offset == 0x064, "other address slot enabled");
        RULE(REG(0x060) == 0xffffffffu && (REG(0x064) & 0xffff) == 0xffff, "address mask");
        RULE((REG(0x040) || REG(0x044)) && !(REG(0x040) & 1), "own address");
    }
    if ((offset == 0x040 || offset == 0x044) && REG(0x064) & 1u << 16)
        RULE(false, "address changed while the filter is on");
    if (queue_register(offset)) {
        if (hw.steps == 12) {
            memmove(hw.order, hw.order + 1, sizeof hw.order - sizeof hw.order[0]);
            hw.steps--;
        }
        hw.order[hw.steps++] = offset;
    }
    if (offset == 0xd08) {
        start_word(value);
        return;
    }
    if (queue_register(offset))
        RULE(hw.state != WAITING && hw.state != ON_AIR, "queue changed under a frame");
    if (offset == 0xc50)
        hw.held = value >> 30 == 3 ? (hw.held ? hw.held : hw.us + 1) : 0;
    if (offset == 0xcac) {
        RULE(!(value & 1) || hw.result_read, "done bit cleared before the result was read");
        REG(0xcb0) &= ~value;
        return;
    }
    if (offset == 0xca4) {
        REG(0xca8) &= ~value;
        return;
    }
    if (offset == 0xc40) {
        REG(0xc3c) &= ~value;
        return;
    }
    if (offset == 0x088)
        hw.cur = value;
    if (offset == 0xd14 && value & 2)
        value |= 1;
    if (offset == 0x084 && value & 1) {
        value &= ~1u;
        if (!hw.cur && hw.last)             /* the list went on after its end */
            hw.cur = ((wifi_mac_desc_t *)pointer(hw.last))->next;
    }
    REG(offset) = value;
}

static const wifi_mac_io_t io = {reg_read, reg_write};

/* A frame arrives. True if the MAC would acknowledge it. */
static bool arrive(const uint8_t *frame, unsigned size, int rssi)
{
    uint8_t own[6] = {REG(0x040), REG(0x040) >> 8, REG(0x040) >> 16, REG(0x040) >> 24,
                      REG(0x044), REG(0x044) >> 8};
    bool ack = REG(0x064) & 1u << 16 && size >= 10 && !memcmp(frame + 4, own, 6);
    hw.acks += ack;
    if (!(REG(0x084) & 1u << 31) || !hw.cur || size + 52 > RX_SIZE) {
        hw.dropped++;
        return ack;
    }
    wifi_mac_desc_t *d = pointer(hw.cur);
    uint8_t *b = pointer(d->buffer);
    memset(b, 0, WIFI_MAC_META);
    b[0] = (uint8_t)rssi;
    uint32_t info = size + 4;
    memcpy(b + 44, &info, 4);
    memcpy(b + WIFI_MAC_META, frame, size);
    d->word = 3u << 30 | (WIFI_MAC_META + size + 4) << 12 | RX_SIZE;
    hw.last = hw.cur;
    hw.cur = d->next;
    return ack;
}

static void model_tune(void *context, unsigned channel)
{
    (void)context;
    /* A queue that was given up no longer holds the receiver. */
    RULE((hw.state != WAITING && hw.state != ON_AIR) || hw.let_go, "channel changed under a frame");
    RULE(!(REG(0x064) & 1u << 16), "channel changed with automatic ACK on");
    hw.channel = channel;
}

static uint32_t model_ms(void *context)
{
    (void)context;
    return (uint32_t)(hw.us / 1000);
}

static bool model_random(void *context, uint8_t *out, unsigned size)
{
    (void)context;
    if (hw.no_dice)
        return false;
    while (size--)
        *out++ = 0x40 + hw.dice++;
    return true;
}

static int model_power(void *context, unsigned channel, unsigned rate)
{
    (void)context;
    (void)rate;
    hw.asked = channel;
    return hw.power;
}

static void model_delay(void *context, unsigned us)
{
    (void)context;
    hw.us += us;
    progress();
}

/* Let time pass in steps of 100 us and poll at each. */
static void run_for(unsigned us)
{
    for (uint64_t end = hw.us + us; hw.us < end;) {
        hw.us += 100;
        progress();
        wifi_tx_poll(&tx, 4);
    }
}

/* Until every frame is done, at most a second. */
static void settle(void)
{
    for (unsigned i = 0; tx.used && i < 10000; i++)
        run_for(100);
}

static const uint8_t OWN[6] = {0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0xee};
static const uint8_t BSS[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};

static wifi_tx_config_t model_config(void)
{
    return (wifi_tx_config_t){.power = model_power, .power_cap = 20, .delay_us = model_delay,
                              .tries = 4};
}

/* Power on: receive driver running, transmit half prepared, no run. */
static bool model_start(void (*receive)(void *, const wifi_mac_rx_t *), void *sink,
                        const wifi_tx_config_t *config)
{
    memset(&hw, 0, sizeof hw);
    memset(&arena, 0x55, sizeof arena);
    hw.us = (uint64_t)(UINT32_MAX - 3000u) * 1000;  /* the clock wraps early */
    hw.power = 8;
    REG(0x064) = 1u << 16;                          /* as a reset leaves it */
    REG(0x1314) = 0x004002c0;
    REG(0x12fc) = 0x11111111;                       /* not zero, to see it cleared */
    wifi_mac_config_t c = {.io = &io, .address = to_device, .tune = model_tune,
                           .receive = receive, .sink = sink, .milliseconds = model_ms,
                           .random = model_random};
    if (wifi_mac_start(&mac, &c, arena.rx, arena.rx_buffers, RX_COUNT, RX_SIZE) != WIFI_MAC_OK ||
        !wifi_tx_start(&tx, &mac, config, arena.tx, arena.tx_buffers, TX_COUNT))
        return false;
    wifi_tx_driver(&tx, &driver);
    return true;
}

static bool model_arm(unsigned frames, unsigned per_second, unsigned ms)
{
    hw.may_send = true;
    bool ok = wifi_tx_arm(&tx, &(wifi_tx_run_t){frames, per_second, ms});
    if (!ok && !tx.armed)
        hw.may_send = false;
    return ok;
}
