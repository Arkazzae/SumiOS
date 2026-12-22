#include "ble_core.h"
#include <assert.h>
#include <string.h>

void core_whiten(uint8_t channel, uint8_t *data, unsigned size)
{
    /* x^7 + x^4 + 1. Position 0 is one, positions 1 to 6 the channel index,
     * most significant bit first. */
    uint8_t p[7] = {1};
    for (unsigned i = 0; i < 6; ++i)
        p[1 + i] = channel >> (5 - i) & 1;
    for (unsigned i = 0; i < size * 8; ++i) {
        uint8_t out = p[6];
        data[i / 8] ^= (uint8_t)(out << (i % 8));
        memmove(p + 1, p, 6);
        p[0] = out;
        p[4] ^= out;
    }
}

void core_crc(uint32_t init, const uint8_t *data, unsigned size, uint8_t crc[3])
{
    /* x^24 + x^10 + x^9 + x^6 + x^4 + x^3 + x + 1, sent from position 23. */
    uint32_t s = init & 0xFFFFFF;
    for (unsigned i = 0; i < size * 8; ++i) {
        uint32_t bit = (s >> 23 ^ data[i / 8] >> (i % 8)) & 1;
        s = (s << 1 & 0xFFFFFF) ^ (bit ? 0x00065B : 0);
    }
    memset(crc, 0, 3);
    for (unsigned i = 0; i < 24; ++i)
        crc[i / 8] |= (uint8_t)((s >> (23 - i) & 1) << (i % 8));
}

void core_frame(core_packet_t *out, uint32_t access, uint32_t crc_init, uint8_t channel,
                const uint8_t *pdu, unsigned size)
{
    for (unsigned i = 0; i < 4; ++i)
        out->bytes[i] = (uint8_t)(access >> (8 * i));
    memcpy(out->bytes + 4, pdu, size);
    core_crc(crc_init, pdu, size, out->bytes + 4 + size);
    core_whiten(channel, out->bytes + 4, size + 3);
    out->channel = channel;
    out->size = (uint16_t)(4 + size + 3);
}

#if !S3_BLE_TX
static uint32_t air_time(unsigned size) /* With the preamble octet. */
{
    return (size + 1) * 8;
}

static uint32_t now(void *c)
{
    return ((core_t *)c)->clock;
}

static void start(void *c, const ble_radio_event_t *event)
{
    core_t *core = c;
    assert(!core->event && "one event at a time");
    core->event = event;
    core->running = false;
}

static bool cancel(void *c, bool wait)
{
    core_t *core = c;
    if (!core->event || (core->running && !wait))
        return false;
    core->event = NULL;
    core->running = false;
    core->cancelled++;
    return true;
}

static void lock(void *c)
{
    core_t *core = c;
    assert(!core->locked && "never nested");
    core->locked = 1;
}

static void unlock(void *c)
{
    core_t *core = c;
    assert(core->locked);
    core->locked = 0;
}

static void notify(void *c)
{
    ((core_t *)c)->notified++;
}

void core_goto(core_t *core, uint32_t time)
{
    if ((int32_t)(time - core->clock) > 0)
        core->clock = time;
}

void core_init(core_t *core, ble_ll_t *ll, ble_radio_t *radio, uint16_t ppm, uint16_t lead)
{
    memset(core, 0, sizeof *core);
    core->ll = ll;
    *radio = (ble_radio_t){.context = core, .ppm = ppm, .lead = lead, .now = now, .start = start,
                           .cancel = cancel, .lock = lock, .unlock = unlock, .notify = notify};
}

bool core_begin(core_t *core, core_packet_t *out)
{
    const ble_radio_event_t *e = core->event;
    assert(e && !core->running);
    core->clock = e->start;
    core->running = true;
    core->over = false;
    core->bad = 0;
    memset(&core->result, 0, sizeof core->result);
    if (e->kind != BLE_RADIO_ADVERTISE)
        return false;
    core_frame(out, e->access, e->crc_init, e->channel, e->tx[0], 2u + e->tx[0][1]);
    out->time = e->start;
    core->earliest = e->start + air_time(out->size) + 150;
    return true;
}

static bool advertising(core_t *core, const core_packet_t *in, const uint8_t *pdu, unsigned size,
                        core_packet_t *out)
{
    const ble_radio_event_t *e = core->event;
    core->over = true;
    if ((pdu[0] & 0x0F) == 3) {
        if (size != 14 || memcmp(pdu + 8, e->tx[0] + 2, 6) || !(pdu[0] & 0x80))
            return false;
        core_frame(out, e->access, e->crc_init, e->channel, e->tx[1], 2u + e->tx[1][1]);
        out->time = in->time + air_time(in->size) + 150;
        return true;
    }
    if (size > BLE_RADIO_SLOT)
        return false;
    memcpy(e->rx[0], pdu, size);
    core->result.received = 1;
    core->result.time = in->time + air_time(in->size);
    return false;
}

/* 4.5.9: acknowledgement, new or repeated, room, then the cipher. */
static void accept(core_t *core, uint8_t *pdu)
{
    const ble_radio_event_t *e = core->event;
    ble_radio_link_t *l = e->link;
    ble_radio_result_t *r = &core->result;
    unsigned size = pdu[1];
    if ((pdu[0] >> 2 & 1) != l->sn) {
        l->sn ^= 1;
        r->confirmed = true;
        if (l->last == 2) {
            if (l->encrypt)
                l->sent++;
            r->acked++;
        }
        l->last = 0;
    }
    if ((pdu[0] >> 3 & 1) != l->nesn)
        return; /* Sent again: our acknowledgement was lost. */
    if (size) {
        if (r->received == e->rx_count)
            return;
        if (l->decrypt) {
            if (size < 5 || !ble_ccm_open(l->key, l->iv, l->received, true, pdu[0], pdu + 2,
                                          size - 4, pdu + 2 + size - 4)) {
                r->mic_failed = true;
                return;
            }
            l->received++;
            size -= 4;
        }
        uint8_t *slot = e->rx[r->received++];
        slot[0] = pdu[0];
        slot[1] = (uint8_t)size;
        memcpy(slot + 2, pdu + 2, size < BLE_RADIO_SLOT - 2 ? size : BLE_RADIO_SLOT - 2);
    }
    l->nesn ^= 1;
}

bool core_receive(core_t *core, const core_packet_t *in, core_packet_t *out)
{
    const ble_radio_event_t *e = core->event;
    if (!e || !core->running || core->over || in->channel != e->channel || in->size < 9)
        return false;
    uint8_t pdu[CORE_PACKET], crc[3];
    unsigned size = in->size - 7u;
    for (unsigned i = 0; i < 4; ++i)
        if (in->bytes[i] != (uint8_t)(e->access >> (8 * i)))
            return false;
    bool first = !core->result.synced;
    if (e->kind == BLE_RADIO_ADVERTISE || !first) {
        int32_t off = (int32_t)(in->time - core->earliest);
        if (off < -4 || off > 4)
            return false;
    } else if (in->time - e->start > e->window) {
        return false;
    }
    core->clock = in->time + air_time(in->size);
    memcpy(pdu, in->bytes + 4, size + 3);
    core_whiten(e->channel, pdu, size + 3);
    core_crc(e->crc_init, pdu, size, crc);
    bool good = !memcmp(crc, pdu + size, 3) && pdu[1] + 2u == size;
    if (e->kind == BLE_RADIO_ADVERTISE)
        return good && advertising(core, in, pdu, size, out);
    ble_radio_result_t *r = &core->result;
    if (first) {
        r->synced = true;
        r->time = in->time;
    }
    if (good) {
        core->bad = 0;
        r->valid = true;
        accept(core, pdu);
        if (r->mic_failed) {
            core->over = true;
            return false;
        }
    } else if (++core->bad == 2) {
        core->over = true; /* 4.5.6 */
        return false;
    }
    uint8_t answer[2 + 255] = {1, 0};
    ble_radio_link_t *l = e->link;
    bool more = r->acked < e->tx_count;
    if (!more)
        l->last = 1;
    if (l->last != 1) {
        const uint8_t *p = e->tx[r->acked];
        memcpy(answer, p, 2u + p[1]);
        l->last = 2;
        more = r->acked + 1 < e->tx_count;
        if (l->encrypt && p[1]) {
            ble_ccm_seal(l->key, l->iv, l->sent, false, answer[0], answer + 2, p[1],
                         answer + 2 + p[1]);
            answer[1] = (uint8_t)(p[1] + 4);
        }
    }
    answer[0] |= (uint8_t)(l->nesn << 2 | l->sn << 3 | more << 4);
    core_frame(out, e->access, e->crc_init, e->channel, answer, 2u + answer[1]);
    out->time = in->time + air_time(in->size) + 150;
    core->clock = out->time + air_time(out->size);
    core->earliest = core->clock + 150;
    if (core->earliest - r->time > e->limit)
        core->over = true;
    if (good && !more && !(pdu[0] & 0x10))
        core->over = true;
    return true;
}

void core_end(core_t *core)
{
    assert(core->event && core->running);
    core->event = NULL;
    core->running = false;
    ble_ll_done(core->ll, &core->result);
}

void core_miss(core_t *core)
{
    assert(core->event && !core->running);
    core->event = NULL;
    memset(&core->result, 0, sizeof core->result);
    core->result.missed = true;
    ble_ll_done(core->ll, &core->result);
}
#endif
