/* The ATT server (Core Vol 3 Part F) over the fixed table in gatt.c.
 * Requests are answered at once, so there is never more than one
 * transaction open. The server sends one indication at a time. */
#include "private.h"
#include <string.h>

enum {
    ERROR_RSP = 0x01, MTU_REQ = 0x02, MTU_RSP = 0x03, FIND_INFO_REQ = 0x04, FIND_INFO_RSP = 0x05,
    FIND_TYPE_REQ = 0x06, FIND_TYPE_RSP = 0x07, READ_TYPE_REQ = 0x08, READ_TYPE_RSP = 0x09,
    READ_REQ = 0x0A, READ_RSP = 0x0B, READ_BLOB_REQ = 0x0C, READ_BLOB_RSP = 0x0D,
    READ_GROUP_REQ = 0x10, READ_GROUP_RSP = 0x11, WRITE_REQ = 0x12, WRITE_RSP = 0x13,
    NOTIFY = 0x1B, INDICATE = 0x1D, CONFIRM = 0x1E, WRITE_CMD = 0x52,
    COMMAND_FLAG = 0x40,
};

static const char NAME[] = "Cardputer";
/* Peripheral preferred connection parameters: 11.25 to 30 ms, latency 4,
 * supervision timeout 4 s. */
static const uint8_t PPCP[8] = {9, 0, 24, 0, 4, 0, 0x90, 0x01};
static const uint8_t PNP_ID[7] = {0x02, 0, 0, 0, 0, 0, 1};
static const uint8_t HID_INFORMATION[4] = {0x11, 0x01, 0x00, 0x02};
static const uint8_t REPORT_SIZE[3] = {8, 4, 2};

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

/* A 16- or 128-bit UUID from a request, as 16 bits. A 128-bit UUID that is
 * not on the Bluetooth base gives 0, which matches nothing here. */
static uint16_t uuid_of(const uint8_t *p, unsigned size)
{
    static const uint8_t base[16] = {0xFB, 0x34, 0x9B, 0x5F, 0x80, 0x00, 0x00, 0x80,
                                     0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    if (size == 2)
        return get16(p);
    if (memcmp(p, base, 12) || p[14] || p[15])
        return 0;
    return get16(p + 12);
}

uint8_t ble_att_access(const ble_host_t *host, uint8_t access)
{
    const ble_link_t *l = &host->link;
    if (!(access & A_SECURE))
        return 0;
    /* Vol 3 Part C 10.3.1: a peer with a key is asked to encrypt, a peer
     * without one to pair. */
    if (!l->encrypted)
        return l->bond >= 0 ? ATT_ENCRYPTION : ATT_AUTHENTICATION;
    if (!l->authenticated)
        return ATT_AUTHENTICATION;
    if (l->key_size < 16)
        return ATT_KEY_SIZE;
    return 0;
}

/* The full value of an attribute into out, which holds BLE_MTU octets.
 * Returns the length. Permissions are checked by the caller. */
static unsigned value_of(const ble_host_t *host, uint16_t handle, uint8_t *out)
{
    const ble_attribute_t *a = &ble_attributes[handle - 1];
    switch (a->type) {
    case 0x2800:
        put16(out, a->data);
        return 2;
    case 0x2803:
        out[0] = (uint8_t)a->data;
        put16(out + 1, (uint16_t)(handle + 1));
        put16(out + 3, ble_attributes[handle].type);
        return 5;
    case 0x2902: {
        put16(out, ble_get_cccd(host, a->data));
        return 2;
    }
    case 0x2908:
        put16(out, a->data);
        return 2;
    }
    switch (handle) {
    case H_NAME:
        memcpy(out, NAME, sizeof NAME - 1);
        return sizeof NAME - 1;
    case H_APPEARANCE:
        put16(out, 0x03C1); /* Keyboard. */
        return 2;
    case H_PPCP:
        memcpy(out, PPCP, sizeof PPCP);
        return sizeof PPCP;
    case H_HASH:
        memcpy(out, host->hash, 16);
        return 16;
    case H_PNP:
        memcpy(out, PNP_ID, sizeof PNP_ID);
        return sizeof PNP_ID;
    case H_BATTERY:
        out[0] = host->battery;
        return 1;
    case H_INFO:
        memcpy(out, HID_INFORMATION, sizeof HID_INFORMATION);
        return sizeof HID_INFORMATION;
    case H_MAP:
        memcpy(out, ble_report_map, ble_report_map_size);
        return ble_report_map_size;
    case H_PROTOCOL:
        out[0] = host->protocol_mode;
        return 1;
    case H_KEYBOARD:
    case H_MOUSE:
    case H_MEDIA: {
        unsigned r = handle == H_KEYBOARD ? 0 : handle == H_MOUSE ? 1 : 2;
        memcpy(out, host->reports[r], REPORT_SIZE[r]);
        return REPORT_SIZE[r];
    }
    case H_LEDS:
        out[0] = host->leds;
        return 1;
    }
    return 0;
}

static uint8_t readable(const ble_host_t *host, uint16_t handle)
{
    const ble_attribute_t *a = &ble_attributes[handle - 1];
    if (!(a->access & A_READ))
        return ATT_READ_NOT_PERMITTED;
    return ble_att_access(host, a->access);
}

static void reply(ble_host_t *host, const uint8_t *pdu, uint16_t size)
{
    ble_l2cap_send(host, CID_ATT, pdu, size);
}

static void error(ble_host_t *host, uint8_t request, uint16_t handle, uint8_t code)
{
    uint8_t pdu[5] = {ERROR_RSP, request, (uint8_t)handle, (uint8_t)(handle >> 8), code};
    reply(host, pdu, sizeof pdu);
}

static bool range(ble_host_t *host, uint8_t op, uint16_t start, uint16_t end)
{
    if (!start || start > end) {
        error(host, op, start, ATT_INVALID_HANDLE);
        return false;
    }
    return true;
}

static void find_information(ble_host_t *host, uint16_t start, uint16_t end)
{
    uint8_t pdu[BLE_MTU];
    unsigned n = 2, mtu = host->link.mtu;
    pdu[0] = FIND_INFO_RSP;
    pdu[1] = 1; /* 16-bit UUIDs */
    for (uint32_t h = start; h <= end && h <= H_LAST && n + 4 <= mtu; ++h) {
        put16(pdu + n, (uint16_t)h);
        put16(pdu + n + 2, ble_attributes[h - 1].type);
        n += 4;
    }
    if (n == 2)
        error(host, FIND_INFO_REQ, start, ATT_NOT_FOUND);
    else
        reply(host, pdu, (uint16_t)n);
}

static uint16_t group_end(uint16_t handle)
{
    for (uint16_t h = (uint16_t)(handle + 1); h <= H_LAST; ++h)
        if (ble_attributes[h - 1].type == 0x2800)
            return (uint16_t)(h - 1);
    return H_LAST;
}

static void find_by_type(ble_host_t *host, uint16_t start, uint16_t end, uint16_t type,
                         const uint8_t *value, unsigned size)
{
    uint8_t pdu[BLE_MTU], v[BLE_MTU];
    unsigned n = 1, mtu = host->link.mtu;
    pdu[0] = FIND_TYPE_RSP;
    for (uint32_t h = start; h <= end && h <= H_LAST && n + 4 <= mtu; ++h) {
        if (ble_attributes[h - 1].type != type || readable(host, (uint16_t)h))
            continue;
        unsigned length = value_of(host, (uint16_t)h, v);
        if (length != size || memcmp(v, value, size))
            continue;
        put16(pdu + n, (uint16_t)h);
        put16(pdu + n + 2, type == 0x2800 ? group_end((uint16_t)h) : (uint16_t)h);
        n += 4;
    }
    if (n == 1)
        error(host, FIND_TYPE_REQ, start, ATT_NOT_FOUND);
    else
        reply(host, pdu, (uint16_t)n);
}

/* Read By Type and Read By Group Type share the list format. */
static void read_list(ble_host_t *host, uint8_t op, uint16_t start, uint16_t end, uint16_t type)
{
    uint8_t pdu[BLE_MTU], v[BLE_MTU];
    unsigned n = 2, each = 0, mtu = host->link.mtu;
    bool group = op == READ_GROUP_REQ;
    unsigned head = group ? 4 : 2;
    bool refused = false;
    pdu[0] = (uint8_t)(op + 1);
    for (uint32_t h = start; h <= end && h <= H_LAST; ++h) {
        if (ble_attributes[h - 1].type != type)
            continue;
        uint8_t denied = readable(host, (uint16_t)h);
        if (denied) {
            if (n == 2) {
                error(host, op, (uint16_t)h, denied);
                refused = true;
            }
            break;
        }
        unsigned length = value_of(host, (uint16_t)h, v);
        unsigned room = mtu - 2 - head;
        if (room > 255 - head)
            room = 255 - head;
        if (length > room)
            length = room;
        if (!each)
            each = head + length;
        else if (head + length != each || n + each > mtu)
            break;
        put16(pdu + n, (uint16_t)h);
        if (group)
            put16(pdu + n + 2, group_end((uint16_t)h));
        memcpy(pdu + n + head, v, length);
        n += each;
        if (n + each > mtu)
            break;
    }
    if (n > 2) {
        pdu[1] = (uint8_t)each;
        reply(host, pdu, (uint16_t)n);
    } else if (!refused) {
        error(host, op, start, ATT_NOT_FOUND);
    }
}

static void read_value(ble_host_t *host, uint8_t op, uint16_t handle, uint16_t offset)
{
    if (!handle || handle > H_LAST) {
        error(host, op, handle, ATT_INVALID_HANDLE);
        return;
    }
    uint8_t denied = readable(host, handle);
    if (denied) {
        error(host, op, handle, denied);
        return;
    }
    uint8_t pdu[BLE_MTU], v[BLE_MTU];
    unsigned length = value_of(host, handle, v);
    if (offset > length) {
        error(host, op, handle, ATT_INVALID_OFFSET);
        return;
    }
    length -= offset;
    if (length > host->link.mtu - 1u)
        length = host->link.mtu - 1u;
    pdu[0] = (uint8_t)(op + 1);
    memcpy(pdu + 1, v + offset, length);
    reply(host, pdu, (uint16_t)(1 + length));
}

/* Returns an ATT error code or 0. Commands report nothing. */
static uint8_t write_value(ble_host_t *host, uint16_t handle, const uint8_t *value, unsigned size,
                           bool command)
{
    if (!handle || handle > H_LAST)
        return ATT_INVALID_HANDLE;
    const ble_attribute_t *a = &ble_attributes[handle - 1];
    if (!(a->access & (command ? A_COMMAND : A_WRITE)))
        return ATT_WRITE_NOT_PERMITTED;
    uint8_t denied = ble_att_access(host, a->access);
    if (denied)
        return denied;
    if (a->type == 0x2902) {
        if (size != 2)
            return ATT_LENGTH;
        uint16_t v = get16(value);
        /* The declaration is two handles before every CCCD here. */
        uint8_t properties = (uint8_t)ble_attributes[handle - 3].data;
        uint16_t allowed = (uint16_t)((properties & 0x10 ? 1 : 0) | (properties & 0x20 ? 2 : 0));
        if (v & ~allowed)
            return ATT_VALUE_NOT_ALLOWED;
        ble_set_cccd(host, a->data, v);
        return 0;
    }
    if (size != 1)
        return ATT_LENGTH;
    ble_output(host, handle, value, (uint16_t)size);
    return 0;
}

void ble_att_receive(ble_host_t *host, const uint8_t *p, uint16_t size)
{
    if (!size || host->link.closing)
        return;
    uint8_t op = p[0];
    switch (op) {
    case MTU_REQ:
        if (size != 3)
            break;
        {
            uint16_t client = get16(p + 1);
            uint8_t pdu[3] = {MTU_RSP, (uint8_t)BLE_MTU, (uint8_t)(BLE_MTU >> 8)};
            reply(host, pdu, 3);
            /* Only the first exchange counts (Part F 3.4.2.2). */
            if (host->link.mtu == ATT_DEFAULT_MTU && client > ATT_DEFAULT_MTU)
                host->link.mtu = client < BLE_MTU ? client : BLE_MTU;
        }
        return;
    case FIND_INFO_REQ:
        if (size != 5)
            break;
        if (range(host, op, get16(p + 1), get16(p + 3)))
            find_information(host, get16(p + 1), get16(p + 3));
        return;
    case FIND_TYPE_REQ:
        if (size < 7)
            break;
        if (range(host, op, get16(p + 1), get16(p + 3)))
            find_by_type(host, get16(p + 1), get16(p + 3), get16(p + 5), p + 7, size - 7u);
        return;
    case READ_TYPE_REQ:
    case READ_GROUP_REQ:
        if (size != 7 && size != 21)
            break;
        if (!range(host, op, get16(p + 1), get16(p + 3)))
            return;
        {
            uint16_t type = uuid_of(p + 5, size - 5u);
            if (op == READ_GROUP_REQ && type != 0x2800 && type != 0x2801) {
                error(host, op, get16(p + 1), ATT_GROUP_TYPE);
                return;
            }
            read_list(host, op, get16(p + 1), get16(p + 3), type);
        }
        return;
    case READ_REQ:
        if (size != 3)
            break;
        read_value(host, op, get16(p + 1), 0);
        return;
    case READ_BLOB_REQ:
        if (size != 5)
            break;
        read_value(host, op, get16(p + 1), get16(p + 3));
        return;
    case WRITE_REQ:
        if (size < 3)
            break;
        {
            uint8_t code = write_value(host, get16(p + 1), p + 3, size - 3u, false);
            if (code) {
                error(host, op, get16(p + 1), code);
            } else {
                uint8_t pdu = WRITE_RSP;
                reply(host, &pdu, 1);
            }
        }
        return;
    case WRITE_CMD:
        if (size >= 3)
            write_value(host, get16(p + 1), p + 3, size - 3u, true);
        return;
    case CONFIRM:
        if (size == 1 && host->link.indicating) {
            host->link.indicating = false;
            if (host->link.sc_pending && host->link.bond >= 0) {
                host->link.sc_pending = false;
                memcpy(host->bonds[host->link.bond].hash, host->hash, 16);
                ble_save(host);
            }
        }
        return;
    default:
        if (op & COMMAND_FLAG)
            return; /* Unknown and signed write commands are ignored. */
        if (op & 1)
            return; /* A response or notification has no business here. */
        error(host, op, 0, ATT_NOT_SUPPORTED);
        return;
    }
    error(host, op, 0, ATT_INVALID_PDU);
}

bool ble_att_notify(ble_host_t *host, uint16_t handle, const uint8_t *value, uint16_t size,
                    bool indicate)
{
    ble_link_t *l = &host->link;
    if (!l->up || l->closing || (indicate && l->indicating))
        return false;
    uint8_t pdu[BLE_MTU];
    if (size > l->mtu - 3u)
        size = (uint16_t)(l->mtu - 3u);
    pdu[0] = indicate ? INDICATE : NOTIFY;
    put16(pdu + 1, handle);
    memcpy(pdu + 3, value, size);
    if (!ble_l2cap_send(host, CID_ATT, pdu, (uint16_t)(size + 3)))
        return false;
    if (indicate) {
        l->indicating = true;
        l->indicated = ble_now(host);
    }
    return true;
}
