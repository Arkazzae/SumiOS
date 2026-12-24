#include "hci.h"
#include "power.h"
#include <string.h>

enum {
    COMMAND = 1, DATA = 2, EVENT = 4,           /* the type byte, Part A 2 */

    DISCONNECT = 0x0406,
    SET_EVENT_MASK = 0x0c01,
    RESET = 0x0c03,
    SET_HOST_FLOW = 0x0c31,
    HOST_BUFFERS = 0x0c33,
    HOST_COMPLETED = 0x0c35,
    READ_VERSION = 0x1001,
    READ_COMMANDS = 0x1002,
    LE_SET_EVENT_MASK = 0x2001,
    LE_READ_BUFFERS = 0x2002,
    LE_SET_ADDRESS = 0x2005,
    LE_ADVERTISING = 0x2006,
    LE_READ_POWER = 0x2007,
    LE_ADVERTISING_DATA = 0x2008,
    LE_SCAN_RESPONSE = 0x2009,
    LE_ADVERTISE = 0x200a,
    LE_UPDATE = 0x2013,
    LE_KEY = 0x201a,
    LE_NO_KEY = 0x201b,
    LE_DATA_LENGTH = 0x2022,
    LE_RESOLVE_ADD = 0x2027,
    LE_RESOLVE_CLEAR = 0x2029,
    LE_RESOLVE = 0x202d,

    UNKNOWN_CONNECTION = 0x02, DISALLOWED = 0x0c,       /* Vol 1 Part F */

    IN_SIZE = 251,              /* the longest packet of data the link layer has */
    HEADER = 5,                 /* of a data packet, with the type byte */
    ROOM_TO = 256, ROOM_FROM = 512,     /* what the rings keep free for commands and events */
    PAUSE = VH_ANSWER_MS / 2,
};

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static void put16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static bool alive(const vh_t *h) { return h->facts.state == VH_STARTING || h->facts.state == VH_READY; }

static void broken(vh_t *h, vh_reason_t reason, unsigned opcode, uint8_t status)
{
    if (!alive(h))
        return;
    h->facts.state = VH_BROKEN;
    h->facts.reason = (uint8_t)reason;
    h->facts.opcode = (uint16_t)opcode;
    h->facts.status = status;
    memset(h->queue, 0, sizeof h->queue);       /* keys may be among them */
    h->queued = 0;
}

/* ---- Commands */

static unsigned length(const uint8_t *command) { return 3u + command[2]; }

/* The first command goes when the one before it is answered and the
 * controller has said that it takes one more. */
static void give(vh_t *h)
{
    static const uint8_t type = COMMAND;
    if (h->asked || !h->queued || !h->credits || !vh_push(h->to, &type, 1, h->queue, length(h->queue)))
        return;
    h->asked = true;            /* and its answer brings the next number of credits */
    ++h->facts.commands;
    h->kick();
}

static bool queue(vh_t *h, uint16_t opcode, const void *parameters, unsigned n)
{
    if (h->queued + 3 + n > sizeof h->queue) {
        broken(h, VH_FULL, opcode, 0);
        return false;
    }
    if (!h->queued)
        h->turn = h->clock;
    uint8_t *p = h->queue + h->queued;
    put16(p, opcode);
    p[2] = (uint8_t)n;
    if (n)
        memcpy(p + 3, parameters, n);
    h->queued = (uint16_t)(h->queued + 3 + n);
    give(h);
    return true;
}

static bool command(vh_t *h, uint16_t opcode, const void *parameters, unsigned n)
{
    return h->facts.state == VH_READY && queue(h, opcode, parameters, n);
}

static void take_out(vh_t *h, unsigned at)
{
    unsigned n = length(h->queue + at);
    memmove(h->queue + at, h->queue + at + n, h->queued - at - n);
    h->queued = (uint16_t)(h->queued - n);
    memset(h->queue + h->queued, 0, n);
}

/* ---- What the host calls */

static bool acl_send(void *context, uint16_t handle, uint8_t boundary, const uint8_t *data, uint16_t size)
{
    vh_t *h = context;
    uint8_t head[HEADER] = {DATA};
    if (h->facts.state != VH_READY || !h->up || handle != h->handle || !size ||
        size > h->controller.acl_size || h->in_flight >= h->controller.acl_count)
        return false;
    put16(head + 1, handle | (unsigned)boundary << 12);
    put16(head + 3, size);
    if (!vh_push(h->to, head, sizeof head, data, size))
        return false;
    if (!h->in_flight++)
        h->moved = h->last;
    ++h->facts.packets_out;
    h->kick();
    return true;
}

static bool set_random_address(void *context, const uint8_t address[6])
{
    return command(context, LE_SET_ADDRESS, address, 6);
}

static bool set_advertising_parameters(void *context, const ble_advertising_t *a)
{
    uint8_t p[15] = {0};        /* the peer's address is for directed advertising */
    put16(p, a->interval_min);
    put16(p + 2, a->interval_max);
    p[4] = a->type;
    p[5] = a->own_type;
    p[13] = a->channel_map;
    p[14] = a->filter;
    return command(context, LE_ADVERTISING, p, sizeof p);
}

static bool set_data(vh_t *h, uint16_t opcode, const uint8_t *data, uint8_t size)
{
    uint8_t p[32] = {size};
    if (size >= sizeof p)
        return false;
    if (size)
        memcpy(p + 1, data, size);
    return command(h, opcode, p, sizeof p);
}

static bool set_advertising_data(void *context, const uint8_t *data, uint8_t size)
{
    return set_data(context, LE_ADVERTISING_DATA, data, size);
}

static bool set_scan_response(void *context, const uint8_t *data, uint8_t size)
{
    return set_data(context, LE_SCAN_RESPONSE, data, size);
}

static bool set_advertising_enable(void *context, bool enable)
{
    uint8_t on = enable;
    return command(context, LE_ADVERTISE, &on, 1);
}

static bool ltk_reply(void *context, uint16_t handle, const uint8_t *ltk)
{
    uint8_t p[18];
    put16(p, handle);
    if (!ltk)
        return command(context, LE_NO_KEY, p, 2);
    memcpy(p + 2, ltk, 16);
    bool sent = command(context, LE_KEY, p, sizeof p);
    memset(p, 0, sizeof p);
    return sent;
}

static bool disconnect(void *context, uint16_t handle, uint8_t reason)
{
    vh_t *h = context;
    uint8_t p[3] = {0, 0, reason};
    put16(p, handle);
    if (!command(h, DISCONNECT, p, sizeof p))
        return false;
    if (h->up && handle == h->handle && !h->closing) {
        h->closing = true;
        h->closed = h->clock;
    }
    return true;
}

static bool connection_update(void *context, uint16_t handle, const ble_parameters_t *q)
{
    uint8_t p[14] = {0};        /* no wish about the length of the events */
    put16(p, handle);
    put16(p + 2, q->interval_min);
    put16(p + 4, q->interval_max);
    put16(p + 6, q->latency);
    put16(p + 8, q->timeout);
    return command(context, LE_UPDATE, p, sizeof p);
}

static bool resolving_list_add(void *context, uint8_t type, const uint8_t address[6],
                               const uint8_t peer_irk[16], const uint8_t local_irk[16])
{
    uint8_t p[39] = {type};
    memcpy(p + 1, address, 6);
    memcpy(p + 7, peer_irk, 16);
    memcpy(p + 23, local_irk, 16);
    bool sent = command(context, LE_RESOLVE_ADD, p, sizeof p);
    memset(p, 0, sizeof p);
    return sent;
}

static bool resolving_list_clear(void *context) { return command(context, LE_RESOLVE_CLEAR, NULL, 0); }

static bool address_resolution(void *context, bool enable)
{
    uint8_t on = enable;
    return command(context, LE_RESOLVE, &on, 1);
}

static bool set_data_length(void *context, uint16_t handle, uint16_t octets, uint16_t time)
{
    uint8_t p[6];
    put16(p, handle);
    put16(p + 2, octets);
    put16(p + 4, time);
    return command(context, LE_DATA_LENGTH, p, sizeof p);
}

/* ---- The start: what is asked, one answer after the other */

static const struct {
    uint16_t opcode;
    uint8_t answer;             /* bytes, with the status */
} START[] = {
    {RESET, 1}, {READ_VERSION, 9}, {READ_COMMANDS, 65}, {SET_EVENT_MASK, 1},
    {LE_SET_EVENT_MASK, 1}, {LE_READ_BUFFERS, 4}, {LE_READ_POWER, 2}, {HOST_BUFFERS, 1}, {SET_HOST_FLOW, 1},
};
enum { STEPS = sizeof START / sizeof START[0] };

static void ask(vh_t *h)
{
    /* Disconnection Complete, Encryption Change, Hardware Error, Data Buffer
     * Overflow, Encryption Key Refresh Complete, LE Meta (7.3.1). */
    static const uint8_t events[8] = {0x90, 0x80, 0, 0x02, 0, 0x80, 0, 0x20};
    /* Connection Complete, Connection Update Complete, Long Term Key Request,
     * Data Length Change, Enhanced Connection Complete (7.8.1). A central's
     * Connection Parameters Request is left to the controller. */
    static const uint8_t le_events[8] = {0x55, 0x02};
    uint8_t p[7] = {0};
    unsigned room = (h->from->size - ROOM_FROM) / (VH_OVERHEAD + HEADER + IN_SIZE);
    switch (START[h->step].opcode) {
    case SET_EVENT_MASK:
        queue(h, SET_EVENT_MASK, events, sizeof events);
        break;
    case LE_SET_EVENT_MASK:
        queue(h, LE_SET_EVENT_MASK, le_events, sizeof le_events);
        break;
    case HOST_BUFFERS:
        put16(p, IN_SIZE);
        put16(p + 3, room);
        queue(h, HOST_BUFFERS, p, sizeof p);
        break;
    case SET_HOST_FLOW:
        p[0] = 1;               /* for data, not for voice */
        queue(h, SET_HOST_FLOW, p, 1);
        break;
    default:
        queue(h, START[h->step].opcode, NULL, 0);
    }
}

/* Supported_Commands (6.27) */
static bool has(const uint8_t *list, unsigned octet, unsigned bit) { return list[octet] >> bit & 1; }

static void answered(vh_t *h, const uint8_t *p, unsigned n)
{
    ble_controller_t *c = &h->controller;
    uint16_t opcode = START[h->step].opcode;
    /* Without them the ring alone has to be large enough. */
    bool pacing = opcode == HOST_BUFFERS || opcode == SET_HOST_FLOW;
    if (!n || (!p[0] && n < START[h->step].answer)) {
        broken(h, VH_BAD_PACKET, opcode, 0);
        return;
    }
    if (p[0] && !pacing) {
        broken(h, VH_REFUSED, opcode, p[0]);
        return;
    }
    switch (opcode) {
    case READ_VERSION:
        h->facts.hci = p[1];
        h->facts.revision = get16(p + 2);
        h->facts.lmp = p[4];
        h->facts.maker = get16(p + 5);
        h->facts.subversion = get16(p + 7);
        break;
    case READ_COMMANDS:
        ++p;
        c->connection_update = has(p, 27, 2) ? connection_update : NULL;
        c->set_data_length = has(p, 33, 6) ? set_data_length : NULL;
        c->resolving_list_add = has(p, 34, 3) ? resolving_list_add : NULL;
        c->resolving_list_clear = has(p, 34, 5) ? resolving_list_clear : NULL;
        c->address_resolution = has(p, 35, 1) ? address_resolution : NULL;
        break;
    case LE_READ_BUFFERS: {
        unsigned size = get16(p + 1), count = p[3];
        if (size > VH_PACKET - HEADER)
            size = VH_PACKET - HEADER;
        if (size < 27 || !count) {
            broken(h, VH_UNSUITABLE, opcode, 0);
            return;
        }
        unsigned room = (h->to->size - ROOM_TO) / (VH_OVERHEAD + HEADER + size);
        c->acl_size = (uint16_t)size;
        c->acl_count = (uint8_t)(count < room ? count : room);
        break;
    }
    case LE_READ_POWER:
        h->facts.power = (int8_t)p[1];
        if (h->facts.power > VENDOR_BLE_DBM) {
            broken(h, VH_UNSUITABLE, opcode, 0);
            return;
        }
        break;
    case HOST_BUFFERS:
        if (p[0]) {
            h->facts.state = VH_READY;
            return;
        }
        break;
    case SET_HOST_FLOW:
        h->facts.paced = !p[0];
        h->facts.state = VH_READY;
        return;
    }
    ++h->step;
    ask(h);
}

void vh_start(vh_t *h, ble_host_t *host, vh_ring_t *to, vh_ring_t *from, void (*kick)(void), uint32_t now)
{
    memset(h, 0, sizeof *h);
    h->controller = (ble_controller_t){
        .context = h,
        .acl_send = acl_send,
        .set_random_address = set_random_address,
        .set_advertising_parameters = set_advertising_parameters,
        .set_advertising_data = set_advertising_data,
        .set_scan_response = set_scan_response,
        .set_advertising_enable = set_advertising_enable,
        .ltk_reply = ltk_reply,
        .disconnect = disconnect,
    };
    h->host = host;
    h->to = to;
    h->from = from;
    h->kick = kick;
    h->last = h->heard = now;
    h->credits = 1;             /* before the first answer, 4.4 */
    h->facts.state = VH_STARTING;
    h->lost = vh_refused(from);
    while (vh_pop(from, h->packet)) {}
    ask(h);
}

/* ---- Answers */

/* A link that has just ended or just begun crosses with commands under way.
 * And what is left without the resolving list, the host does itself. */
static bool forgive(uint16_t opcode, bool on, uint8_t status)
{
    bool gone = status == UNKNOWN_CONNECTION || status == DISALLOWED;
    switch (opcode) {
    case LE_DATA_LENGTH:
    case LE_RESOLVE_ADD:
    case LE_RESOLVE_CLEAR:
    case LE_RESOLVE:
        return true;
    case DISCONNECT:            /* its end still has to come, or VH_NO_END */
    case LE_KEY:
    case LE_NO_KEY:
        return gone;
    case LE_ADVERTISE:
        return !on && status == DISALLOWED;
    default:
        return false;
    }
}

/* Command Complete with its parameters, or Command Status with one. */
static void answer(vh_t *h, uint16_t opcode, const uint8_t *p, unsigned n)
{
    if (!h->asked || opcode != get16(h->queue)) {
        h->facts.unknown += opcode != 0;        /* 0 only brings credits */
        return;
    }
    if (h->facts.state == VH_READY && !n) {
        broken(h, VH_BAD_PACKET, opcode, 0);
        return;
    }
    bool on = h->queue[3];              /* for the commands that have such a parameter */
    uint16_t handle = get16(h->queue + 3);      /* the same */
    h->asked = false;
    h->turn = h->clock;
    take_out(h, 0);
    if (h->facts.state == VH_STARTING) {
        answered(h, p, n);
    } else if (opcode == LE_UPDATE && p[0]) {
        ble_event_t e = {.type = BLE_EVENT_UPDATED, .status = p[0], .handle = handle & 0x0fff};
        ++h->facts.forgiven;
        ble_controller_event(h->host, &e);
    } else if (p[0]) {
        if (forgive(opcode, on, p[0]))
            ++h->facts.forgiven;
        else
            broken(h, VH_REFUSED, opcode, p[0]);
    }
}

/* ---- Events for the host */

static void link_up(vh_t *h, const ble_event_t *e)
{
    if (e->status || h->up || e->connected.role != 1)
        return;                 /* the host sends such a one away */
    ++h->facts.links;
    h->up = true;
    h->closing = false;
    h->handle = e->handle;
    h->timeout = e->connected.timeout * 10u;
    /* Advertising has ended with it. If the host was about to begin anew, the
     * controller would advertise beside the link. */
    for (unsigned at = h->asked ? length(h->queue) : 0; at < h->queued;) {
        const uint8_t *q = h->queue + at;
        if (get16(q) == LE_ADVERTISE && q[3])
            take_out(h, at);
        else
            at += length(q);
    }
}

static void completed(vh_t *h, const uint8_t *p, unsigned n)
{
    ble_event_t e = {.type = BLE_EVENT_COMPLETED, .handle = h->handle};
    for (; n; --n, p += 4) {
        if (!h->up || (get16(p) & 0x0fff) != h->handle)
            continue;
        uint16_t count = get16(p + 2);
        if (count > h->in_flight) {
            h->facts.excess += count - h->in_flight;
            count = h->in_flight;
        }
        if (!count)
            continue;
        h->in_flight = (uint8_t)(h->in_flight - count);
        h->moved = h->last;
        e.completed.count = count;
        ble_controller_event(h->host, &e);
    }
}

/* LE Meta, `n` bytes from the subevent code on. False if it is too short. */
static bool le_event(vh_t *h, const uint8_t *p, unsigned n)
{
    ble_event_t e = {0};
    const uint8_t *q;
    if (!n)
        return false;
    switch (p[0]) {
    case 0x01:                  /* Connection Complete, 7.7.65.1 */
    case 0x0a:                  /* Enhanced Connection Complete, 7.7.65.10 */
        if (n < (p[0] == 0x01 ? 19 : 31))
            return false;
        e.type = BLE_EVENT_CONNECTED;
        e.status = p[1];
        e.handle = get16(p + 2) & 0x0fff;
        e.connected.role = p[4];
        e.connected.peer_type = p[5] & 1;
        memcpy(e.connected.peer, p + 6, 6);
        q = p + 12;
        if (p[0] == 0x0a) {
            if (p[5] >= 2) {    /* resolved: this is the identity, the sent address comes later */
                e.connected.resolved = true;
                e.connected.identity_type = p[5] & 1;
                memcpy(e.connected.identity, p + 6, 6);
                e.connected.peer_type = 1;
                memcpy(e.connected.peer, p + 18, 6);
            }
            q = p + 24;
        }
        e.connected.interval = get16(q);
        e.connected.latency = get16(q + 2);
        e.connected.timeout = get16(q + 4);
        link_up(h, &e);
        break;
    case 0x03:                  /* Connection Update Complete, 7.7.65.3 */
        if (n < 10)
            return false;
        e.type = BLE_EVENT_UPDATED;
        e.status = p[1];
        e.handle = get16(p + 2) & 0x0fff;
        e.updated.interval = get16(p + 4);
        e.updated.latency = get16(p + 6);
        e.updated.timeout = get16(p + 8);
        if (!e.status && h->up && e.handle == h->handle)
            h->timeout = e.updated.timeout * 10u;
        break;
    case 0x05:                  /* Long Term Key Request, 7.7.65.5 */
        if (n < 13)
            return false;
        e.type = BLE_EVENT_LTK_REQUEST;
        e.handle = get16(p + 1) & 0x0fff;
        memcpy(e.ltk_request.rand, p + 3, 8);
        e.ltk_request.ediv = get16(p + 11);
        break;
    case 0x07:                  /* Data Length Change, 7.7.65.7 */
        if (n < 11)
            return false;
        e.type = BLE_EVENT_DATA_LENGTH;
        e.handle = get16(p + 1) & 0x0fff;
        e.data_length.tx_octets = get16(p + 3);
        e.data_length.rx_octets = get16(p + 7);
        break;
    default:
        ++h->facts.unknown;
        return true;
    }
    ble_controller_event(h->host, &e);
    return true;
}

/* `n` bytes of parameters. False if they are too few. */
static bool event(vh_t *h, uint8_t code, const uint8_t *p, unsigned n)
{
    ble_event_t e = {0};
    ++h->facts.events;
    if (code == 0x0e || code == 0x0f) {         /* Command Complete, Command Status */
        unsigned at = code == 0x0e ? 0 : 1;
        if (n < at + 3)
            return false;
        h->credits = p[at];
        if (at)
            answer(h, get16(p + 2), p, 1);
        else
            answer(h, get16(p + 1), p + 3, n - 3);
        give(h);
        return true;
    }
    if (!h->step && h->facts.state == VH_STARTING)
        return true;            /* from before the reset */
    switch (code) {
    case 0x05:                  /* Disconnection Complete, 7.7.5 */
        if (n < 4)
            return false;
        e.type = BLE_EVENT_DISCONNECTED;
        e.status = p[0];
        e.handle = get16(p + 1) & 0x0fff;
        e.disconnected.reason = p[3];
        if (h->up && e.handle == h->handle) {
            if (e.status) {
                broken(h, VH_REFUSED, DISCONNECT, e.status);
                return true;
            }
            ++h->facts.ends;
            h->facts.end = p[3];
            /* All that was under way has gone with the link, 4.3. */
            h->up = h->closing = false;
            h->in_flight = h->owed = 0;
        }
        break;
    case 0x08:                  /* Encryption Change, 7.7.8 */
    case 0x30:                  /* Encryption Key Refresh Complete, 7.7.39 */
        if (n < (code == 0x08 ? 4 : 3))
            return false;
        e.type = BLE_EVENT_ENCRYPTION;
        e.status = p[0];
        e.handle = get16(p + 1) & 0x0fff;
        e.encryption.refresh = code == 0x30;
        e.encryption.enabled = code == 0x30 || p[3];
        e.encryption.key_size = 16;
        break;
    case 0x10:                  /* Hardware Error, 7.7.16 */
        broken(h, VH_HARDWARE, 0, n ? p[0] : 0);
        return true;
    case 0x13:                  /* Number Of Completed Packets, 7.7.19 */
        if (!n || n < 1 + 4u * p[0])
            return false;
        completed(h, p + 1, p[0]);
        return true;
    case 0x1a:                  /* Data Buffer Overflow, 7.7.26 */
        broken(h, VH_LOST, 0, 0);
        return true;
    case 0x3e:
        return le_event(h, p, n);
    default:
        ++h->facts.unknown;
        return true;
    }
    ble_controller_event(h->host, &e);
    return true;
}

static bool take(vh_t *h, const uint8_t *p, unsigned n)
{
    if (p[0] == EVENT)
        return n >= 3 && n == 3u + p[2] && event(h, p[1], p + 3, p[2]);
    if (p[0] != DATA || n < HEADER || n != HEADER + (unsigned)get16(p + 3))
        return false;
    if (h->facts.state != VH_READY)
        return true;
    uint16_t handle = get16(p + 1);
    ++h->facts.packets_in;
    if (h->up && (handle & 0x0fff) == h->handle)
        ++h->owed;
    ble_controller_acl(h->host, handle & 0x0fff, handle >> 12 & 3, p + HEADER, (uint16_t)(n - HEADER));
    return true;
}

/* Our buffers are free again. This one command needs no credit and gets no
 * answer (7.3.40). */
static void pay(vh_t *h)
{
    uint8_t p[9] = {COMMAND, HOST_COMPLETED & 255, HOST_COMPLETED >> 8, 5, 1};
    if (!h->owed || !h->facts.paced || h->facts.state != VH_READY)
        return;
    put16(p + 5, h->handle);
    put16(p + 7, h->owed);
    if (!vh_push(h->to, p, sizeof p, NULL, 0))
        return;                 /* the next time then */
    h->owed = 0;
    h->kick();
}

/* ---- Time */

static uint32_t left(uint32_t now, uint32_t from, uint32_t limit)
{
    return now - from >= limit ? 0 : limit - (now - from);
}

static uint32_t watch(vh_t *h)
{
    uint32_t wait = UINT32_MAX, w;
    if (h->queued) {
        if (!left(h->clock, h->turn, VH_ANSWER_MS))
            broken(h, h->asked ? VH_NO_ANSWER : VH_NO_CREDIT, get16(h->queue), 0);
        wait = PAUSE;
    }
    if (h->closing) {
        if (!left(h->clock, h->closed, h->timeout + VH_END_MS))
            broken(h, VH_NO_END, DISCONNECT, 0);
        wait = PAUSE;
    } else if (h->up && h->in_flight) {
        w = left(h->last, h->moved, VH_STUCK_MS);
        if (!w) {
            ++h->facts.stuck;
            disconnect(h, h->handle, 0x13);     /* Remote User Terminated Connection */
            w = PAUSE;
        }
        wait = w < wait ? w : wait;
    }
    if (h->facts.state == VH_READY && !h->queued) {
        w = left(h->last, h->heard, VH_QUIET_MS);
        if (!w) {
            command(h, READ_VERSION, NULL, 0);
            w = PAUSE;
        }
        wait = w < wait ? w : wait;
    }
    return alive(h) ? wait : UINT32_MAX;
}

uint32_t vh_poll(vh_t *h, uint32_t now)
{
    if (!alive(h))
        return UINT32_MAX;
    /* A pause of the whole system, for the flash say, holds the controller
     * too. So no gap between two calls counts for more than half a limit. */
    uint32_t gap = now - h->last;
    h->clock += gap < PAUSE ? gap : PAUSE;
    h->last = now;
    for (unsigned n; alive(h) && (n = vh_pop(h->from, h->packet));) {
        h->heard = now;
        if (!take(h, h->packet, n))
            broken(h, VH_BAD_PACKET, 0, h->packet[0]);
    }
    memset(h->packet, 0, sizeof h->packet);
    if (vh_refused(h->from) != h->lost)
        broken(h, VH_LOST, 0, 0);
    if (!alive(h))
        return UINT32_MAX;
    pay(h);
    give(h);
    return watch(h);
}

void vh_end(vh_t *h)
{
    h->facts.state = VH_OFF;
    h->queued = 0;
    h->asked = h->up = false;
    memset(h->queue, 0, sizeof h->queue);
}
