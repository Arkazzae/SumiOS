/* ESP32-S3 Wi-Fi MAC, transmit side. Register offsets are from
 * WIFI_MAC_BASE. Facts, sources and evidence levels are in
 * ../radio/notes/wifi-mac.md, sections 4.1, 4.2 and 4.5. */
#include "mac_tx.h"
#if WIFI_MAC_TRANSMIT
#include "mac_io.h"
#include <string.h>

enum {
    /* Own address filter 0. Bit 16 of the last word turns it on and
     * with it the automatic ACK. */
    OWN_LOW = 0x040,
    OWN_HIGH = 0x044,
    OWN_MASK_LOW = 0x060,
    OWN_MASK_HIGH = 0x064,
    OWN_ON = 1 << 16,

    INT_CLEAR = 0xc40,
    INT_TX = 1 << 7 | 1 << 8 | 1 << 19,
    MEDIUM = 0xc50,           /* [31:30] = 3 holds transmission back */

    STOP_CLEAR = 0xca4,       /* clears the bits of STOPPED */
    STOPPED = 0xca8,          /* [10:0] collision, [23:16] timeout */
    DONE_CLEAR = 0xcac,
    DONE = 0xcb0,             /* [3:0] */
    COLLISION = 0,            /* shift of the bitmap in STOPPED */
    TIMEOUT = 16,

    /* Hardware queue 0. */
    QUEUE = 1 << 0,
    ACCESS = 0xd04,           /* lifetime, backoff, AIFSN, priority */
    START = 0xd08,            /* descriptor and start bits */
    FORMAT = 0x12f8,          /* length, rate, key selection */
    PRIORITY = 0x12fc,        /* interface and coexistence priorities */
    LENGTH = 0x1310,
    PROTECT = 0x1314,         /* protection rate and fixed bits */
    DURATION = 0x1318,
    RESULT = 0x1320,          /* [15:12] result */
};

#define QUEUE_VALID (1u << 30)
#define QUEUE_ENABLE (1u << 31)
#define MEDIUM_HELD (3u << 30)

enum {
    WANT_ACK = 1 << 24,       /* expected response, in START */
    KEY_SOFTWARE = 0xc0,      /* key selection: encrypted by software */
    DESC_LENGTH = 12,
    AIFSN = 3,                /* best effort, 802.11 defaults */
    WINDOW_MIN = 15,
    WINDOW_MAX = 1023,
    HARDWARE_LIFETIME = 30,   /* units of 1024 us */
    FCS = 4,
};

#define DESC_READY (1u << 31 | 1u << 30)

static uint32_t now(const wifi_tx_t *t)
{
    return t->mac->config.milliseconds(t->mac->config.context);
}

static uint8_t *buffer(const wifi_tx_t *t, unsigned i)
{
    return t->buffers + i * WIFI_TX_BUFFER;
}

static void change(wifi_mac_t *m, unsigned offset, uint32_t clear, uint32_t set)
{
    wr(m, offset, (rd(m, offset) & ~clear) | set);
}

static bool ofdm(unsigned rate)
{
    return rate >= 8;
}

static bool usable(unsigned rate)
{
    return rate <= WIFI_RATE_11M || (rate >= 8 && rate <= 15);
}

/* Duration field: SIFS and the ACK, sent at the highest mandatory rate
 * not above ours (IEEE 802.11-2020 9.2.5 and 10.6.6.5). OFDM counts the
 * 6 us signal extension. DSSS assumes a 1 Mbps ACK. */
static unsigned ack_time(unsigned rate)
{
    switch (rate) {
    case WIFI_RATE_6M:
    case WIFI_RATE_9M:
        return 10 + 44 + 6;
    case WIFI_RATE_12M:
    case WIFI_RATE_18M:
        return 10 + 32 + 6;
    default:
        return ofdm(rate) ? 10 + 28 + 6 : 10 + 192 + 112;
    }
}

static bool power_ok(const wifi_tx_t *t, unsigned channel, unsigned rate)
{
    if (!t->config.power)
        return false;
    int power = t->config.power(t->mac->config.context, channel, rate);
    return power != WIFI_TX_NO_POWER && power <= t->config.power_cap;
}

/* Load our address into filter 0, or empty it. The enable bit goes in
 * last and comes out first. An acknowledgement is a transmission too,
 * so it needs the same vouched power as a frame. */
static void respond(wifi_tx_t *t, bool on)
{
    wifi_mac_t *m = t->mac;
    on = on && t->armed && t->have_own && power_ok(t, t->mac->channel, t->config.basic);
    if (on == t->responding)
        return;
    change(m, OWN_MASK_HIGH, OWN_ON, 0);
    const uint8_t *a = t->own;
    wr(m, OWN_LOW, on ? a[0] | a[1] << 8 | a[2] << 16 | (uint32_t)a[3] << 24 : 0);
    wr(m, OWN_HIGH, on ? a[4] | a[5] << 8 : 0);
    if (on) {
        wr(m, OWN_MASK_LOW, 0xffffffffu);
        wr(m, OWN_MASK_HIGH, 0xffff);
        change(m, OWN_MASK_HIGH, 0, OWN_ON);
    }
    t->responding = on;
}

static void clear_stopped(wifi_mac_t *m, unsigned kind)
{
    uint32_t mask = kind == COLLISION ? 0x7ffu : 0xffu << TIMEOUT;
    change(m, STOP_CLEAR, mask, (uint32_t)QUEUE << kind);
}

/* Take the queue out of use and forget what it reported. */
static void empty_queue(wifi_tx_t *t)
{
    wifi_mac_t *m = t->mac;
    wr(m, START, 0);
    if (rd(m, DONE) & QUEUE)
        change(m, DONE_CLEAR, 0, QUEUE);
    uint32_t stopped = rd(m, STOPPED);
    if (stopped >> COLLISION & QUEUE)
        clear_stopped(m, COLLISION);
    if (stopped >> TIMEOUT & QUEUE)
        clear_stopped(m, TIMEOUT);
}

/* True if the frame was taken back before it left. False if the
 * hardware has it already and will still report it. */
static bool take_back(wifi_tx_t *t)
{
    wifi_mac_t *m = t->mac;
    change(m, MEDIUM, MEDIUM_HELD, MEDIUM_HELD);
    t->config.delay_us(m->config.context, 16);
    bool waiting = rd(m, START) & QUEUE_VALID;
    change(m, START, QUEUE_VALID, 0);
    change(m, MEDIUM, MEDIUM_HELD, 0);
    if (waiting)
        change(m, START, QUEUE_ENABLE, 0);
    return waiting;
}

static void drop(wifi_tx_t *t, uint32_t *count)
{
    ++*count;
    t->head = (t->head + 1) % t->slots;
    t->used--;
    t->window = WINDOW_MIN;
}

static void close_run(wifi_tx_t *t)
{
    while (t->used)
        drop(t, &t->stats.refused);
    respond(t, false);
    t->armed = false;
}

static void give_up(wifi_tx_t *t)
{
    wr(t->mac, START, 0);
    t->flying = false;
    t->broken = true;
    t->stats.stuck++;
    close_run(t);
}

static bool run_over(const wifi_tx_t *t)
{
    return t->used_frames >= t->run.frames || now(t) - t->opened >= t->run.milliseconds;
}

unsigned wifi_tx_airtime(unsigned rate, unsigned length)
{
    /* Bits in a symbol of 4 us, by the rate code less 8. */
    static const uint8_t symbol[8] = {192, 96, 48, 24, 216, 144, 72, 36};
    if (!ofdm(rate)) /* 192 us of long preamble and header */
        return 192 + (rate == WIFI_RATE_1M ? 8 * length : rate == WIFI_RATE_2M ? 4 * length :
                      (length * (rate == WIFI_RATE_5M5 ? 16 : 8) + 10) / 11);
    /* 20 us of preamble and SIGNAL, 6 us of extension; 22 bits of service and tail. */
    unsigned bits = symbol[rate & 7];
    return 26 + (22 + 8 * length + bits - 1) / bits * 4;
}

#if WIFI_TX_PRODUCT
/* Bring the spans up to now. */
static void slide(wifi_tx_t *t)
{
    uint32_t passed = (now(t) - t->span_began) / WIFI_TX_SPAN_MS;
    t->span_began += passed * WIFI_TX_SPAN_MS;
    for (unsigned i = 0; i < passed && i < WIFI_TX_SPANS; i++) {
        t->span_at = (t->span_at + 1) % WIFI_TX_SPANS;
        t->span[t->span_at] = (wifi_tx_span_t){0};
    }
}

static unsigned air_units(unsigned rate, unsigned length)
{
    return (wifi_tx_airtime(rate, length) + WIFI_TX_AIR_UNIT - 1) / WIFI_TX_AIR_UNIT;
}

/* No more than run.per_second attempts and WIFI_TX_AIR_US on the air in any
 * 1000 ms, also across the end of one run and the start of the next. */
static bool too_fast(wifi_tx_t *t, unsigned rate, unsigned length)
{
    slide(t);
    unsigned attempts = 0, air = air_units(rate, length);
    for (unsigned i = 0; i < WIFI_TX_SPANS; i++) {
        attempts += t->span[i].attempts;
        air += t->span[i].air;
    }
    return attempts >= t->run.per_second || air > WIFI_TX_AIR_US / WIFI_TX_AIR_UNIT;
}

static void note(wifi_tx_t *t, unsigned rate, unsigned length)
{
    t->stats.attempts++;
    t->span[t->span_at].attempts++;
    t->span[t->span_at].air = (uint16_t)(t->span[t->span_at].air + air_units(rate, length));
}
#else
/* No more than run.per_second attempts in any 1000 ms, also across the
 * end of one run and the start of the next. */
static bool too_fast(const wifi_tx_t *t, unsigned rate, unsigned length)
{
    (void)rate;
    (void)length;
    uint32_t all = t->stats.attempts;
    if (all < t->run.per_second)
        return false;
    uint32_t oldest = t->stamp[(all - t->run.per_second) % WIFI_TX_PER_SECOND];
    return now(t) - oldest < 1000;
}

static void note(wifi_tx_t *t, unsigned rate, unsigned length)
{
    (void)rate;
    (void)length;
    t->stamp[t->stats.attempts++ % WIFI_TX_PER_SECOND] = now(t);
}
#endif

static bool to_group(const uint8_t *frame)
{
    return frame[4] & 1;
}

static unsigned pick_rate(const wifi_tx_t *t, const wifi_tx_slot_t *s, const uint8_t *frame)
{
    bool data = (frame[0] & 0x0c) == 0x08;
    if (!data || to_group(frame) || s->tries * 2 >= t->config.tries)
        return t->config.basic;
    return t->config.data;
}

/* Hand the frame at the head to the hardware. The start bits go last. */
static void launch(wifi_tx_t *t, unsigned rate)
{
    wifi_mac_t *m = t->mac;
    wifi_tx_slot_t *s = &t->slot[t->head];
    uint8_t *frame = buffer(t, t->head);
    unsigned length = s->size + FCS;
    unsigned duration = to_group(frame) ? 0 : ack_time(rate);
    frame[2] = duration;
    frame[3] = duration >> 8;

    /* If the generator fails, wait the whole window. */
    uint8_t dice[2];
    unsigned backoff = t->window;
    if (m->config.random && m->config.random(m->config.context, dice, sizeof dice))
        backoff &= dice[0] | dice[1] << 8;

    wifi_mac_desc_t *d = &t->desc[t->head];
    d->buffer = address(m, frame);
    d->next = 0;
    d->word = DESC_READY | length << DESC_LENGTH | WIFI_TX_BUFFER;
    /* The frame must be in memory before the hardware looks. */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);

    empty_queue(t);
    wr(m, INT_CLEAR, INT_TX);
    uint32_t start = (address(m, d) & 0xfffff) | 1u << 21 | (to_group(frame) ? 0 : WANT_ACK);
    unsigned key = frame[1] & WIFI_PROTECTED ? KEY_SOFTWARE : 0;
    change(m, ACCESS, 0xfff, HARDWARE_LIFETIME);
    wr(m, START, start);
    wr(m, FORMAT, length | rate << 12 | key << 17);
    change(m, PRIORITY, 1, 0);      /* interface 0 */
    change(m, PROTECT, 0xff << 6 | 0x1f, (ofdm(rate) ? WIFI_RATE_6M : rate) << 6 | 1 << 5);
    wr(m, DURATION, duration | duration << 16);
    change(m, LENGTH, 7u << 28 | 3 << 22 | 0x7ffff, (rate & 7) << 28 | 1 << 22 | length);
    change(m, PROTECT, 0xf << 24 | 3 << 22, 1 << 22);
    change(m, PRIORITY, 0xfffffff0u, 0);
    change(m, ACCESS, 0xfu << 28 | 0xf << 24 | 0x3ff << 12, AIFSN << 24 | backoff << 12);
    wr(m, START, start | QUEUE_VALID | QUEUE_ENABLE);

    t->flying = true;
    t->late = false;
    t->started = now(t);
    note(t, rate, length);
    t->used_frames++;
    s->tries++;
}

/* The attempt is over without success. `heard`: it may have been on
 * the air, so a repeat carries the Retry bit. */
static void again(wifi_tx_t *t, bool heard)
{
    wifi_tx_slot_t *s = &t->slot[t->head];
    uint8_t *frame = buffer(t, t->head);
    t->flying = false;
    if (s->tries >= t->config.tries || (heard && to_group(frame))) {
        drop(t, &t->stats.failed);
        return;
    }
    if (heard)
        frame[1] |= WIFI_RETRY;
    if (t->window < WINDOW_MAX)
        t->window = t->window * 2 + 1;
}

/* Result field of the last attempt. */
static void finish(wifi_tx_t *t, unsigned result, unsigned code)
{
    enum { SENT = 0, NO_CTS = 2, ERROR = 4, NO_ACK = 5, BAD_KEY = 0xc0 };
    if (result == SENT) {
        t->flying = false;
        drop(t, &t->stats.sent);
    } else if (result == NO_ACK || result == NO_CTS) {
        t->stats.no_ack++;
        again(t, true);
    } else {
        t->stats.errors++;
        if (result == ERROR && code != BAD_KEY) {
            again(t, true);
        } else {
            t->flying = false;
            drop(t, &t->stats.failed);
        }
    }
}

/* See whether the attempt in the hardware is over. The done bit comes
 * first: a frame that finished is finished, however late we look. */
static void collect(wifi_tx_t *t)
{
    wifi_mac_t *m = t->mac;
    wr(m, INT_CLEAR, INT_TX);
    uint32_t done = rd(m, DONE) & 0xf;
    if (done) {
        uint32_t result = rd(m, RESULT);
        change(m, DONE_CLEAR, 0, done);
        if (!t->flying || !(done & QUEUE)) {
            t->stats.stray++;
        } else {
            wr(m, START, 0);
            finish(t, result >> 12 & 15, result & 0xff);
        }
    }
    if (!t->flying)
        return;
    uint32_t stopped = rd(m, STOPPED);
    if (stopped >> COLLISION & QUEUE) {
        change(m, START, QUEUE_VALID | QUEUE_ENABLE, 0);
        clear_stopped(m, COLLISION);
        t->stats.collisions++;
        again(t, false);
        return;
    }
    bool timeout = stopped >> TIMEOUT & QUEUE;
    if (!timeout && now(t) - t->started < WIFI_TX_DEADLINE)
        return;
    if (t->late) {
        /* It had left, and the report never came. */
        if (now(t) - t->started >= WIFI_TX_DEADLINE)
            give_up(t);
        else
            clear_stopped(m, TIMEOUT);
        return;
    }
    t->stats.timeouts++;
    bool back = take_back(t);
    if (timeout)
        clear_stopped(m, TIMEOUT);
    if (back) {
        again(t, false);
    } else {
        t->late = true;
        t->started = now(t);
    }
}

static void tune(wifi_tx_t *t, unsigned channel)
{
    if (channel == t->mac->channel)
        return;
    respond(t, false);
    wifi_mac_channel(t->mac, channel);
}

/* Start the next frame if the hardware is free and the limits allow it. */
static void kick(wifi_tx_t *t)
{
    if (t->flying)
        return;
    if (t->armed && run_over(t))
        close_run(t);
    while (t->used) {
        wifi_tx_slot_t *s = &t->slot[t->head];
        if (now(t) - s->queued >= WIFI_TX_LIFETIME) {
            drop(t, &t->stats.expired);
            continue;
        }
        unsigned rate = pick_rate(t, s, buffer(t, t->head));
        if (too_fast(t, rate, s->size + FCS))
            return;
        tune(t, s->channel);
        respond(t, s->respond);
        if (!power_ok(t, s->channel, rate)) {
            drop(t, &t->stats.refused);
            continue;
        }
        launch(t, rate);
        return;
    }
    if (t->channel)
        tune(t, t->channel);
    respond(t, t->respond);
}

static void serve(wifi_tx_t *t)
{
    if (t->armed)
        collect(t);
    kick(t);
}

bool wifi_tx_start(wifi_tx_t *t, wifi_mac_t *mac, const wifi_tx_config_t *config,
                   wifi_mac_desc_t *desc, uint8_t *buffers, unsigned slots)
{
    if (!t || !mac || !config || !desc || !buffers || !slots || slots > WIFI_TX_SLOTS_MAX ||
        ((uintptr_t)buffers & 3) || !config->delay_us || !mac->config.milliseconds ||
        !config->tries || config->tries > WIFI_TX_TRIES || !usable(config->basic) ||
        !usable(config->data) || config->power_cap > WIFI_TX_POWER_CEILING)
        return false;
    /* The MAC keeps 20 address bits and takes the rest from one window. */
    if (address(mac, desc) >> 20 != 0x3fc || address(mac, desc + slots) >> 20 != 0x3fc ||
        address(mac, buffers) >> 20 != 0x3fc ||
        address(mac, buffers + WIFI_TX_BUFFERS(slots)) >> 20 != 0x3fc)
        return false;
    *t = (wifi_tx_t){.mac = mac, .config = *config, .desc = desc, .buffers = buffers,
                     .slots = slots, .channel = mac->channel, .window = WINDOW_MIN};
#if WIFI_TX_PRODUCT
    t->span_began = now(t);
#endif
    return true;
}

bool wifi_tx_arm(wifi_tx_t *t, const wifi_tx_run_t *run)
{
    if (t->armed || t->broken || !t->config.power || !run->frames || !run->per_second ||
        !run->milliseconds || run->frames > WIFI_TX_PER_RUN ||
        run->per_second > WIFI_TX_PER_SECOND || run->milliseconds > WIFI_TX_RUN_MS)
        return false;
    t->run = *run;
    t->opened = now(t);
    t->used_frames = 0;
    t->window = WINDOW_MIN;
    t->armed = true;
    kick(t);
    return true;
}

bool wifi_tx_renew(wifi_tx_t *t)
{
    if (!t->armed || run_over(t))
        return false;
    t->opened = now(t);
    t->used_frames = 0;
    return true;
}

void wifi_tx_disarm(wifi_tx_t *t)
{
    if (!t->armed)
        return;
    collect(t);
    if (t->flying && take_back(t)) {
        empty_queue(t);
        t->flying = false;
    }
    /* On the air. The longest frame takes 13 ms at 1 Mbps. */
    for (unsigned i = 0; t->flying && i < 1000; i++) {
        t->config.delay_us(t->mac->config.context, 20);
        if (rd(t->mac, DONE) & QUEUE)
            collect(t);
    }
    if (t->flying)
        give_up(t);
    else
        close_run(t);
}

unsigned wifi_tx_poll(wifi_tx_t *t, unsigned budget)
{
    /* Receiving comes first, as the ring has the tighter deadline. An
     * answer sent from the receive hook that finds every buffer in use
     * collects a finished frame itself, in send(). */
    unsigned done = wifi_mac_poll(t->mac, budget);
    serve(t);
    return done;
}

static bool send(void *context, const uint8_t *frame, unsigned size, bool encrypt)
{
    wifi_tx_t *t = context;
    /* No hardware keys. Only management and data frames of our own. */
    if (!t->armed || encrypt || !t->have_own || size < WIFI_HEADER || size > WIFI_FRAME_MAX ||
        (frame[0] & 0x07) || memcmp(frame + 10, t->own, 6) || !t->channel || run_over(t))
        return false;
    if (t->used == t->slots) {
        serve(t);
        if (!t->armed || t->used == t->slots) {
            t->stats.busy++;
            return false;
        }
    }
    unsigned i = (t->head + t->used) % t->slots;
    wifi_tx_slot_t *s = &t->slot[i];
    *s = (wifi_tx_slot_t){.queued = now(t), .size = size, .channel = t->channel,
                          .respond = t->respond};
    uint8_t *b = buffer(t, i);
    memcpy(b, frame, size);
    memset(b + size, 0, FCS);
    if (!power_ok(t, s->channel, pick_rate(t, s, b)))
        return false;
    t->used++;
    kick(t);
    return true;
}

/* Frames already queued leave on the channel they were meant for. */
static void set_channel(void *context, unsigned channel)
{
    wifi_tx_t *t = context;
    if (channel < 1 || channel > 13)
        return;
    t->channel = channel;
    kick(t);
}

/* The sniffer mode of the receive driver stays on and its software
 * filter picks the BSS. With a BSSID, and only in a run, the hardware
 * acknowledges frames sent to us. */
static void set_filter(void *context, const uint8_t mac[6], const uint8_t *bssid)
{
    wifi_tx_t *t = context;
    wifi_mac_filter(t->mac, bssid);
    static const uint8_t none[6];
    bool valid = mac && !(mac[0] & 1) && memcmp(mac, none, 6);
    if (t->responding && (!valid || memcmp(mac, t->own, 6)))
        respond(t, false);
    t->have_own = valid;
    if (valid)
        memcpy(t->own, mac, 6);
    t->respond = valid && bssid;
    kick(t);
}

static uint32_t milliseconds(void *context)
{
    return now(context);
}

static bool random_octets(void *context, uint8_t *out, unsigned size)
{
    wifi_mac_t *m = ((wifi_tx_t *)context)->mac;
    return m->config.random && m->config.random(m->config.context, out, size);
}

void wifi_tx_driver(wifi_tx_t *t, wifi_driver_t *d)
{
    *d = (wifi_driver_t){
        .context = t,
        .send = send,
        .set_channel = set_channel,
        .set_filter = set_filter,
        .install_key = NULL,
        .milliseconds = milliseconds,
        .random = random_octets,
    };
}
#endif
