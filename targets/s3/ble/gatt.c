/* The attribute table (Core Vol 3 Part G 3) for GAP, GATT, Device
 * Information, Battery and HID over GATT (HOGP 1.0, HIDS 1.0). It is
 * fixed at compile time, so the handles never change between builds that
 * keep this file as it is. The database hash covers it (Part G 7.3). */
#include "private.h"
#include "crypto.h"

enum {
    P_READ = 0x02, P_COMMAND = 0x04, P_WRITE = 0x08, P_NOTIFY = 0x10, P_INDICATE = 0x20,
};

#define SERVICE(uuid) {0x2800, uuid, A_READ}
#define DECLARE(properties) {0x2803, properties, A_READ}
#define VALUE(uuid, access) {uuid, 0, access}
#define CCCD(index, access) {0x2902, index, A_READ | A_WRITE | (access)}
#define REFERENCE(id, kind) {0x2908, (id) | (kind) << 8, A_READ | A_SECURE}

const ble_attribute_t ble_attributes[H_LAST] = {
    [H_GAP - 1] = SERVICE(0x1800),
    [H_NAME_DECL - 1] = DECLARE(P_READ),
    [H_NAME - 1] = VALUE(0x2A00, A_READ),
    [H_APPEARANCE_DECL - 1] = DECLARE(P_READ),
    [H_APPEARANCE - 1] = VALUE(0x2A01, A_READ),
    [H_PPCP_DECL - 1] = DECLARE(P_READ),
    [H_PPCP - 1] = VALUE(0x2A04, A_READ),

    [H_GATT - 1] = SERVICE(0x1801),
    [H_CHANGED_DECL - 1] = DECLARE(P_INDICATE),
    [H_CHANGED - 1] = VALUE(0x2A05, 0),
    [H_CHANGED_CCCD - 1] = CCCD(CCCD_CHANGED, 0),
    [H_HASH_DECL - 1] = DECLARE(P_READ),
    [H_HASH - 1] = VALUE(0x2B2A, A_READ),

    [H_DIS - 1] = SERVICE(0x180A),
    [H_PNP_DECL - 1] = DECLARE(P_READ),
    [H_PNP - 1] = VALUE(0x2A50, A_READ),

    [H_BAS - 1] = SERVICE(0x180F),
    [H_BATTERY_DECL - 1] = DECLARE(P_READ | P_NOTIFY),
    [H_BATTERY - 1] = VALUE(0x2A19, A_READ),
    [H_BATTERY_CCCD - 1] = CCCD(CCCD_BATTERY, 0),

    [H_HID - 1] = SERVICE(0x1812),
    [H_INFO_DECL - 1] = DECLARE(P_READ),
    [H_INFO - 1] = VALUE(0x2A4A, A_READ | A_SECURE),
    [H_MAP_DECL - 1] = DECLARE(P_READ),
    [H_MAP - 1] = VALUE(0x2A4B, A_READ | A_SECURE),
    [H_CONTROL_DECL - 1] = DECLARE(P_COMMAND),
    [H_CONTROL - 1] = VALUE(0x2A4C, A_COMMAND | A_SECURE),
    [H_PROTOCOL_DECL - 1] = DECLARE(P_READ | P_COMMAND),
    [H_PROTOCOL - 1] = VALUE(0x2A4E, A_READ | A_COMMAND | A_SECURE),
    [H_KEYBOARD_DECL - 1] = DECLARE(P_READ | P_NOTIFY),
    [H_KEYBOARD - 1] = VALUE(0x2A4D, A_READ | A_SECURE),
    [H_KEYBOARD_CCCD - 1] = CCCD(CCCD_KEYBOARD, A_SECURE),
    [H_KEYBOARD_REF - 1] = REFERENCE(1, 1),
    [H_MOUSE_DECL - 1] = DECLARE(P_READ | P_NOTIFY),
    [H_MOUSE - 1] = VALUE(0x2A4D, A_READ | A_SECURE),
    [H_MOUSE_CCCD - 1] = CCCD(CCCD_MOUSE, A_SECURE),
    [H_MOUSE_REF - 1] = REFERENCE(2, 1),
    [H_MEDIA_DECL - 1] = DECLARE(P_READ | P_NOTIFY),
    [H_MEDIA - 1] = VALUE(0x2A4D, A_READ | A_SECURE),
    [H_MEDIA_CCCD - 1] = CCCD(CCCD_MEDIA, A_SECURE),
    [H_MEDIA_REF - 1] = REFERENCE(3, 1),
    [H_LEDS_DECL - 1] = DECLARE(P_READ | P_WRITE | P_COMMAND),
    [H_LEDS - 1] = VALUE(0x2A4D, A_READ | A_WRITE | A_COMMAND | A_SECURE),
    [H_LEDS_REF - 1] = REFERENCE(1, 2),
};

/* The release's report map, byte for byte: keyboard (ID 1: modifiers,
 * reserved, six keys), mouse (ID 2: three buttons, X, Y, wheel) and media
 * keys (ID 3: one 16-bit consumer usage). 124 octets. */
const uint8_t ble_report_map[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00,
    0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x06,
    0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0, 0x05, 0x01, 0x09,
    0x02, 0xA1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15,
    0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01, 0x05,
    0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03, 0x81,
    0x06, 0xC0, 0xC0, 0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x03, 0x15, 0x00, 0x26, 0xFF, 0x03,
    0x19, 0x00, 0x2A, 0xFF, 0x03, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xC0,
};
const uint16_t ble_report_map_size = sizeof ble_report_map;

/* The declaration values that enter the hash: services, characteristic
 * declarations, handle and type of each CCCD (Part G 7.3.1). */
static unsigned hashed(uint16_t handle, uint8_t *out)
{
    const ble_attribute_t *a = &ble_attributes[handle - 1];
    unsigned n = 0;
    if (a->type != 0x2800 && a->type != 0x2803 && a->type != 0x2902)
        return 0;
    out[n++] = (uint8_t)handle;
    out[n++] = (uint8_t)(handle >> 8);
    out[n++] = (uint8_t)a->type;
    out[n++] = (uint8_t)(a->type >> 8);
    if (a->type == 0x2800) {
        out[n++] = (uint8_t)a->data;
        out[n++] = (uint8_t)(a->data >> 8);
    } else if (a->type == 0x2803) {
        uint16_t uuid = ble_attributes[handle].type;
        out[n++] = (uint8_t)a->data;
        out[n++] = (uint8_t)(handle + 1);
        out[n++] = (uint8_t)((handle + 1) >> 8);
        out[n++] = (uint8_t)uuid;
        out[n++] = (uint8_t)(uuid >> 8);
    }
    return n;
}

void ble_gatt_hash(uint8_t hash[16])
{
    uint8_t message[H_LAST * 9];
    unsigned n = 0;
    for (uint16_t h = 1; h <= H_LAST; ++h)
        n += hashed(h, message + n);
    uint8_t key[16] = {0}, mac[16];
    ble_cmac(key, message, n, mac);
    /* Sent like every other 128-bit value: least significant octet first. */
    for (unsigned i = 0; i < 16; ++i)
        hash[i] = mac[15 - i];
}
