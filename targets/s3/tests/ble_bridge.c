/* The BLE host behind a simulated controller on stdin and stdout. The
 * test speaks HCI packets (Core Vol 4 Part E 5.4) with an H4 type octet:
 * the bridge turns events and ACL data into ble_controller_event() and
 * ble_controller_acl(), and every controller call into the HCI command or
 * ACL packet it stands for. Records are one type octet, a little-endian
 * 16-bit length and the payload. Each record is answered by everything
 * the host did, then 'Z' with ble_poll's wait.
 *
 * Started with "air", the host runs on the link layer in ble/ll.c and the
 * model of the core in ble_core.c instead. The commands are still written
 * out, but events and data come from the link layer. The test then plays
 * the air: 'G' moves the clock, 'L' begins the programmed radio event, 'A'
 * delivers a packet, 'D' ends the event, 'M' misses it, 'Y' stops or
 * resumes the host's task. Built with S3_BLE_TX, the driver in
 * ble/peripheral.c runs in between, on a model of the core's registers.
 * 'X' is a packet sent, 'N' the programmed event.
 *
 * Built with VENDOR_HCI, the packets are real ones: the host stands on
 * vendor/hci.c, and between its rings and the test tests/hci_model.c gives the
 * answers that the test leaves out. What the adapter asks for itself is not
 * written out. */
#include "../ble/host.h"
#include "ble_core.h"
#ifdef VENDOR_HCI
#include "../vendor/hci.h"
#include "hci_model.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ble_host_t host;
static ble_controller_t controller;
static ble_system_t system_;
static uint32_t clock_ms;
static uint64_t seed = 0x9E3779B97F4A7C15u;
static bool random_fails, save_fails;
static uint8_t record[BLE_RECORD];
static size_t record_size;

static bool air, stalled;
static ble_ll_t ll;
static core_t core;
static ble_radio_t radio;
static ble_controller_t inner; /* The link layer's own commands. */
static uint32_t air_last;
static uint64_t air_us;

#ifdef VENDOR_HCI
static vh_t adapter;
static vh_ring_t to, from;
static uint8_t to_data[2048], from_data[2048];
static hci_model_t model;
#endif

static void put(int type, const void *data, unsigned size)
{
    putchar(type);
    putchar(size & 255);
    putchar(size >> 8);
    if (size)
        fwrite(data, 1, size, stdout);
}

static void command(uint16_t opcode, const uint8_t *params, unsigned size)
{
    uint8_t p[260] = {0x01, (uint8_t)opcode, (uint8_t)(opcode >> 8), (uint8_t)size};
    if (size)
        memcpy(p + 4, params, size);
    put('H', p, 4 + size);
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static bool acl_send(void *c, uint16_t handle, uint8_t boundary, const uint8_t *data, uint16_t size)
{
    (void)c;
    uint8_t p[5 + 1024] = {0x02};
    if (size > 1024)
        return false;
    put16(p + 1, (uint16_t)(handle | boundary << 12));
    put16(p + 3, size);
    memcpy(p + 5, data, size);
    put('H', p, 5u + size);
    return !air || inner.acl_send(inner.context, handle, boundary, data, size);
}

static bool set_random_address(void *c, const uint8_t a[6])
{
    (void)c;
    command(0x2005, a, 6);
    return !air || inner.set_random_address(inner.context, a);
}

static bool set_advertising_parameters(void *c, const ble_advertising_t *a)
{
    (void)c;
    uint8_t p[15] = {0};
    put16(p, a->interval_min);
    put16(p + 2, a->interval_max);
    p[4] = a->type;
    p[5] = a->own_type;
    p[13] = a->channel_map;
    p[14] = a->filter;
    command(0x2006, p, sizeof p);
    return !air || inner.set_advertising_parameters(inner.context, a);
}

static bool data_command(uint16_t opcode, const uint8_t *data, uint8_t size)
{
    uint8_t p[32] = {size};
    if (size > 31)
        return false;
    if (size)
        memcpy(p + 1, data, size);
    command(opcode, p, sizeof p);
    return true;
}

static bool set_advertising_data(void *c, const uint8_t *data, uint8_t size)
{
    (void)c;
    return data_command(0x2008, data, size) &&
           (!air || inner.set_advertising_data(inner.context, data, size));
}

static bool set_scan_response(void *c, const uint8_t *data, uint8_t size)
{
    (void)c;
    return data_command(0x2009, data, size) &&
           (!air || inner.set_scan_response(inner.context, data, size));
}

static bool set_advertising_enable(void *c, bool enable)
{
    (void)c;
    uint8_t p = enable;
    command(0x200A, &p, 1);
    return !air || inner.set_advertising_enable(inner.context, enable);
}

static bool ltk_reply(void *c, uint16_t handle, const uint8_t *ltk)
{
    (void)c;
    uint8_t p[18];
    put16(p, handle);
    if (ltk) {
        memcpy(p + 2, ltk, 16);
        command(0x201A, p, 18);
    } else {
        command(0x201B, p, 2);
    }
    return !air || inner.ltk_reply(inner.context, handle, ltk);
}

static bool disconnect(void *c, uint16_t handle, uint8_t reason)
{
    (void)c;
    uint8_t p[3];
    put16(p, handle);
    p[2] = reason;
    command(0x0406, p, 3);
    return !air || inner.disconnect(inner.context, handle, reason);
}

static bool connection_update(void *c, uint16_t handle, const ble_parameters_t *q)
{
    (void)c;
    uint8_t p[14] = {0};
    put16(p, handle);
    put16(p + 2, q->interval_min);
    put16(p + 4, q->interval_max);
    put16(p + 6, q->latency);
    put16(p + 8, q->timeout);
    command(0x2013, p, sizeof p);
    return true;
}

static bool resolving_list_add(void *c, uint8_t type, const uint8_t a[6], const uint8_t peer[16],
                               const uint8_t local[16])
{
    (void)c;
    uint8_t p[39] = {type};
    memcpy(p + 1, a, 6);
    memcpy(p + 7, peer, 16);
    memcpy(p + 23, local, 16);
    command(0x2027, p, sizeof p);
    return true;
}

static bool resolving_list_clear(void *c)
{
    (void)c;
    command(0x2029, NULL, 0);
    return true;
}

static bool address_resolution(void *c, bool enable)
{
    (void)c;
    uint8_t p = enable;
    command(0x202D, &p, 1);
    return true;
}

static bool set_data_length(void *c, uint16_t handle, uint16_t octets, uint16_t time)
{
    (void)c;
    uint8_t p[6];
    put16(p, handle);
    put16(p + 2, octets);
    put16(p + 4, time);
    command(0x2022, p, 6);
    return true;
}

#ifdef VENDOR_HCI
static void kick(void) {}

static void seen(const uint8_t *packet, unsigned size)
{
    static const uint16_t own[] = {0x0c01, 0x0c03, 0x0c31, 0x0c33, 0x0c35, 0x1001, 0x1002, 0x2001, 0x2002};
    if (packet[0] == 1)
        for (unsigned i = 0; i < sizeof own / sizeof own[0]; ++i)
            if (get16(packet + 1) == own[i])
                return;
    put('H', packet, size);
}

/* Both CPUs until neither has anything left. The adapter has its own time: the
 * test's jumps are the host's alone. */
static void settle(void)
{
    static uint32_t ms;
    do {
        model_run(&model);
        vh_poll(&adapter, ++ms);
    } while (to.head != to.tail || from.head != from.tail);
    if (adapter.facts.state == VH_BROKEN || model.wrongs) {
        fprintf(stderr, "reason %u, command 0x%04x, status %u, %s\n", adapter.facts.reason,
                adapter.facts.opcode, adapter.facts.status, model.wrong);
        exit(3);
    }
}

static void vendor_begin(void)
{
    if (!to.size) {
        vh_ring_init(&to, to_data, sizeof to_data);
        vh_ring_init(&from, from_data, sizeof from_data);
    }
    vh_start(&adapter, &host, &to, &from, kick, 0);
    settle();
}

static void bit(unsigned octet, unsigned n, bool on)
{
    model.commands[octet] = (uint8_t)((model.commands[octet] & ~(1u << n)) | (unsigned)on << n);
}
#endif

static uint32_t milliseconds(void *c)
{
    (void)c;
    return clock_ms;
}

/* xorshift64*: repeatable for the test, never for real keys. */
static bool random_bytes(void *c, uint8_t *out, unsigned size)
{
    (void)c;
    if (random_fails)
        return false;
    while (size--) {
        seed ^= seed >> 12;
        seed ^= seed << 25;
        seed ^= seed >> 27;
        *out++ = (uint8_t)((seed * 0x2545F4914F6CDD1Du) >> 56);
    }
    return true;
}

static size_t load(void *c, uint8_t *data, size_t capacity)
{
    (void)c;
    size_t n = record_size < capacity ? record_size : capacity;
    memcpy(data, record, n);
    return record_size;
}

static bool save(void *c, const uint8_t *data, size_t size)
{
    (void)c;
    if (save_fails || size > sizeof record)
        return false;
    memcpy(record, data, size);
    record_size = size;
    return true;
}

static void event(const uint8_t *p, unsigned size)
{
    if (size < 2 || p[1] != size - 2u)
        return;
    uint8_t code = p[0];
    const uint8_t *d = p + 2;
    ble_event_t e;
    memset(&e, 0, sizeof e);
    switch (code) {
    case 0x05: /* Disconnection Complete */
        e.type = BLE_EVENT_DISCONNECTED;
        e.status = d[0];
        e.handle = get16(d + 1) & 0x0FFF;
        e.disconnected.reason = d[3];
        break;
    case 0x08: /* Encryption Change; a fifth octet, if any, is the key size */
    case 0x30: /* Encryption Key Refresh Complete */
        e.type = BLE_EVENT_ENCRYPTION;
        e.status = d[0];
        e.handle = get16(d + 1) & 0x0FFF;
        e.encryption.refresh = code == 0x30;
        e.encryption.enabled = code == 0x30 || d[3];
        e.encryption.key_size = size > 6 ? d[4] : 16;
        break;
    case 0x13: /* Number Of Completed Packets */
        for (unsigned i = 0; i < d[0]; ++i) {
            e.type = BLE_EVENT_COMPLETED;
            e.handle = get16(d + 1 + 4 * i) & 0x0FFF;
            e.completed.count = get16(d + 3 + 4 * i);
            ble_controller_event(&host, &e);
        }
        return;
    case 0x3E:
        switch (d[0]) {
        case 0x01: /* Connection Complete */
        case 0x0A: /* Enhanced Connection Complete */
            e.type = BLE_EVENT_CONNECTED;
            e.status = d[1];
            e.handle = get16(d + 2) & 0x0FFF;
            e.connected.role = d[4];
            if (d[0] == 0x0A && d[5] >= 2) {
                e.connected.resolved = true;
                e.connected.identity_type = d[5] & 1;
                memcpy(e.connected.identity, d + 6, 6);
                e.connected.peer_type = 1;
                memcpy(e.connected.peer, d + 18, 6);
            } else {
                e.connected.peer_type = d[5] & 1;
                memcpy(e.connected.peer, d + 6, 6);
            }
            d += d[0] == 0x0A ? 24 : 12;
            e.connected.interval = get16(d);
            e.connected.latency = get16(d + 2);
            e.connected.timeout = get16(d + 4);
            break;
        case 0x02:
            e.type = BLE_EVENT_ADVERTISING_REPORT;
            break;
        case 0x03:
            e.type = BLE_EVENT_UPDATED;
            e.status = d[1];
            e.handle = get16(d + 2) & 0x0FFF;
            e.updated.interval = get16(d + 4);
            e.updated.latency = get16(d + 6);
            e.updated.timeout = get16(d + 8);
            break;
        case 0x05:
            e.type = BLE_EVENT_LTK_REQUEST;
            e.handle = get16(d + 1) & 0x0FFF;
            memcpy(e.ltk_request.rand, d + 3, 8);
            e.ltk_request.ediv = get16(d + 11);
            break;
        case 0x07:
            e.type = BLE_EVENT_DATA_LENGTH;
            e.handle = get16(d + 1) & 0x0FFF;
            e.data_length.tx_octets = get16(d + 3);
            e.data_length.rx_octets = get16(d + 7);
            break;
        default:
            return;
        }
        break;
    default:
        /* Raw: the type octet and a handle, for out-of-order tests. */
        return;
    }
    ble_controller_event(&host, &e);
}

static void facts(void)
{
    ble_facts_t f;
    ble_facts(&host, &f);
    uint8_t p[16 + 7 * BLE_BONDS];
    unsigned n = 0;
    p[n++] = f.state;
    p[n++] = f.failure;
    p[n++] = f.pairing;
    p[n++] = f.full;
    memcpy(p + n, &f.code, 4);
    n += 4;
    p[n++] = f.count;
    p[n++] = (uint8_t)f.connected;
    p[n++] = f.leds;
    p[n++] = f.battery;
    p[n++] = f.suspended;
    p[n++] = host.protocol_mode;
    p[n++] = 0;
    p[n++] = 0;
    for (unsigned i = 0; i < f.count; ++i) {
        p[n++] = f.devices[i].type;
        memcpy(p + n, f.devices[i].address, 6);
        n += 6;
    }
    put('F', p, n);
}

static void call(const uint8_t *p, unsigned size)
{
    if (!size)
        return;
    uint8_t r = 0;
    switch (p[0]) {
    case 'i':
        if (air) {
            core_init(&core, &ll, &radio, 100, 300);
            core_goto(&core, air_last);
            ble_ll_init(&ll, &radio, &system_, &host, &inner);
            controller.acl_size = inner.acl_size;
            controller.acl_count = inner.acl_count;
            /* What the link layer lacks, the host must not see. */
            controller.connection_update = inner.connection_update;
            controller.resolving_list_add = inner.resolving_list_add;
            controller.resolving_list_clear = inner.resolving_list_clear;
            controller.address_resolution = inner.address_resolution;
            controller.set_data_length = inner.set_data_length;
        }
#ifdef VENDOR_HCI
        vendor_begin();
        r = ble_init(&host, &adapter.controller, &system_);
#else
        r = ble_init(&host, &controller, &system_);
#endif
        break;
    case 'n':
        r = ble_on(&host);
        break;
    case 'f':
        ble_off(&host);
        break;
    case 'p':
        r = ble_pair(&host);
        break;
    case 's':
        ble_stop_pairing(&host);
        break;
    case 'g':
        r = size > 1 && ble_forget(&host, p[1]);
        break;
    case 'k':
        r = size > 1 && ble_send(&host, p[1], p + 2, size - 2);
        break;
    case 'b':
        if (size > 1)
            ble_battery(&host, p[1]);
        break;
    case 'R': /* Random source fails or works. */
        random_fails = size > 1 && p[1];
        break;
    case 'W': /* Saves fail or work. */
        save_fails = size > 1 && p[1];
        break;
    case 'B': /* Controller buffers: size, count. */
        if (size >= 4 && !air) {
            controller.acl_size = get16(p + 1);
            controller.acl_count = p[3];
#ifdef VENDOR_HCI
            model.acl_size = get16(p + 1);
            model.acl_count = p[3];
#endif
        }
        break;
    case 'O': /* Optional commands present: bit 0 update, 1 resolving list, 2 data length. */
        if (size > 1) {
            controller.connection_update = p[1] & 1 ? connection_update : NULL;
            controller.resolving_list_add = p[1] & 2 ? resolving_list_add : NULL;
            controller.resolving_list_clear = p[1] & 2 ? resolving_list_clear : NULL;
            controller.address_resolution = p[1] & 2 ? address_resolution : NULL;
            controller.set_data_length = p[1] & 4 ? set_data_length : NULL;
#ifdef VENDOR_HCI
            bit(27, 2, p[1] & 1);
            bit(34, 3, p[1] & 2);
            bit(34, 5, p[1] & 2);
            bit(35, 1, p[1] & 2);
            bit(33, 6, p[1] & 4);
#endif
        }
        break;
    }
    put('R', &r, 1);
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, (uint16_t)v);
    put16(p + 2, (uint16_t)(v >> 16));
}

static uint32_t get32(const uint8_t *p)
{
    return get16(p) | (uint32_t)get16(p + 2) << 16;
}

static void packet_out(const core_packet_t *p)
{
    uint8_t out[5 + CORE_PACKET];
    put32(out, p->time);
    out[4] = p->channel;
    memcpy(out + 5, p->bytes, p->size);
    put('X', out, 5u + p->size);
}

/* The core's time, and through it the host's milliseconds. */
static void air_clock(void)
{
    air_us += core.clock - air_last;
    air_last = core.clock;
    clock_ms = (uint32_t)(air_us / 1000);
}

static bool air_record(int type, const uint8_t *p, unsigned size)
{
    core_packet_t in, out;
    switch (type) {
    case 'G':
        /* Never back: the two ends round differently. */
        if (size == 4)
            core_goto(&core, get32(p));
        break;
    case 'L':
        if (core_begin(&core, &out))
            packet_out(&out);
        break;
    case 'A':
        if (size < 5 || size - 5 > sizeof in.bytes)
            break;
        in.time = get32(p);
        in.channel = p[4];
        in.size = (uint16_t)(size - 5);
        memcpy(in.bytes, p + 5, in.size);
        if (core_receive(&core, &in, &out))
            packet_out(&out);
        break;
    case 'D':
        core_end(&core);
        break;
    case 'M':
        core_miss(&core);
        break;
    case 'Y':
        stalled = size && p[0];
        break;
    case 'V': {
        uint8_t v[4] = {ll.state, ll.reason, ll.encryption, ll.queued};
        put('V', v, sizeof v);
        break;
    }
    default:
        return false;
    }
    return true;
}

static void air_event(void)
{
    uint8_t p[15] = {0};
    if (core.event) {
        p[0] = core.event->kind;
        p[1] = core.event->channel;
        p[2] = core.running;
        put32(p + 3, core.event->start);
        put32(p + 7, core.event->window);
        put32(p + 11, core.event->limit);
    }
    put('N', p, sizeof p);
}

int main(int argc, char **argv)
{
    air = argc > 1 && !strcmp(argv[1], "air");
    air_last = core.clock = air && argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : 0;
    controller = (ble_controller_t){
        .acl_size = 27, .acl_count = 4, .acl_send = acl_send,
        .set_random_address = set_random_address,
        .set_advertising_parameters = set_advertising_parameters,
        .set_advertising_data = set_advertising_data, .set_scan_response = set_scan_response,
        .set_advertising_enable = set_advertising_enable, .ltk_reply = ltk_reply,
        .disconnect = disconnect, .connection_update = connection_update,
        .resolving_list_add = resolving_list_add, .resolving_list_clear = resolving_list_clear,
        .address_resolution = address_resolution, .set_data_length = set_data_length,
    };
    system_ = (ble_system_t){.milliseconds = milliseconds, .random = random_bytes,
                             .load = load, .save = save};
#ifdef VENDOR_HCI
    model_init(&model, &to, &from);
    model.played = true;
    model.seen = seen;
#endif
    uint8_t buffer[70000];
    for (;;) {
        int type = getchar();
        int lo = getchar(), hi = getchar();
        if (type == EOF || lo == EOF || hi == EOF)
            break;
        unsigned size = (unsigned)(lo | hi << 8);
        if (fread(buffer, 1, size, stdin) != size)
            break;
        if (air && air_record(type, buffer, size))
            type = 0;
        switch (type) {
        case 'H':
            if (air)
                break;
#ifdef VENDOR_HCI
            model_raw(&model, buffer, size);
            settle();
            break;
#endif
            if (size >= 1 && buffer[0] == 0x04) {
                event(buffer + 1, size - 1);
            } else if (size >= 5 && buffer[0] == 0x02) {
                uint16_t h = get16(buffer + 1), n = get16(buffer + 3);
                if (n == size - 5u)
                    ble_controller_acl(&host, h & 0x0FFF, (uint8_t)(h >> 12 & 3), buffer + 5, n);
            }
            break;
        case 'T':
            if (size == 4)
                clock_ms += (uint32_t)buffer[0] | (uint32_t)buffer[1] << 8 |
                            (uint32_t)buffer[2] << 16 | (uint32_t)buffer[3] << 24;
            break;
        case 'C':
            call(buffer, size);
            break;
        case 'Q':
            facts();
            break;
        case 'S': /* Read the record, or replace it with the payload. */
            if (size) {
                memcpy(record, buffer, size < sizeof record ? size : sizeof record);
                record_size = size < sizeof record ? size : sizeof record;
            }
            put('S', record, (unsigned)record_size);
            break;
        }
        /* A run loop calls ble_poll again at once while it returns 0, so
         * P-256 work finishes before the central hears back. */
        uint32_t wait = 0;
        if (air)
            air_clock();
        for (unsigned polls = 0; polls < 1000 && !wait && !stalled; ++polls) {
            if (air && ll.radio)
                ble_ll_poll(&ll);
            wait = ble_poll(&host);
#ifdef VENDOR_HCI
            if (to.size)
                settle();
#endif
        }
        if (air) {
            if (ll.radio && !stalled)
                ble_ll_poll(&ll);
            air_event();
        }
        put('Z', &wait, 4);
        fflush(stdout);
    }
    return 0;
}
