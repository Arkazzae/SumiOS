/* The link layer, Core Vol 6 Part B: advertising (4.4), the peripheral
 * side of a connection (4.5) and the control procedures a peripheral
 * answers (5). Section numbers below refer to it. */
#include "ll.h"
#include "crypto.h"
#include <string.h>

enum { IDLE, ADVERTISING, CONNECTED, CLOSED };

/* Encryption states (5.1.3). Above ON a procedure is running. */
enum {
    OFF,
    ON,
    REQUESTED, /* LL_ENC_REQ received; the task draws our random half. */
    WAIT_KEY,  /* LL_ENC_RSP queued; the host looks for the key. */
    KEYED,     /* Session key ready; the interrupt switches to it. */
    REFUSED,   /* No key. */
    STARTING,  /* LL_START_ENC_REQ queued. */
    PAUSING,   /* LL_PAUSE_ENC_RSP queued. */
    PAUSED,    /* Waiting for LL_ENC_REQ with a new key. */
};

/* Control PDUs (2.4.2). */
enum {
    LL_CONNECTION_UPDATE_IND = 0x00,
    LL_CHANNEL_MAP_IND = 0x01,
    LL_TERMINATE_IND = 0x02,
    LL_ENC_REQ = 0x03,
    LL_ENC_RSP = 0x04,
    LL_START_ENC_REQ = 0x05,
    LL_START_ENC_RSP = 0x06,
    LL_UNKNOWN_RSP = 0x07,
    LL_FEATURE_REQ = 0x08,
    LL_FEATURE_RSP = 0x09,
    LL_PAUSE_ENC_REQ = 0x0A,
    LL_PAUSE_ENC_RSP = 0x0B,
    LL_VERSION_IND = 0x0C,
    LL_REJECT_IND = 0x0D,
    LL_REJECT_EXT_IND = 0x11,
    LL_PING_REQ = 0x12,
    LL_PING_RSP = 0x13,
    LL_LENGTH_REQ = 0x14,
    LL_LENGTH_RSP = 0x15,
    LL_PHY_REQ = 0x16,
    LL_PHY_RSP = 0x17,
    LL_PHY_UPDATE_IND = 0x18,
};

/* Error codes (Vol 1 Part F). */
enum {
    KEY_MISSING = 0x06,
    TIMED_OUT = 0x08,
    LOCAL_HOST = 0x16,
    INVALID_PARAMETERS = 0x1E,
    UNSPECIFIED = 0x1F,
    NO_RESPONSE = 0x22,
    NOT_ALLOWED = 0x24,
    INSTANT_PASSED = 0x28,
    COLLISION = 0x2A,
    MIC_FAILURE = 0x3D,
    NOT_ESTABLISHED = 0x3E,
};

enum {
    ADV_IND = 0x0, SCAN_RSP = 0x4, CONNECT_IND = 0x5, /* 2.3 */
    CH_SEL = 0x20, TX_ADD = 0x40, RX_ADD = 0x80,
    LLID_CONTINUE = 1, LLID_START = 2, LLID_CONTROL = 3, /* 2.4 */
    UNIT_US = 1250,        /* Connection intervals and offsets. */
    T_IFS = 150,
    CHANNEL_US = 1500,     /* From one advertising channel to the next: ADV_IND,
                            * SCAN_REQ and SCAN_RSP take at most 1228 us. */
    DELAY_US = 10000,      /* advDelay, 4.4.2.2. */
    PROCEDURE_US = 40000000, /* 5.2 */
    ATTEMPTS = 6,          /* 4.5.2 */
    NOTHING = 0, NEW_MAP, NEW_PARAMETERS, /* pending */
    CHANGED = 1, REFRESHED, /* notice */
};
#define ADVERTISING_ACCESS 0x8E89BED6u /* 2.1.2 */
#define ADVERTISING_CRC 0x555555u      /* 3.1.1 */

static void put16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t now(const ble_ll_t *ll)
{
    return ll->radio->now(ll->radio->context);
}

static void lock(const ble_ll_t *ll)
{
    ll->radio->lock(ll->radio->context);
}

static void unlock(const ble_ll_t *ll)
{
    ll->radio->unlock(ll->radio->context);
}

/* The link is over. The host hears of it from ble_ll_poll(). */
static void lose(ble_ll_t *ll, uint8_t reason)
{
    if (ll->state != CONNECTED)
        return;
    ll->state = CLOSED;
    ll->reason = reason;
}

/* Sending. */

static uint8_t *buffer(ble_ll_t *ll, unsigned id)
{
    return id < BLE_LL_DATA ? ll->air.data[id] : ll->air.control[id - BLE_LL_DATA];
}

static unsigned control_room(const ble_ll_t *ll)
{
    unsigned n = 0;
    for (unsigned id = BLE_LL_DATA; id < BLE_RADIO_TX; ++id)
        n += !(ll->busy >> id & 1);
    return n;
}

static void insert(ble_ll_t *ll, unsigned at, unsigned id)
{
    memmove(ll->order + at + 1, ll->order + at, ll->queued - at);
    ll->order[at] = (uint8_t)id;
    ll->queued++;
    ll->busy |= (uint16_t)(1u << id);
}

/* The caller has checked for room. */
static void send(ble_ll_t *ll, const uint8_t *pdu, unsigned size)
{
    unsigned id = BLE_LL_DATA, at = ll->fixed;
    while (ll->busy >> id & 1)
        ++id;
    uint8_t *p = buffer(ll, id);
    p[0] = LLID_CONTROL;
    p[1] = (uint8_t)size;
    memcpy(p + 2, pdu, size);
    while (at < ll->queued && ll->order[at] >= BLE_LL_DATA)
        ++at;
    insert(ll, at, id);
    ll->procedure_at = now(ll);
}

static void send_opcode(ble_ll_t *ll, uint8_t opcode)
{
    send(ll, &opcode, 1);
}

static void send_code(ble_ll_t *ll, uint8_t opcode, uint8_t code)
{
    uint8_t pdu[2] = {opcode, code};
    send(ll, pdu, sizeof pdu);
}

/* One control buffer is never used for anything else. */
static void terminate(ble_ll_t *ll, uint8_t reason)
{
    if (ll->closing)
        return;
    ll->closing = true;
    ll->closing_at = now(ll);
    send_code(ll, LL_TERMINATE_IND, reason);
}

static void acknowledged(ble_ll_t *ll, unsigned count)
{
    while (count--) {
        unsigned id = ll->order[0];
        if (id < BLE_LL_DATA)
            ll->completed++;
        else if (buffer(ll, id)[2] == LL_TERMINATE_IND)
            lose(ll, LOCAL_HOST);
        ll->busy &= (uint16_t)~(1u << id);
        memmove(ll->order, ll->order + 1, --ll->queued);
    }
}

/* Connection timing. */

/* 4.2.4: both clocks may drift, and any event may be 16 us off. */
static uint32_t widening(const ble_ll_t *ll, uint32_t elapsed)
{
    return ((elapsed + 999) / 1000 * ll->ppm + 999) / 1000 + 16;
}

static bool parameters_fit(uint8_t window, uint16_t offset, uint16_t interval, uint16_t latency,
                           uint16_t timeout)
{
    /* 4.5.1 to 4.5.3. The timeout is longer than twice the longest silence. */
    return interval >= 6 && interval <= 3200 && latency <= 499 && timeout >= 10 &&
           timeout <= 3200 && 4u * timeout > (1u + latency) * interval && window >= 1 &&
           window <= 8 && window < interval && offset <= interval;
}

static void apply_parameters(ble_ll_t *ll)
{
    ll->update_notice |= ll->interval != ll->next.update.interval ||
                         ll->latency != ll->next.update.latency ||
                         ll->timeout != ll->next.update.timeout;
    ll->interval = ll->next.update.interval;
    ll->interval_us = ll->interval * (uint32_t)UNIT_US;
    ll->latency = ll->next.update.latency;
    ll->timeout = ll->next.update.timeout;
}

/* Moves to a later event, or back over events that latency skipped. */
static void step(ble_ll_t *ll, unsigned events)
{
    ll->counter = (uint16_t)(ll->counter + events);
    ll->anchor += events * ll->interval_us;
    ll->unmapped = (uint8_t)((ll->unmapped + ll->hop * events) % 37);
}

static void step_back(ble_ll_t *ll, unsigned events)
{
    ll->counter = (uint16_t)(ll->counter - events);
    ll->anchor -= events * ll->interval_us;
    ll->unmapped = (uint8_t)((ll->unmapped + (37u - ll->hop) * events) % 37);
}

static bool may_sleep(const ble_ll_t *ll)
{
    /* 4.5.1 and 4.5.5, and nothing to send, to wait for or to hand over. */
    return ll->confirmed && ll->heard && !ll->queued && !ll->pending && !ll->closing && !ll->phy &&
           ll->encryption <= ON && ll->taken == ll->filled;
}

/* The switch to a session key, or its refusal. No event is programmed. */
static void change_encryption(ble_ll_t *ll)
{
    if (ll->closing || control_room(ll) < 2)
        return;
    if (ll->encryption == KEYED) {
        memcpy(ll->link.key, ll->diversifier, 16);
        memcpy(ll->link.iv, ll->vector, 8);
        ll->link.sent = ll->link.received = 0;
        ll->link.decrypt = true;
        send_opcode(ll, LL_START_ENC_REQ);
        ll->encryption = STARTING;
    } else if (ll->encryption == REFUSED) {
        if (ll->refresh) {
            terminate(ll, ll->refused);
        } else {
            send_code(ll, LL_REJECT_IND, ll->refused);
            ll->encryption = OFF;
            ll->hold = false;
        }
    }
}

static void schedule(ble_ll_t *ll, bool sleep)
{
    const ble_radio_t *radio = ll->radio;
    ble_radio_event_t *e = &ll->event;
    change_encryption(ll);
    unsigned events = 1;
    ll->ahead = 0;
    if (sleep && ll->latency && may_sleep(ll))
        ll->ahead = ll->latency;
    events += ll->ahead;
    uint32_t wide;
    for (;;) {
        /* Never pass over an instant: the timing changes there. */
        if (ll->pending) {
            uint16_t left = (uint16_t)(ll->instant - ll->counter);
            if (events > left)
                events = left;
        }
        step(ll, events);
        if (ll->pending && ll->counter == ll->instant) {
            if (ll->pending == NEW_MAP) {
                memcpy(ll->map, ll->next.map, 5);
            } else {
                /* 5.1.1: a transmit window after the old anchor. */
                ll->anchor += ll->next.update.offset * (uint32_t)UNIT_US;
                ll->transmit_window = ll->next.update.window * (uint32_t)UNIT_US;
                ll->heard_at = ll->anchor;
                apply_parameters(ll);
            }
            ll->pending = NOTHING;
        }
        wide = widening(ll, ll->anchor + ll->transmit_window - ll->synced_at);
        e->start = ll->anchor - wide;
        if (!ll->established && ll->counter >= ATTEMPTS) {
            lose(ll, NOT_ESTABLISHED);
            return;
        }
        /* 4.5.2 allows this as soon as no event is left before the timeout. */
        if (ll->established && ((int32_t)(e->start - ll->heard_at) >= ll->timeout * 10000 ||
                                wide >= ll->interval_us / 2 - T_IFS)) {
            lose(ll, TIMED_OUT);
            return;
        }
        int32_t late = (int32_t)(now(ll) + radio->lead - e->start);
        if (late <= 0)
            break;
        events = (uint32_t)late / ll->interval_us + 1;
        ll->ahead = 0;
    }
    e->kind = BLE_RADIO_CONNECTION;
    e->channel = ll->second ? ble_channel_2(e->access, ll->counter, ll->map)
                            : ble_channel_1(ll->unmapped, ll->map);
    e->window = ll->transmit_window + 2 * wide;
    e->limit = ll->interval_us - T_IFS - radio->lead - widening(ll, ll->interval_us);
    e->link = &ll->link;
    e->tx_count = 0;
    while (e->tx_count < ll->queued) {
        unsigned id = ll->order[e->tx_count];
        if (ll->hold && id < BLE_LL_DATA && e->tx_count >= ll->sent)
            break;
        e->tx[e->tx_count++] = buffer(ll, id);
    }
    ll->fixed = e->tx_count;
    e->rx_count = 0;
    for (uint8_t i = ll->filled; (uint8_t)(i - ll->taken) < BLE_RADIO_RX; ++i)
        e->rx[e->rx_count++] = ll->air.rx[i % BLE_RADIO_RX];
    radio->start(radio->context, e);
}

/* Something new to send: put it into the programmed event, or into the
 * next one if latency was about to skip events. A key press then waits for
 * one connection interval at most. */
static void hurry(ble_ll_t *ll)
{
    const ble_radio_t *radio = ll->radio;
    if (ll->state != CONNECTED ||
        (!ll->ahead && (int32_t)(ll->event.start - now(ll) - radio->lead) <= 0) ||
        !radio->cancel(radio->context, false))
        return;
    step_back(ll, ll->ahead + 1u);
    ll->fixed = ll->sent;
    schedule(ll, false);
    if (ll->state == CLOSED)
        radio->notify(radio->context); /* It was too late for the link. */
}

/* Received control PDUs. */

static void instant(ble_ll_t *ll, uint8_t change, uint16_t at)
{
    /* 5.5.1, modulo 65536. */
    uint16_t left = (uint16_t)(at - ll->counter);
    if (left >= 32767) {
        lose(ll, INSTANT_PASSED);
    } else if (left) {
        ll->pending = change;
        ll->instant = at;
    } else if (change == NEW_MAP) {
        memcpy(ll->map, ll->next.map, 5);
    } else {
        /* Received at the instant: this packet is the new anchor. */
        apply_parameters(ll);
    }
}

static bool map_fits(uint8_t out[5], const uint8_t in[5])
{
    uint8_t map[5];
    memcpy(map, in, 5);
    map[4] &= 0x1F;
    if (ble_channel_count(map) < 2)
        return false;
    memcpy(out, map, 5);
    return true;
}

static void control(ble_ll_t *ll, const uint8_t *p, unsigned size)
{
    static const uint8_t FEATURES[8] = {0x31, 0x40}; /* 4.6: encryption, ping, data
                                                      * length; channel selection 2. */
    uint8_t opcode = p[0], pdu[14];
    if (opcode == LL_TERMINATE_IND && size >= 2) {
        lose(ll, p[1]);
        return;
    }
    if (ll->closing || opcode == LL_UNKNOWN_RSP)
        return;
    if (ll->encryption > ON &&
        !(ll->encryption == STARTING && opcode == LL_START_ENC_RSP) &&
        !(ll->encryption == PAUSING && opcode == LL_PAUSE_ENC_RSP) &&
        !(ll->encryption == PAUSED && opcode == LL_ENC_REQ && size >= 23)) {
        lose(ll, MIC_FAILURE); /* 5.1.3: anything unexpected ends the link. */
        return;
    }
    pdu[0] = (uint8_t)(opcode + 1); /* The response, where there is one. */
    switch (opcode) {
    case LL_CONNECTION_UPDATE_IND:
        if (size < 12 || !parameters_fit(p[1], get16(p + 2), get16(p + 4), get16(p + 6),
                                         get16(p + 8)))
            break;
        if (ll->pending) {
            lose(ll, COLLISION);
            return;
        }
        ll->next.update.window = p[1];
        ll->next.update.offset = get16(p + 2);
        ll->next.update.interval = get16(p + 4);
        ll->next.update.latency = get16(p + 6);
        ll->next.update.timeout = get16(p + 8);
        instant(ll, NEW_PARAMETERS, get16(p + 10));
        return;
    case LL_CHANNEL_MAP_IND:
        if (size < 8)
            break;
        if (ll->pending) {
            lose(ll, COLLISION);
            return;
        }
        if (!map_fits(ll->next.map, p + 1))
            break;
        instant(ll, NEW_MAP, get16(p + 6));
        return;
    case LL_ENC_REQ:
        if (size < 23)
            break;
        if (ll->encryption == ON) {
            send_code(ll, LL_REJECT_IND, NOT_ALLOWED);
            return;
        }
        ll->refresh = ll->encryption == PAUSED;
        ll->hold = true;
        ll->encryption = REQUESTED;
        ll->procedure_at = now(ll);
        memcpy(ll->rand, p + 1, 8);
        memcpy(ll->ediv, p + 9, 2);
        memcpy(ll->diversifier, p + 11, 8);
        memcpy(ll->vector, p + 19, 4);
        return;
    case LL_START_ENC_RSP:
        if (ll->encryption == STARTING) {
            ll->link.encrypt = true;
            ll->encryption = ON;
            ll->hold = false;
            ll->notice = ll->refresh ? REFRESHED : CHANGED;
            ll->notice_at = (uint8_t)(ll->parsed + 1);
            send_opcode(ll, LL_START_ENC_RSP);
        }
        return;
    case LL_PAUSE_ENC_REQ:
        if (ll->encryption != ON) {
            send_code(ll, LL_REJECT_IND, NOT_ALLOWED);
            return;
        }
        ll->hold = true;
        ll->encryption = PAUSING;
        ll->link.decrypt = false;
        send_opcode(ll, LL_PAUSE_ENC_RSP);
        return;
    case LL_PAUSE_ENC_RSP:
        if (ll->encryption == PAUSING) {
            ll->link.encrypt = false;
            ll->encryption = PAUSED;
        }
        return;
    case LL_FEATURE_REQ:
        if (size < 9)
            break;
        memcpy(pdu + 1, FEATURES, 8);
        pdu[1] &= p[1]; /* 5.1.4.1: octet 0 is what both have. */
        send(ll, pdu, 9);
        return;
    case LL_VERSION_IND:
        if (size < 6)
            break;
        if (!ll->version_sent) {
            /* 5.4, no company, no subversion. */
            static const uint8_t VERSION[6] = {LL_VERSION_IND, 0x0D, 0xFF, 0xFF, 0, 0};
            ll->version_sent = true;
            send(ll, VERSION, sizeof VERSION);
        }
        return;
    case LL_PING_REQ:
        send(ll, pdu, 1);
        return;
    case LL_LENGTH_REQ:
        if (size < 9)
            break;
        put16(pdu + 1, BLE_RADIO_OCTETS);
        put16(pdu + 3, (BLE_RADIO_OCTETS + 14) * 8);
        put16(pdu + 5, BLE_LL_OCTETS);
        put16(pdu + 7, (BLE_LL_OCTETS + 14) * 8);
        send(ll, pdu, 9);
        return;
    case LL_PHY_REQ:
        if (size < 3)
            break;
        pdu[1] = pdu[2] = 1; /* LE 1M both ways. */
        ll->phy = true;
        send(ll, pdu, 3);
        return;
    case LL_PHY_UPDATE_IND:
        /* 5.1.10: a PHY we do not have changes nothing. */
        ll->phy = false;
        return;
    case LL_REJECT_IND:
    case LL_REJECT_EXT_IND:
    case LL_FEATURE_RSP:
    case LL_PING_RSP:
    case LL_LENGTH_RSP:
        return; /* Answers to something we never asked. */
    default:
        break;
    }
    send_code(ll, LL_UNKNOWN_RSP, opcode);
}

/* Handles new PDUs in order. Stops while no control buffer is free for an
 * answer; then the receive buffers fill up and the peer has to wait. */
static void parse(ble_ll_t *ll)
{
    while (ll->state == CONNECTED && ll->parsed != ll->filled) {
        const uint8_t *p = ll->air.rx[ll->parsed % BLE_RADIO_RX];
        uint8_t kind = p[0] & 3, size = p[1];
        if (size > BLE_RADIO_OCTETS) {
            lose(ll, INVALID_PARAMETERS);
            return;
        }
        if (kind == LLID_CONTROL && size) {
            if (control_room(ll) < 2)
                return;
            control(ll, p + 2, size);
        } else if (kind != LLID_CONTROL && size && ll->encryption > ON) {
            lose(ll, MIC_FAILURE);
            return;
        }
        ll->parsed++;
    }
}

/* Advertising. */

static void advertise(ble_ll_t *ll, uint32_t at)
{
    const ble_radio_t *radio = ll->radio;
    ble_radio_event_t *e = &ll->event;
    uint32_t soonest = now(ll) + radio->lead;
    if ((int32_t)(soonest - at) > 0)
        at = soonest;
    e->kind = BLE_RADIO_ADVERTISE;
    e->channel = (uint8_t)(37 + ll->next_channel);
    e->start = at;
    e->window = e->limit = 0;
    e->access = ADVERTISING_ACCESS;
    e->crc_init = ADVERTISING_CRC;
    e->tx[0] = ll->air.advertising;
    e->tx[1] = ll->air.response;
    e->tx_count = 2;
    e->rx[0] = ll->air.rx[0];
    e->rx_count = 1;
    e->link = NULL;
    radio->start(radio->context, e);
}

/* The first advertising channel from this one on, 3 if none. */
static uint8_t channel_from(const ble_ll_t *ll, unsigned i)
{
    while (i < 3 && !(ll->channels >> i & 1))
        ++i;
    return (uint8_t)i;
}

static void advertise_next(ble_ll_t *ll)
{
    ll->next_channel = channel_from(ll, ll->next_channel + 1u);
    if (ll->next_channel < 3) {
        advertise(ll, ll->event.start + CHANNEL_US);
        return;
    }
    ll->jitter ^= ll->jitter << 13;
    ll->jitter ^= ll->jitter >> 17;
    ll->jitter ^= ll->jitter << 5;
    ll->event_at += ll->advertising_us + ll->jitter % (DELAY_US + 1);
    ll->next_channel = channel_from(ll, 0);
    advertise(ll, ll->event_at);
    ll->event_at = ll->event.start;
}

/* A CONNECT_IND (2.3.3.1) for us with parameters that can work. */
static bool connect(ble_ll_t *ll, const uint8_t *p, uint32_t end)
{
    static const uint16_t SCA_PPM[8] = {500, 250, 150, 100, 75, 50, 30, 20};
    if ((p[0] & 0x0F) != CONNECT_IND || p[1] != 34 || !(p[0] & RX_ADD) ||
        memcmp(p + 8, ll->address, 6))
        return false;
    const uint8_t *d = p + 14;
    uint32_t access = get16(d) | (uint32_t)get16(d + 2) << 16;
    uint32_t other = access ^ ADVERTISING_ACCESS;
    uint8_t window = d[7], hop = d[21] & 0x1F;
    uint16_t offset = get16(d + 8), interval = get16(d + 10), latency = get16(d + 12),
             timeout = get16(d + 14);
    /* The advertising access address, or one bit away from it, would mix
     * the link up with advertising (2.1.2). */
    if (!(other & (other - 1)) || hop < 5 || hop > 16 ||
        !parameters_fit(window, offset, interval, latency, timeout) || !map_fits(ll->map, d + 16))
        return false;
    ll->peer_type = p[0] & TX_ADD ? 1 : 0;
    memcpy(ll->peer, p + 2, 6);
    ll->event.access = access;
    ll->event.crc_init = get16(d + 4) | (uint32_t)d[6] << 16;
    ll->second = p[0] & CH_SEL; /* We always offer algorithm 2. */
    ll->hop = hop;
    ll->ppm = (uint16_t)(SCA_PPM[d[21] >> 5] + ll->radio->ppm);
    ll->interval = interval;
    ll->interval_us = interval * (uint32_t)UNIT_US;
    ll->latency = latency;
    ll->timeout = timeout;
    ll->transmit_window = window * (uint32_t)UNIT_US;
    ll->synced_at = ll->heard_at = end;
    /* One event before the first (4.5.3), so that schedule() steps onto it. */
    ll->anchor = end + UNIT_US + offset * (uint32_t)UNIT_US - ll->interval_us;
    ll->counter = 0xFFFF;
    ll->unmapped = 0;
    ll->established = ll->confirmed = ll->heard = false;
    ll->pending = NOTHING;
    memset(&ll->link, 0, sizeof ll->link);
    ll->queued = ll->fixed = ll->completed = 0;
    ll->sent = ll->hold = false;
    ll->busy = 0;
    ll->taken = ll->parsed = ll->filled = 0;
    ll->closing = ll->version_sent = ll->phy = ll->update_notice = ll->refresh = false;
    ll->encryption = OFF;
    ll->notice = 0;
    ll->announce = true;
    ll->state = CONNECTED;
    return true;
}

static bool work(const ble_ll_t *ll)
{
    return ll->state == CLOSED || ll->announce || ll->taken != ll->parsed || ll->notice ||
           ll->completed || ll->update_notice || ll->encryption == REQUESTED;
}

void ble_ll_done(ble_ll_t *ll, const ble_radio_result_t *r)
{
    if (ll->state == ADVERTISING) {
        if (r->received && connect(ll, ll->air.rx[0], r->time))
            schedule(ll, false);
        else
            advertise_next(ll);
    } else if (ll->state == CONNECTED) {
        unsigned offered = ll->fixed;
        unsigned acked = r->acked < offered ? r->acked : offered;
        unsigned received = r->received < ll->event.rx_count ? r->received : ll->event.rx_count;
        acknowledged(ll, acked);
        if (r->synced || r->valid || acked) {
            /* We answered at least once, so the first PDU left was sent. */
            ll->sent = acked < offered;
            ll->established = true;
        }
        if (r->synced) {
            ll->anchor = ll->synced_at = r->time;
            ll->transmit_window = 0;
        }
        ll->fixed = ll->sent;
        ll->heard = r->valid;
        if (r->valid)
            ll->heard_at = r->synced ? r->time : ll->anchor;
        ll->confirmed |= r->confirmed;
        ll->filled = (uint8_t)(ll->filled + received);
        parse(ll);
        if (r->mic_failed)
            lose(ll, MIC_FAILURE); /* No LL_TERMINATE_IND: the keys differ. */
        uint32_t t = now(ll);
        if (ll->closing && t - ll->closing_at >= ll->timeout * 10000u)
            lose(ll, LOCAL_HOST);
        if ((ll->encryption > ON || ll->phy) && t - ll->procedure_at >= PROCEDURE_US)
            lose(ll, NO_RESPONSE);
        if (ll->state == CONNECTED)
            schedule(ll, true);
    }
    if (work(ll))
        ll->radio->notify(ll->radio->context);
}

/* The host's task. */

static bool connected(const ble_ll_t *ll, uint16_t handle)
{
    return handle == BLE_LL_HANDLE && ll->state == CONNECTED;
}

static void report(ble_ll_t *ll, ble_event_t *e)
{
    e->handle = BLE_LL_HANDLE;
    ble_controller_event(ll->host, e);
}

/* Received data in order, with an encryption change at its place. */
static void deliver(ble_ll_t *ll)
{
    for (;;) {
        ble_event_t e = {.type = BLE_EVENT_ENCRYPTION};
        lock(ll);
        bool notice = ll->notice && ll->notice_at == ll->taken;
        bool data = ll->taken != ll->parsed;
        if (notice) {
            e.encryption.enabled = true;
            e.encryption.refresh = ll->notice == REFRESHED;
            e.encryption.key_size = 16;
            ll->notice = 0;
        }
        unlock(ll);
        if (notice) {
            report(ll, &e);
            continue;
        }
        if (!data)
            return;
        const uint8_t *p = ll->air.rx[ll->taken % BLE_RADIO_RX];
        uint8_t kind = p[0] & 3;
        if (p[1] && (kind == LLID_START || kind == LLID_CONTINUE))
            ble_controller_acl(ll->host, BLE_LL_HANDLE,
                               kind == LLID_START ? BLE_ACL_FIRST_FLUSHABLE : BLE_ACL_CONTINUE,
                               p + 2, p[1]);
        ll->taken++;
    }
}

/* LL_ENC_RSP with our half of the SKD and IV, then the host's turn. */
static void encryption_request(ble_ll_t *ll)
{
    if (ll->encryption != REQUESTED || ll->state != CONNECTED)
        return;
    uint8_t pdu[13] = {LL_ENC_RSP};
    bool drawn = ll->system->random(ll->system->context, pdu + 1, 12);
    ble_event_t e = {.type = BLE_EVENT_LTK_REQUEST};
    bool ask = false;
    lock(ll);
    if (ll->state == CONNECTED && !drawn) {
        ll->refused = UNSPECIFIED;
        ll->encryption = REFUSED;
    } else if (ll->state == CONNECTED && control_room(ll) >= 2) {
        memcpy(ll->diversifier + 8, pdu + 1, 8);
        memcpy(ll->vector + 4, pdu + 9, 4);
        send(ll, pdu, sizeof pdu);
        ll->encryption = WAIT_KEY;
        memcpy(e.ltk_request.rand, ll->rand, 8);
        e.ltk_request.ediv = get16(ll->ediv);
        ask = true;
        hurry(ll);
    }
    unlock(ll);
    if (ask)
        report(ll, &e);
}

void ble_ll_poll(ble_ll_t *ll)
{
    ble_event_t e = {0};
    lock(ll);
    bool announce = ll->announce;
    ll->announce = false;
    if (announce) {
        e.type = BLE_EVENT_CONNECTED;
        e.connected.role = 1;
        e.connected.peer_type = ll->peer_type;
        memcpy(e.connected.peer, ll->peer, 6);
        e.connected.interval = ll->interval;
        e.connected.latency = ll->latency;
        e.connected.timeout = ll->timeout;
    }
    unlock(ll);
    if (announce)
        report(ll, &e);

    /* A request handled by the interrupt after deliver() waits for the
     * next call, so data that came before it is delivered first. */
    bool requested = ll->encryption == REQUESTED;
    deliver(ll);
    if (requested)
        encryption_request(ll);

    memset(&e, 0, sizeof e);
    lock(ll);
    uint8_t completed = ll->completed;
    ll->completed = 0;
    bool update = ll->update_notice && ll->state == CONNECTED;
    ll->update_notice = false;
    uint16_t interval = ll->interval, latency = ll->latency, timeout = ll->timeout;
    bool closed = ll->state == CLOSED;
    unlock(ll);
    if (completed) {
        e.type = BLE_EVENT_COMPLETED;
        e.completed.count = completed;
        report(ll, &e);
    }
    if (update) {
        memset(&e, 0, sizeof e);
        e.type = BLE_EVENT_UPDATED;
        e.updated.interval = interval;
        e.updated.latency = latency;
        e.updated.timeout = timeout;
        report(ll, &e);
    }
    if (closed) {
        /* What arrived before the end, then the end. The interrupt is done
         * with a closed link. */
        deliver(ll);
        ll->state = IDLE;
        ble_wipe(&ll->link, sizeof ll->link);
        ble_wipe(ll->diversifier, sizeof ll->diversifier);
        memset(&e, 0, sizeof e);
        e.type = BLE_EVENT_DISCONNECTED;
        e.disconnected.reason = ll->reason;
        report(ll, &e);
    }
}

/* The commands of controller.h. */

static bool acl_send(void *context, uint16_t handle, uint8_t boundary, const uint8_t *data,
                     uint16_t size)
{
    ble_ll_t *ll = context;
    if (!size || size > BLE_LL_OCTETS || boundary > BLE_ACL_CONTINUE)
        return false;
    lock(ll);
    unsigned id = 0;
    while (id < BLE_LL_DATA && ll->busy >> id & 1)
        ++id;
    bool ok = connected(ll, handle) && id < BLE_LL_DATA;
    if (ok) {
        uint8_t *p = buffer(ll, id);
        p[0] = boundary == BLE_ACL_CONTINUE ? LLID_CONTINUE : LLID_START;
        p[1] = (uint8_t)size;
        memcpy(p + 2, data, size);
        insert(ll, ll->queued, id);
        if (!ll->hold)
            hurry(ll);
    }
    /* A link that has just closed takes the packet and drops it. */
    ok |= handle == BLE_LL_HANDLE && ll->state == CLOSED;
    unlock(ll);
    return ok;
}

static bool set_random_address(void *context, const uint8_t address[6])
{
    ble_ll_t *ll = context;
    if (ll->state == ADVERTISING)
        return false;
    memcpy(ll->address, address, 6);
    ll->addressed = true;
    return true;
}

static bool set_advertising_parameters(void *context, const ble_advertising_t *p)
{
    ble_ll_t *ll = context;
    if (ll->state != IDLE || p->type || p->filter || p->own_type != 1 || !(p->channel_map & 7) ||
        p->interval_min < 0x20 || p->interval_min > 0x4000 || p->interval_max < p->interval_min)
        return false;
    ll->channels = p->channel_map & 7;
    ll->advertising_us = p->interval_min * 625u;
    return true;
}

static bool set_data(ble_ll_t *ll, uint8_t *pdu, const uint8_t *data, uint8_t size)
{
    if (ll->state != IDLE || size > 31)
        return false;
    if (size)
        memcpy(pdu + 8, data, size);
    pdu[1] = (uint8_t)(6 + size);
    return true;
}

static bool set_advertising_data(void *context, const uint8_t *data, uint8_t size)
{
    ble_ll_t *ll = context;
    return set_data(ll, ll->air.advertising, data, size);
}

static bool set_scan_response(void *context, const uint8_t *data, uint8_t size)
{
    ble_ll_t *ll = context;
    return set_data(ll, ll->air.response, data, size);
}

static bool set_advertising_enable(void *context, bool enable)
{
    ble_ll_t *ll = context;
    if (!enable) {
        lock(ll);
        bool stop = ll->state == ADVERTISING;
        if (stop)
            ll->state = IDLE;
        unlock(ll);
        if (stop)
            ll->radio->cancel(ll->radio->context, true);
        return true;
    }
    if (!BLE_TRANSMIT || ll->state != IDLE || !ll->addressed || !ll->channels ||
        !ll->system->random(ll->system->context, (uint8_t *)&ll->jitter, 4))
        return false;
    ll->jitter |= 1; /* xorshift stays at zero. */
    ll->air.advertising[0] = ADV_IND | CH_SEL | TX_ADD;
    ll->air.response[0] = SCAN_RSP | TX_ADD;
    for (unsigned i = 0; i < 2; ++i) {
        uint8_t *pdu = i ? ll->air.response : ll->air.advertising;
        if (!pdu[1])
            pdu[1] = 6;
        memcpy(pdu + 2, ll->address, 6);
    }
    lock(ll);
    ll->state = ADVERTISING;
    ll->next_channel = channel_from(ll, 0);
    advertise(ll, now(ll));
    ll->event_at = ll->event.start;
    unlock(ll);
    return true;
}

static bool ltk_reply(void *context, uint16_t handle, const uint8_t *ltk)
{
    ble_ll_t *ll = context;
    if (!connected(ll, handle) || ll->encryption != WAIT_KEY)
        return false;
    uint8_t key[16];
    if (ltk)
        ble_e(ltk, ll->diversifier, key);
    lock(ll);
    if (ltk) {
        for (unsigned i = 0; i < 16; ++i)
            ll->diversifier[i] = key[15 - i];
        ll->encryption = KEYED;
    } else {
        ll->refused = KEY_MISSING;
        ll->encryption = REFUSED;
    }
    hurry(ll);
    unlock(ll);
    ble_wipe(key, sizeof key);
    return true;
}

static bool disconnect(void *context, uint16_t handle, uint8_t reason)
{
    ble_ll_t *ll = context;
    lock(ll);
    bool known = handle == BLE_LL_HANDLE && (ll->state == CONNECTED || ll->state == CLOSED);
    if (known && ll->state == CONNECTED) {
        terminate(ll, reason);
        hurry(ll);
    }
    unlock(ll);
    return known;
}

void ble_ll_init(ble_ll_t *ll, const ble_radio_t *radio, const ble_system_t *system,
                 ble_host_t *host, ble_controller_t *controller)
{
    memset(ll, 0, sizeof *ll);
    ll->radio = radio;
    ll->system = system;
    ll->host = host;
    *controller = (ble_controller_t){
        .context = ll,
        .acl_size = BLE_LL_OCTETS,
        .acl_count = BLE_LL_DATA,
        .acl_send = acl_send,
        .set_random_address = set_random_address,
        .set_advertising_parameters = set_advertising_parameters,
        .set_advertising_data = set_advertising_data,
        .set_scan_response = set_scan_response,
        .set_advertising_enable = set_advertising_enable,
        .ltk_reply = ltk_reply,
        .disconnect = disconnect,
    };
}
