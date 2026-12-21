/* Shared between the files of the host. Not an interface. */
#pragma once
#include "host.h"

enum {
    CID_ATT = 0x0004,
    CID_SIGNAL = 0x0005,
    CID_SMP = 0x0006,
    ATT_DEFAULT_MTU = 23,
};

/* Bond flags. */
enum {
    BLE_BOND_SECURE = 1,        /* LE Secure Connections key. */
    BLE_BOND_AUTHENTICATED = 2, /* Made with the passkey. */
    BLE_BOND_IRK = 4,
    BLE_BOND_CSRK = 8,
};

/* Client characteristic configuration descriptors, two bits each. */
enum { CCCD_CHANGED, CCCD_BATTERY, CCCD_KEYBOARD, CCCD_MOUSE, CCCD_MEDIA, CCCDS };

/* Attribute handles, fixed at compile time. */
enum {
    H_GAP = 1, H_NAME_DECL, H_NAME, H_APPEARANCE_DECL, H_APPEARANCE, H_PPCP_DECL, H_PPCP,
    H_GATT, H_CHANGED_DECL, H_CHANGED, H_CHANGED_CCCD, H_HASH_DECL, H_HASH,
    H_DIS, H_PNP_DECL, H_PNP,
    H_BAS, H_BATTERY_DECL, H_BATTERY, H_BATTERY_CCCD,
    H_HID, H_INFO_DECL, H_INFO, H_MAP_DECL, H_MAP, H_CONTROL_DECL, H_CONTROL,
    H_PROTOCOL_DECL, H_PROTOCOL,
    H_KEYBOARD_DECL, H_KEYBOARD, H_KEYBOARD_CCCD, H_KEYBOARD_REF,
    H_MOUSE_DECL, H_MOUSE, H_MOUSE_CCCD, H_MOUSE_REF,
    H_MEDIA_DECL, H_MEDIA, H_MEDIA_CCCD, H_MEDIA_REF,
    H_LEDS_DECL, H_LEDS, H_LEDS_REF,
    H_LAST = H_LEDS_REF,
};

/* Attribute permissions. SECURE needs an encrypted link with an
 * authenticated 128-bit key. */
enum { A_READ = 1, A_WRITE = 2, A_COMMAND = 4, A_SECURE = 8 };

typedef struct {
    uint16_t type; /* 16-bit UUID */
    uint16_t data; /* Service UUID, characteristic properties, or a value detail. */
    uint8_t access;
} ble_attribute_t;

extern const ble_attribute_t ble_attributes[H_LAST];
extern const uint8_t ble_report_map[];
extern const uint16_t ble_report_map_size;

/* ATT error codes (Vol 3 Part F 3.4.1.1). */
enum {
    ATT_INVALID_HANDLE = 0x01,
    ATT_READ_NOT_PERMITTED = 0x02,
    ATT_WRITE_NOT_PERMITTED = 0x03,
    ATT_INVALID_PDU = 0x04,
    ATT_AUTHENTICATION = 0x05,
    ATT_NOT_SUPPORTED = 0x06,
    ATT_INVALID_OFFSET = 0x07,
    ATT_NOT_FOUND = 0x0A,
    ATT_KEY_SIZE = 0x0C,
    ATT_LENGTH = 0x0D,
    ATT_ENCRYPTION = 0x0F,
    ATT_GROUP_TYPE = 0x10,
    ATT_VALUE_NOT_ALLOWED = 0x13,
};

/* host.c */
uint32_t ble_now(const ble_host_t *host);
bool ble_random(ble_host_t *host, uint8_t *out, unsigned size);
void ble_changed(ble_host_t *host);
void ble_disconnect(ble_host_t *host, uint8_t reason);
bool ble_save(ble_host_t *host);
void ble_set_cccd(ble_host_t *host, unsigned index, uint16_t value);
uint16_t ble_get_cccd(const ble_host_t *host, unsigned index);
void ble_pairing_done(ble_host_t *host);
void ble_pairing_failed(ble_host_t *host);
void ble_output(ble_host_t *host, uint16_t handle, const uint8_t *data, uint16_t size);

/* l2cap.c */
bool ble_l2cap_send(ble_host_t *host, uint16_t cid, const uint8_t *data, uint16_t size);
unsigned ble_l2cap_room(const ble_host_t *host);
void ble_l2cap_flush(ble_host_t *host);
void ble_l2cap_reset(ble_host_t *host);
void ble_l2cap_completed(ble_host_t *host, uint16_t count);
void ble_l2cap_receive(ble_host_t *host, uint8_t boundary, const uint8_t *data, uint16_t size);
bool ble_l2cap_update(ble_host_t *host, const ble_parameters_t *parameters);

/* att.c */
void ble_att_receive(ble_host_t *host, const uint8_t *pdu, uint16_t size);
bool ble_att_notify(ble_host_t *host, uint16_t handle, const uint8_t *value, uint16_t size,
                    bool indicate);
uint8_t ble_att_access(const ble_host_t *host, uint8_t access);
void ble_gatt_hash(uint8_t hash[16]);

/* smp.c */
void ble_smp_receive(ble_host_t *host, const uint8_t *pdu, uint16_t size);
void ble_smp_security_request(ble_host_t *host);
const uint8_t *ble_smp_ltk(ble_host_t *host, const uint8_t rand[8], uint16_t ediv, bool *pairing);
void ble_smp_encrypted(ble_host_t *host, bool ok);
void ble_smp_reset(ble_host_t *host);
bool ble_smp_busy(const ble_host_t *host);
uint32_t ble_smp_poll(ble_host_t *host);
