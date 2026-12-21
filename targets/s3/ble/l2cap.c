/* L2CAP for LE (Core Vol 3 Part A): the fixed ATT, signaling and SMP
 * channels in basic mode. Received PDUs are reassembled from ACL
 * fragments; outgoing ones wait in one queue and are cut to the
 * controller's buffer size, never more packets than it has buffers. */
#include "private.h"
#include <string.h>

enum {
    COMMAND_REJECT = 0x01,
    DISCONNECT_REQ = 0x06,
    UPDATE_REQ = 0x12,
    UPDATE_RSP = 0x13,
    CREDIT_REQ = 0x14,
    CREDIT_RSP = 0x15,
    SIGNAL_MTU = 23, /* The LE signaling MTU we accept. */
    REJECT_NOT_UNDERSTOOD = 0, REJECT_MTU = 1, REJECT_CID = 2,
};

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

unsigned ble_l2cap_room(const ble_host_t *host)
{
    return BLE_QUEUE - host->queued;
}

bool ble_l2cap_send(ble_host_t *host, uint16_t cid, const uint8_t *data, uint16_t size)
{
    if (!host->link.up || 4u + size > ble_l2cap_room(host))
        return false;
    uint8_t *p = host->queue + host->queued;
    put16(p, size);
    put16(p + 2, cid);
    memcpy(p + 4, data, size);
    host->queued = (uint16_t)(host->queued + 4 + size);
    ble_l2cap_flush(host);
    return true;
}

void ble_l2cap_flush(ble_host_t *host)
{
    const ble_controller_t *c = host->controller;
    unsigned unit = c->acl_size < 27 ? 27 : c->acl_size;
    while (host->link.up && !host->link.closing && host->queued && host->in_flight < c->acl_count) {
        unsigned total = 4u + get16(host->queue);
        unsigned n = total - host->sent;
        if (n > unit)
            n = unit;
        uint8_t boundary = host->sent ? BLE_ACL_CONTINUE : BLE_ACL_FIRST;
        if (!c->acl_send(c->context, host->link.handle, boundary, host->queue + host->sent,
                         (uint16_t)n)) {
            /* A lost fragment corrupts the stream: give the link up. */
            ble_disconnect(host, 0x13);
            return;
        }
        host->in_flight++;
        host->sent = (uint16_t)(host->sent + n);
        if (host->sent == total) {
            memmove(host->queue, host->queue + total, host->queued - total);
            host->queued = (uint16_t)(host->queued - total);
            host->sent = 0;
        }
    }
}

void ble_l2cap_completed(ble_host_t *host, uint16_t count)
{
    host->in_flight = count >= host->in_flight ? 0 : (uint8_t)(host->in_flight - count);
    ble_l2cap_flush(host);
}

void ble_l2cap_reset(ble_host_t *host)
{
    host->queued = host->sent = 0;
    host->in_flight = 0;
    host->link.rx_have = host->link.rx_want = 0;
    host->link.rx_drop = false;
}

static void signal(ble_host_t *host, uint8_t code, uint8_t id, const uint8_t *data, uint16_t size)
{
    uint8_t pdu[SIGNAL_MTU];
    pdu[0] = code;
    pdu[1] = id;
    put16(pdu + 2, size);
    if (size)
        memcpy(pdu + 4, data, size);
    ble_l2cap_send(host, CID_SIGNAL, pdu, (uint16_t)(4 + size));
}

static void reject(ble_host_t *host, uint8_t id, uint16_t reason, const uint8_t *data, uint16_t size)
{
    uint8_t body[6];
    put16(body, reason);
    if (size)
        memcpy(body + 2, data, size);
    signal(host, COMMAND_REJECT, id, body, (uint16_t)(2 + size));
}

bool ble_l2cap_update(ble_host_t *host, const ble_parameters_t *p)
{
    uint8_t body[8];
    put16(body, p->interval_min);
    put16(body + 2, p->interval_max);
    put16(body + 4, p->latency);
    put16(body + 6, p->timeout);
    if (++host->link.signal_id == 0)
        host->link.signal_id = 1;
    signal(host, UPDATE_REQ, host->link.signal_id, body, sizeof body);
    return true;
}

/* Part A 4: one command per LE signaling PDU. */
static void signaling(ble_host_t *host, const uint8_t *p, uint16_t size)
{
    if (size < 4)
        return;
    uint8_t code = p[0], id = p[1];
    uint16_t length = get16(p + 2);
    if (size > SIGNAL_MTU) {
        uint8_t mtu[2] = {SIGNAL_MTU, 0};
        reject(host, id, REJECT_MTU, mtu, 2);
        return;
    }
    if (!id || length != size - 4u) {
        if (id)
            reject(host, id, REJECT_NOT_UNDERSTOOD, NULL, 0);
        return;
    }
    const uint8_t *data = p + 4;
    switch (code) {
    case COMMAND_REJECT:
    case UPDATE_RSP:
        /* Our update request was refused or taken; either way we stop asking. */
        return;
    case DISCONNECT_REQ:
        if (length == 4) {
            uint8_t cids[4] = {data[0], data[1], data[2], data[3]};
            reject(host, id, REJECT_CID, cids, 4);
        } else {
            reject(host, id, REJECT_NOT_UNDERSTOOD, NULL, 0);
        }
        return;
    case CREDIT_REQ:
        if (length == 10) {
            /* No LE_PSM is served: result 0x0002, LE_PSM not supported. */
            uint8_t body[10] = {0};
            put16(body + 8, 0x0002);
            signal(host, CREDIT_RSP, id, body, sizeof body);
        } else {
            reject(host, id, REJECT_NOT_UNDERSTOOD, NULL, 0);
        }
        return;
    default:
        /* Includes connection parameter update requests: only a central
         * answers those. */
        reject(host, id, REJECT_NOT_UNDERSTOOD, NULL, 0);
        return;
    }
}

static void deliver(ble_host_t *host, const uint8_t *pdu, uint16_t size)
{
    uint16_t cid = get16(pdu + 2);
    const uint8_t *payload = pdu + 4;
    size = (uint16_t)(size - 4);
    switch (cid) {
    case CID_ATT:
        ble_att_receive(host, payload, size);
        break;
    case CID_SIGNAL:
        signaling(host, payload, size);
        break;
    case CID_SMP:
        ble_smp_receive(host, payload, size);
        break;
    default:
        break; /* Unknown channels are dropped (Part A 3). */
    }
}

void ble_l2cap_receive(ble_host_t *host, uint8_t boundary, const uint8_t *data, uint16_t size)
{
    ble_link_t *l = &host->link;
    if (boundary == BLE_ACL_FIRST || boundary == BLE_ACL_FIRST_FLUSHABLE) {
        /* A new start abandons an unfinished PDU. */
        l->rx_have = 0;
        l->rx_want = 0;
        l->rx_drop = false;
    } else if (boundary != BLE_ACL_CONTINUE || (!l->rx_have && !l->rx_drop)) {
        return;
    }
    while (size) {
        if (l->rx_have < 4) {
            unsigned n = 4u - l->rx_have;
            if (n > size)
                n = size;
            memcpy(l->rx + l->rx_have, data, n);
            l->rx_have += n;
            data += n;
            size = (uint16_t)(size - n);
            if (l->rx_have < 4)
                return;
            /* 32 bits: a length near 0xFFFF must not wrap. */
            l->rx_want = 4u + get16(l->rx);
            if (l->rx_want > BLE_PDU)
                l->rx_drop = true;
            if (l->rx_want == 4 && size) {
                l->rx_have = 0;
                l->rx_drop = false;
                return;
            }
            continue;
        }
        uint32_t n = l->rx_want - l->rx_have;
        if (size > n) {
            /* More than the header announced: a broken PDU. */
            l->rx_have = 0;
            l->rx_drop = false;
            return;
        }
        n = size;
        if (!l->rx_drop)
            memcpy(l->rx + l->rx_have, data, n);
        l->rx_have += n;
        size = 0;
    }
    if (l->rx_have >= 4 && l->rx_have == l->rx_want) {
        bool drop = l->rx_drop;
        uint16_t have = (uint16_t)l->rx_have;
        l->rx_have = 0;
        l->rx_drop = false;
        if (!drop)
            deliver(host, l->rx, have);
    }
}
