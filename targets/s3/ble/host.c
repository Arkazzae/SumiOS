/* GAP peripheral (Core Vol 3 Part C), bonds and the API. It follows the
 * release's NimBLE peripheral:
 *
 * - one connection; advertising stops while connected;
 * - outside the pairing window advertising is connectable but not
 *   discoverable, and a host without a bond is sent away when it connects;
 * - in the pairing window advertising is general discoverable, and a
 *   bonded host that encrypts with its old key is sent away so the window
 *   stays open for the new one;
 * - reports flow only over encryption with an authenticated bond;
 * - four bonds at most: a fifth pairing is refused, nothing is evicted. */
#include "private.h"
#include "crypto.h"
#include <string.h>

enum {
    FORMAT = 1,
    BOND_SIZE = 7 + 1 + 1 + 16 + 8 + 2 + 16 + 16 + 2 + 16,
    HEADER_SIZE = 4 + 7 + 16,
    FAST_MS = 30000,      /* Fast advertising after it starts. */
    AUTHORIZE_MS = 60000, /* A link must be online within this. */
    UPDATE_MS = 2000,     /* Wait before asking for other parameters. */
    INDICATION_MS = 30000,
    RETRY_MS = 1000,      /* First wait after a failed pairing. */
};
_Static_assert(HEADER_SIZE + BLE_BONDS * BOND_SIZE <= BLE_RECORD, "bond record");

static const ble_parameters_t PREFERRED = {9, 24, 4, 400};

uint32_t ble_now(const ble_host_t *host)
{
    return host->system->milliseconds(host->system->context);
}

bool ble_random(ble_host_t *host, uint8_t *out, unsigned size)
{
    if (host->system->random(host->system->context, out, size))
        return true;
    host->failure = BLE_FAILED_RANDOM;
    ble_changed(host);
    return false;
}

void ble_changed(ble_host_t *host)
{
    host->version++;
    if (host->system->changed)
        host->system->changed(host->system->context);
}

/* The stored record, little-endian, no padding. */
static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

bool ble_save(ble_host_t *host)
{
    uint8_t r[BLE_RECORD];
    unsigned n = 0;
    r[n++] = 'B';
    r[n++] = 'L';
    r[n++] = FORMAT;
    r[n++] = host->count;
    r[n++] = host->identity.type;
    memcpy(r + n, host->identity.address, 6);
    n += 6;
    memcpy(r + n, host->irk, 16);
    n += 16;
    for (unsigned i = 0; i < host->count; ++i) {
        const ble_bond_t *b = &host->bonds[i];
        r[n++] = b->peer.type;
        memcpy(r + n, b->peer.address, 6);
        n += 6;
        r[n++] = b->flags;
        r[n++] = b->key_size;
        memcpy(r + n, b->ltk, 16);
        n += 16;
        memcpy(r + n, b->rand, 8);
        n += 8;
        put16(r + n, b->ediv);
        n += 2;
        memcpy(r + n, b->irk, 16);
        n += 16;
        memcpy(r + n, b->csrk, 16);
        n += 16;
        put16(r + n, b->cccd);
        n += 2;
        memcpy(r + n, b->hash, 16);
        n += 16;
    }
    bool kept = host->system->save(host->system->context, r, n);
    ble_wipe(r, sizeof r);
    return kept;
}

static bool load(ble_host_t *host)
{
    uint8_t r[BLE_RECORD];
    size_t size = host->system->load(host->system->context, r, sizeof r);
    bool ok = size >= HEADER_SIZE && size <= sizeof r && r[0] == 'B' && r[1] == 'L' &&
              r[2] == FORMAT && r[3] <= BLE_BONDS && size == HEADER_SIZE + r[3] * (size_t)BOND_SIZE &&
              r[4] == 1 && (r[10] & 0xC0) == 0xC0;
    if (ok) {
        unsigned n = 4;
        host->identity.type = r[n++];
        memcpy(host->identity.address, r + n, 6);
        n += 6;
        memcpy(host->irk, r + n, 16);
        n += 16;
        host->count = r[3];
        for (unsigned i = 0; i < host->count; ++i) {
            ble_bond_t *b = &host->bonds[i];
            b->peer.type = r[n++];
            memcpy(b->peer.address, r + n, 6);
            n += 6;
            b->flags = r[n++];
            b->key_size = r[n++];
            memcpy(b->ltk, r + n, 16);
            n += 16;
            memcpy(b->rand, r + n, 8);
            n += 8;
            b->ediv = get16(r + n);
            n += 2;
            memcpy(b->irk, r + n, 16);
            n += 16;
            memcpy(b->csrk, r + n, 16);
            n += 16;
            b->cccd = get16(r + n);
            n += 2;
            memcpy(b->hash, r + n, 16);
            n += 16;
        }
    }
    ble_wipe(r, sizeof r);
    return ok;
}

bool ble_init(ble_host_t *host, const ble_controller_t *controller, const ble_system_t *system)
{
    memset(host, 0, sizeof *host);
    host->controller = controller;
    host->system = system;
    host->code = -1;
    host->battery = 100;
    host->protocol_mode = 1; /* Report protocol. */
    host->link.bond = -1;
    ble_gatt_hash(host->hash);
    if (!load(host)) {
        /* Vol 6 Part B 1.3.2.1: a static address has the top two bits set
         * and the rest neither all zeros nor all ones. */
        memset(host->bonds, 0, sizeof host->bonds);
        host->count = 0;
        uint8_t *a = host->identity.address;
        bool fine = false;
        for (unsigned tries = 0; tries < 8 && !fine; ++tries) {
            if (!ble_random(host, a, 6) || !ble_random(host, host->irk, 16))
                return false;
            a[5] |= 0xC0;
            bool zeros = !a[0] && !a[1] && !a[2] && !a[3] && !a[4] && a[5] == 0xC0;
            bool ones = a[0] == 0xFF && a[1] == 0xFF && a[2] == 0xFF && a[3] == 0xFF &&
                        a[4] == 0xFF && a[5] == 0xFF;
            fine = !zeros && !ones;
        }
        host->identity.type = 1;
        if (!fine || !ble_save(host))
            return false;
    }
    host->ready = true;
    return true;
}

/* Advertising (Vol 3 Part C 11): flags, appearance, the HID service and
 * the name. Discoverable only during the pairing window. */
static void advertise(ble_host_t *host)
{
    const ble_controller_t *c = host->controller;
    if (host->advertising) {
        c->set_advertising_enable(c->context, false);
        host->advertising = false;
    }
    if (!host->on || host->link.up)
        return;
    static const char name[] = "Cardputer";
    uint8_t data[31];
    unsigned n = 0;
    data[n++] = 2;
    data[n++] = 0x01;
    data[n++] = (uint8_t)((host->pairing ? 0x02 : 0) | 0x04); /* General, no BR/EDR. */
    data[n++] = 3;
    data[n++] = 0x19;
    data[n++] = 0xC1;
    data[n++] = 0x03;
    data[n++] = 3;
    data[n++] = 0x03;
    data[n++] = 0x12;
    data[n++] = 0x18;
    data[n++] = sizeof name;
    data[n++] = 0x09;
    memcpy(data + n, name, sizeof name - 1);
    n += sizeof name - 1;
    uint32_t now = ble_now(host);
    host->fast = host->pairing || now - host->advertising_since < FAST_MS;
    /* 30 to 50 ms while fast, then 1 to 1.25 s. */
    ble_advertising_t p = {
        .interval_min = host->fast ? 48 : 1600,
        .interval_max = host->fast ? 80 : 2000,
        .type = 0,
        .own_type = 1,
        .channel_map = 7,
        .filter = 0,
    };
    if (c->set_advertising_parameters(c->context, &p) &&
        c->set_advertising_data(c->context, data, (uint8_t)n) &&
        c->set_scan_response(c->context, NULL, 0) && c->set_advertising_enable(c->context, true))
        host->advertising = true;
}

static void restart_advertising(ble_host_t *host)
{
    host->advertising_since = ble_now(host);
    advertise(host);
}

/* HCI does not allow the resolving list to change while advertising
 * with resolution enabled (Vol 4 Part E 7.8.38), so advertising pauses. */
static void resolving_list(ble_host_t *host)
{
    const ble_controller_t *c = host->controller;
    if (!c->resolving_list_add || !c->resolving_list_clear)
        return;
    bool advertising = host->advertising;
    if (advertising) {
        c->set_advertising_enable(c->context, false);
        host->advertising = false;
    }
    if (c->address_resolution)
        c->address_resolution(c->context, false);
    c->resolving_list_clear(c->context);
    bool any = false;
    for (unsigned i = 0; i < host->count; ++i) {
        const ble_bond_t *b = &host->bonds[i];
        if (b->flags & BLE_BOND_IRK)
            any |= c->resolving_list_add(c->context, b->peer.type, b->peer.address, b->irk,
                                         host->irk);
    }
    if (c->address_resolution && any)
        c->address_resolution(c->context, true);
    if (advertising)
        advertise(host);
}

void ble_disconnect(ble_host_t *host, uint8_t reason)
{
    ble_link_t *l = &host->link;
    if (!l->up || l->closing)
        return;
    l->closing = true;
    host->controller->disconnect(host->controller->context, l->handle, reason);
}

uint16_t ble_get_cccd(const ble_host_t *host, unsigned index)
{
    return (uint16_t)(host->link.cccd >> (2 * index) & 3);
}

void ble_set_cccd(ble_host_t *host, unsigned index, uint16_t value)
{
    ble_link_t *l = &host->link;
    l->cccd = (uint16_t)((l->cccd & ~(3u << (2 * index))) | (unsigned)value << (2 * index));
    if (l->bond >= 0 && l->online && host->bonds[l->bond].cccd != l->cccd) {
        host->bonds[l->bond].cccd = l->cccd;
        ble_save(host);
    }
}

void ble_output(ble_host_t *host, uint16_t handle, const uint8_t *data, uint16_t size)
{
    (void)size;
    switch (handle) {
    case H_CONTROL:
        /* HIDS 3.5: 0 suspend, 1 exit suspend; other values are reserved. */
        if (data[0] <= 1)
            host->suspended = data[0] == 0;
        break;
    case H_PROTOCOL:
        /* Only report protocol has reports here; boot is kept but changes nothing. */
        if (data[0] <= 1)
            host->protocol_mode = data[0];
        break;
    case H_LEDS:
        host->leds = data[0];
        break;
    default:
        return;
    }
    ble_changed(host);
}

static int find_bond(const ble_host_t *host, uint8_t type, const uint8_t address[6])
{
    for (unsigned i = 0; i < host->count; ++i)
        if (host->bonds[i].peer.type == type && !memcmp(host->bonds[i].peer.address, address, 6))
            return (int)i;
    return -1;
}

/* Resolves a resolvable private address in software (Vol 6 Part B 1.3.2.3). */
static int resolve(const ble_host_t *host, const uint8_t address[6])
{
    for (unsigned i = 0; i < host->count; ++i)
        if (host->bonds[i].flags & BLE_BOND_IRK && ble_resolve(host->bonds[i].irk, address))
            return (int)i;
    return -1;
}

static void go_online(ble_host_t *host)
{
    ble_link_t *l = &host->link;
    l->online = true;
    l->online_at = ble_now(host);
    l->update_asked = false;
    host->failure = BLE_FAILED_NONE;
    ble_bond_t *b = &host->bonds[l->bond];
    l->cccd = b->cccd;
    /* Part G 7.1: tell a bonded host that subscribed to Service Changed when
     * the database differs from the one it saw. */
    l->sc_pending = (l->cccd >> (2 * CCCD_CHANGED) & 2) && !ble_equal(b->hash, host->hash, 16);
    ble_changed(host);
}

void ble_pairing_failed(ble_host_t *host)
{
    unsigned shift = host->failures < 6 ? host->failures : 6;
    if (host->failures < 255)
        host->failures++;
    host->retry_at = ble_now(host) + ((uint32_t)RETRY_MS << shift);
    host->code = -1;
    host->failure = BLE_FAILED_PAIRING;
    ble_changed(host);
}

void ble_pairing_done(ble_host_t *host)
{
    ble_link_t *l = &host->link;
    ble_bond_t bond = host->smp.bond;
    bond.cccd = l->cccd;
    memcpy(bond.hash, host->hash, 16);
    /* Pairing again replaces the old bond of the same identity. */
    int i = find_bond(host, bond.peer.type, bond.peer.address);
    if (i < 0 && l->bond >= 0)
        i = l->bond;
    bool added = i < 0;
    ble_bond_t old;
    if (added) {
        if (host->count >= BLE_BONDS) {
            host->failure = BLE_FAILED_STORE;
            ble_changed(host);
            ble_disconnect(host, 0x05);
            return;
        }
        i = host->count++;
    } else {
        old = host->bonds[i];
    }
    host->bonds[i] = bond;
    if (!ble_save(host)) {
        if (added)
            host->count--;
        else
            host->bonds[i] = old;
        memset(&host->bonds[host->count], 0, sizeof host->bonds[0] * (BLE_BONDS - host->count));
        host->failure = BLE_FAILED_STORE;
        host->code = -1;
        ble_changed(host);
        ble_disconnect(host, 0x05);
        return;
    }
    ble_wipe(&host->smp.bond, sizeof host->smp.bond);
    host->pairing = false;
    host->code = -1;
    host->failures = 0;
    l->bond = (int8_t)i;
    l->identity = bond.peer;
    resolving_list(host);
    go_online(host);
    l->sc_pending = false;
}

static void connected(ble_host_t *host, const ble_event_t *e)
{
    const ble_controller_t *c = host->controller;
    ble_link_t *l = &host->link;
    if (e->status) {
        host->advertising = false;
        advertise(host);
        return;
    }
    if (l->up || !host->on || e->connected.role != 1) {
        /* One link, as a peripheral only. */
        c->disconnect(c->context, e->handle, l->up ? 0x14 : 0x13);
        return;
    }
    host->advertising = false; /* The controller stopped it. */
    memset(l, 0, sizeof *l);
    l->up = true;
    l->handle = e->handle;
    l->mtu = ATT_DEFAULT_MTU;
    l->peer_type = e->connected.peer_type & 1;
    memcpy(l->peer, e->connected.peer, 6);
    l->interval = e->connected.interval;
    l->latency = e->connected.latency;
    l->timeout = e->connected.timeout;
    l->since = ble_now(host);
    int bond;
    if (e->connected.resolved) {
        l->identity.type = e->connected.identity_type & 1;
        memcpy(l->identity.address, e->connected.identity, 6);
        bond = find_bond(host, l->identity.type, l->identity.address);
    } else {
        l->identity.type = l->peer_type;
        memcpy(l->identity.address, l->peer, 6);
        bool rpa = l->peer_type == 1 && (l->peer[5] & 0xC0) == 0x40;
        bond = rpa ? resolve(host, l->peer) : find_bond(host, l->peer_type, l->peer);
        if (bond >= 0)
            l->identity = host->bonds[bond].peer;
    }
    l->bond = (int8_t)bond;
    ble_smp_reset(host);
    ble_l2cap_reset(host);
    /* HIDS 2.4: each connection starts in report protocol, not suspended,
     * with no key held. */
    host->protocol_mode = 1;
    host->suspended = false;
    memset(host->reports, 0, sizeof host->reports);
    ble_changed(host);
    if (!host->pairing && bond < 0) {
        /* Not paired and not pairing: sent away, like the release. */
        ble_disconnect(host, 0x05);
        return;
    }
    if (c->set_data_length)
        c->set_data_length(c->context, l->handle, 251, 2120);
    ble_smp_security_request(host);
}

static void disconnected(ble_host_t *host, const ble_event_t *e)
{
    ble_link_t *l = &host->link;
    if (!l->up || e->handle != l->handle)
        return;
    if (ble_smp_busy(host))
        ble_pairing_failed(host);
    ble_smp_reset(host);
    ble_l2cap_reset(host);
    memset(l, 0, sizeof *l);
    l->bond = -1;
    if (host->pairing)
        host->code = -1;
    ble_changed(host);
    restart_advertising(host);
}

static void ltk_request(ble_host_t *host, const ble_event_t *e)
{
    const ble_controller_t *c = host->controller;
    ble_link_t *l = &host->link;
    if (!l->up || e->handle != l->handle || l->closing) {
        c->ltk_reply(c->context, e->handle, NULL);
        return;
    }
    bool pairing;
    const uint8_t *key = ble_smp_ltk(host, e->ltk_request.rand, e->ltk_request.ediv, &pairing);
    if (!key && l->bond >= 0) {
        const ble_bond_t *b = &host->bonds[l->bond];
        static const uint8_t zero[8];
        bool secure = b->flags & BLE_BOND_SECURE;
        bool match = secure ? !e->ltk_request.ediv && !memcmp(e->ltk_request.rand, zero, 8)
                            : e->ltk_request.ediv == b->ediv &&
                                  ble_equal(e->ltk_request.rand, b->rand, 8);
        if (match)
            key = b->ltk;
    }
    l->pairing_key = pairing;
    c->ltk_reply(c->context, e->handle, key);
}

static void encryption(ble_host_t *host, const ble_event_t *e)
{
    ble_link_t *l = &host->link;
    if (!l->up || e->handle != l->handle || l->closing)
        return;
    bool ok = !e->status && e->encryption.enabled;
    uint8_t size = e->encryption.key_size ? e->encryption.key_size : 16;
    if (l->pairing_key && !e->encryption.refresh) {
        /* The key from this pairing. Only passkey methods reach here. */
        if (ok) {
            l->encrypted = true;
            l->authenticated = true;
            l->key_size = size;
        } else {
            ble_disconnect(host, 0x05);
        }
        ble_smp_encrypted(host, ok);
        return;
    }
    if (!ok) {
        l->encrypted = false;
        ble_disconnect(host, 0x05);
        return;
    }
    if (e->encryption.refresh && l->online)
        return;
    if (l->bond < 0) {
        ble_disconnect(host, 0x05);
        return;
    }
    const ble_bond_t *b = &host->bonds[l->bond];
    l->encrypted = true;
    l->authenticated = (b->flags & BLE_BOND_AUTHENTICATED) != 0;
    l->key_size = size;
    if (host->pairing || !l->authenticated || size < 16) {
        /* In the pairing window a host back with its old bond is sent away
         * and the window stays open; an unauthenticated bond never types. */
        ble_disconnect(host, 0x13);
        return;
    }
    go_online(host);
}

void ble_controller_event(ble_host_t *host, const ble_event_t *e)
{
    if (!host->ready || !e)
        return;
    switch (e->type) {
    case BLE_EVENT_CONNECTED:
        connected(host, e);
        break;
    case BLE_EVENT_DISCONNECTED:
        if (!e->status)
            disconnected(host, e);
        break;
    case BLE_EVENT_LTK_REQUEST:
        ltk_request(host, e);
        break;
    case BLE_EVENT_ENCRYPTION:
        encryption(host, e);
        break;
    case BLE_EVENT_COMPLETED:
        if (host->link.up && e->handle == host->link.handle)
            ble_l2cap_completed(host, e->completed.count);
        break;
    case BLE_EVENT_UPDATED:
        if (!host->link.up || e->handle != host->link.handle)
            break;
        if (e->status) {
            /* The link layer procedure failed: ask over L2CAP instead. */
            ble_l2cap_update(host, &PREFERRED);
        } else {
            host->link.interval = e->updated.interval;
            host->link.latency = e->updated.latency;
            host->link.timeout = e->updated.timeout;
        }
        break;
    case BLE_EVENT_ADVERTISING_REPORT: /* A peripheral does not scan. */
    case BLE_EVENT_DATA_LENGTH:
    default:
        break;
    }
    ble_l2cap_flush(host);
}

void ble_controller_acl(ble_host_t *host, uint16_t handle, uint8_t boundary, const uint8_t *data,
                        uint16_t size)
{
    if (!host->ready || !host->link.up || handle != host->link.handle || (size && !data))
        return;
    ble_l2cap_receive(host, boundary, data, size);
}

bool ble_on(ble_host_t *host)
{
    if (!host->ready)
        return false;
    if (host->on)
        return true;
    const ble_controller_t *c = host->controller;
    if (!c->set_random_address(c->context, host->identity.address))
        return false;
    host->on = true;
    resolving_list(host);
    restart_advertising(host);
    ble_changed(host);
    return true;
}

void ble_off(ble_host_t *host)
{
    if (!host->on)
        return;
    ble_disconnect(host, 0x15); /* Power off. */
    host->on = false;
    host->pairing = false;
    host->code = -1;
    advertise(host);
    ble_changed(host);
}

bool ble_pair(ble_host_t *host)
{
    host->full = host->count >= BLE_BONDS;
    if (!host->on || host->full) {
        ble_changed(host);
        return false;
    }
    if (!host->pairing) {
        host->pairing = true;
        host->failure = BLE_FAILED_NONE;
        if (host->link.up)
            ble_disconnect(host, 0x13); /* One link: pairing ends the current one. */
        else
            restart_advertising(host);
    }
    ble_changed(host);
    return true;
}

void ble_stop_pairing(ble_host_t *host)
{
    if (!host->pairing)
        return;
    host->pairing = false;
    host->code = -1;
    if (host->link.up && !host->link.online)
        ble_disconnect(host, 0x13);
    else
        advertise(host);
    ble_changed(host);
}

bool ble_forget(ble_host_t *host, unsigned index)
{
    if (index >= host->count)
        return false;
    ble_link_t *l = &host->link;
    if (l->up && l->bond == (int)index)
        ble_disconnect(host, 0x13);
    if (l->bond > (int)index)
        l->bond--;
    else if (l->bond == (int)index)
        l->bond = -1;
    memmove(&host->bonds[index], &host->bonds[index + 1],
            (host->count - index - 1) * sizeof host->bonds[0]);
    host->count--;
    ble_wipe(&host->bonds[host->count], sizeof host->bonds[0]);
    host->full = false;
    ble_save(host);
    resolving_list(host);
    ble_changed(host);
    return true;
}

static bool zero(const uint8_t *p, size_t n)
{
    uint8_t any = 0;
    for (size_t i = 0; i < n; ++i)
        any |= p[i];
    return !any;
}

bool ble_send(ble_host_t *host, unsigned report, const uint8_t *bytes, size_t size)
{
    static const uint8_t SIZE[3] = {8, 4, 2};
    static const uint16_t HANDLE[3] = {H_KEYBOARD, H_MOUSE, H_MEDIA};
    if (report < 1 || report > 3 || !bytes || size != SIZE[report - 1])
        return false;
    unsigned r = report - 1;
    ble_link_t *l = &host->link;
    if (!l->online || l->closing || !(ble_get_cccd(host, CCCD_KEYBOARD + r) & 1))
        return false;
    /* Room is kept for responses and for a release behind a full queue. */
    unsigned needed = 4 + 3 + SIZE[r];
    unsigned keep = zero(bytes, size) ? BLE_PDU : BLE_PDU + 64;
    if (ble_l2cap_room(host) < needed + keep)
        return false;
    memcpy(host->reports[r], bytes, size);
    return ble_att_notify(host, HANDLE[r], bytes, (uint16_t)size, false);
}

/* Only reports: answers and what the pairing sends stay in the queue. */
static bool holds_report(const uint8_t *pdu)
{
    enum { NOTIFY = 0x1B };
    unsigned handle = pdu[5] | (unsigned)pdu[6] << 8;
    return pdu[2] == CID_ATT && !pdu[3] && pdu[4] == NOTIFY &&
           (handle == H_KEYBOARD || handle == H_MOUSE || handle == H_MEDIA);
}

void ble_drop(ble_host_t *host, bool keep_releases)
{
    unsigned at = 0;
    while (at < host->queued) {
        uint8_t *pdu = host->queue + at;
        unsigned size = 4u + (pdu[0] | (unsigned)pdu[1] << 8);
        /* The rest of a PDU has to follow its beginning. */
        if ((at || !host->sent) && size >= 7 && holds_report(pdu) &&
            !(keep_releases && zero(pdu + 7, size - 7))) {
            host->queued = (uint16_t)(host->queued - size);
            memmove(pdu, pdu + size, host->queued - at);
        } else {
            at += size;
        }
    }
}

void ble_battery(ble_host_t *host, unsigned percent)
{
    uint8_t level = (uint8_t)(percent > 100 ? 100 : percent);
    if (level == host->battery)
        return;
    host->battery = level;
    if (host->link.online && ble_get_cccd(host, CCCD_BATTERY) & 1)
        ble_att_notify(host, H_BATTERY, &level, 1, false);
    ble_changed(host);
}

void ble_facts(const ble_host_t *host, ble_facts_t *out)
{
    const ble_link_t *l = &host->link;
    memset(out, 0, sizeof *out);
    out->version = host->version;
    out->state = !host->on       ? BLE_OFF
                 : l->online     ? BLE_ONLINE
                 : l->up         ? BLE_CONNECTED
                                 : BLE_ADVERTISING;
    out->failure = host->failure;
    out->pairing = host->pairing;
    out->full = host->full;
    out->code = host->code;
    out->count = host->count;
    out->connected = l->online ? l->bond : -1;
    out->leds = host->leds;
    out->battery = host->battery;
    out->suspended = host->suspended;
    for (unsigned i = 0; i < host->count; ++i)
        out->devices[i] = host->bonds[i].peer;
}

static uint32_t sooner(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

static uint32_t until(uint32_t now, uint32_t at)
{
    int32_t left = (int32_t)(at - now);
    return left > 0 ? (uint32_t)left : 0;
}

uint32_t ble_poll(ble_host_t *host)
{
    if (!host->ready)
        return UINT32_MAX;
    uint32_t wait = ble_smp_poll(host);
    uint32_t now = ble_now(host);
    ble_link_t *l = &host->link;
    if (l->up && !l->closing) {
        if (!l->online) {
            if (now - l->since < AUTHORIZE_MS)
                wait = sooner(wait, until(now, l->since + AUTHORIZE_MS));
            else if (!ble_smp_busy(host))
                ble_disconnect(host, 0x13);
            /* Otherwise the pairing's own timeout ends it. */
        }
        if (l->indicating) {
            if (now - l->indicated >= INDICATION_MS)
                ble_disconnect(host, 0x13); /* Part F 3.3.3: the bearer is done. */
            else
                wait = sooner(wait, until(now, l->indicated + INDICATION_MS));
        }
        if (l->online && l->sc_pending && !l->indicating) {
            static const uint8_t all[4] = {0x01, 0x00, 0xFF, 0xFF};
            ble_att_notify(host, H_CHANGED, all, 4, true);
        }
        if (l->online && !l->update_asked &&
            (l->interval < PREFERRED.interval_min || l->interval > PREFERRED.interval_max)) {
            if (now - l->online_at >= UPDATE_MS) {
                l->update_asked = true;
                const ble_controller_t *c = host->controller;
                if (!c->connection_update || !c->connection_update(c->context, l->handle, &PREFERRED))
                    ble_l2cap_update(host, &PREFERRED);
            } else {
                wait = sooner(wait, until(now, l->online_at + UPDATE_MS));
            }
        }
    }
    if (host->advertising && host->fast && !host->pairing) {
        if (now - host->advertising_since >= FAST_MS)
            advertise(host);
        else
            wait = sooner(wait, until(now, host->advertising_since + FAST_MS));
    }
    ble_l2cap_flush(host);
    return wait;
}
