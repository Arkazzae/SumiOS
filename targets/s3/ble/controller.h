/* The boundary between the host and a Bluetooth LE controller. It follows
 * the LE subset of HCI (Core Specification Vol 4 Part E) as C calls, not
 * as a serial transport: commands are function pointers that complete
 * before they return, and the controller reports events and received ACL
 * data by calling ble_controller_event() and ble_controller_acl().
 *
 * Everything runs on one task. A controller must not call back into the
 * host from inside one of these functions.
 *
 * Byte order is HCI's: addresses and keys least significant octet first. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct ble_host ble_host_t;

/* ACL packet boundary flags (Vol 4 Part E 5.4.2). */
enum {
    BLE_ACL_FIRST = 0x0, /* Host to controller: first fragment, non-flushable. */
    BLE_ACL_CONTINUE = 0x1,
    BLE_ACL_FIRST_FLUSHABLE = 0x2, /* Controller to host: first fragment. */
};

/* LE Set Advertising Parameters (7.8.5). Intervals in 0.625 ms units. */
typedef struct {
    uint16_t interval_min, interval_max;
    uint8_t type;         /* 0 connectable undirected (ADV_IND). */
    uint8_t own_type;     /* 0 public, 1 random: our static address. */
    uint8_t channel_map;  /* 0x07: channels 37, 38 and 39. */
    uint8_t filter;       /* 0: any scanner and any initiator. */
} ble_advertising_t;

/* Connection parameters in HCI units: interval 1.25 ms, timeout 10 ms. */
typedef struct {
    uint16_t interval_min, interval_max, latency, timeout;
} ble_parameters_t;

typedef struct {
    void *context;
    /* LE Read Buffer Size (7.8.2): the longest ACL payload the controller
     * takes in one packet (at least 27) and how many it can hold. */
    uint16_t acl_size;
    uint8_t acl_count;

    /* Required. */
    /* Queue one ACL packet (5.4.2). The host never has more than
     * acl_count packets outstanding and never sends more than acl_size
     * octets. False drops the packet; the host then ends the link. */
    bool (*acl_send)(void *context, uint16_t handle, uint8_t boundary, const uint8_t *data,
                     uint16_t size);
    /* LE Set Random Address (7.8.4): our static identity address. */
    bool (*set_random_address)(void *context, const uint8_t address[6]);
    bool (*set_advertising_parameters)(void *context, const ble_advertising_t *parameters);
    /* LE Set Advertising Data (7.8.7) and Scan Response Data (7.8.8),
     * at most 31 octets each. */
    bool (*set_advertising_data)(void *context, const uint8_t *data, uint8_t size);
    bool (*set_scan_response)(void *context, const uint8_t *data, uint8_t size);
    /* LE Set Advertising Enable (7.8.9). A connection ends advertising in
     * the controller, as HCI specifies; the host enables it again. */
    bool (*set_advertising_enable)(void *context, bool enable);
    /* LE Long Term Key Request Reply (7.8.25) with the key, or the
     * negative reply (7.8.26) when ltk is NULL. */
    bool (*ltk_reply)(void *context, uint16_t handle, const uint8_t *ltk);
    /* Disconnect (7.1.6). A Disconnection Complete event follows. */
    bool (*disconnect)(void *context, uint16_t handle, uint8_t reason);

    /* Optional: leave NULL when the controller lacks them. */
    /* LE Connection Update (7.8.18). As a peripheral this runs the link
     * layer's Connection Parameters Request procedure. A Connection Update
     * Complete event reports the result. Without it, or when the event
     * reports a failure, the host asks over the L2CAP signaling channel. */
    bool (*connection_update)(void *context, uint16_t handle, const ble_parameters_t *parameters);
    /* LE Add Device To Resolving List (7.8.38), LE Clear Resolving List
     * (7.8.40) and LE Set Address Resolution Enable (7.8.44). The host
     * also resolves addresses in software, so these only save work. */
    bool (*resolving_list_add)(void *context, uint8_t type, const uint8_t address[6],
                               const uint8_t peer_irk[16], const uint8_t local_irk[16]);
    bool (*resolving_list_clear)(void *context);
    bool (*address_resolution)(void *context, bool enable);
    /* LE Set Data Length (7.8.33). */
    bool (*set_data_length)(void *context, uint16_t handle, uint16_t octets, uint16_t time);
} ble_controller_t;

typedef enum {
    BLE_EVENT_CONNECTED = 1,   /* LE (Enhanced) Connection Complete, 7.7.65.1 and .10 */
    BLE_EVENT_DISCONNECTED,    /* Disconnection Complete, 7.7.5 */
    BLE_EVENT_LTK_REQUEST,     /* LE Long Term Key Request, 7.7.65.5 */
    BLE_EVENT_ENCRYPTION,      /* Encryption Change, 7.7.8, and Key Refresh Complete, 7.7.39 */
    BLE_EVENT_ADVERTISING_REPORT, /* LE Advertising Report, 7.7.65.2 */
    BLE_EVENT_COMPLETED,       /* Number Of Completed Packets, 7.7.19 */
    BLE_EVENT_UPDATED,         /* LE Connection Update Complete, 7.7.65.3 */
    BLE_EVENT_DATA_LENGTH,     /* LE Data Length Change, 7.7.65.7 */
} ble_event_type_t;

typedef struct {
    uint8_t type, status; /* HCI status, 0 for success. */
    uint16_t handle;
    union {
        struct {
            uint8_t role;         /* 0 central, 1 peripheral (us). */
            uint8_t peer_type;    /* As sent over the air: 0 public, 1 random. */
            uint8_t peer[6];
            /* Set when the controller resolved the peer's address from its
             * resolving list: identity is the bonded identity address. */
            bool resolved;
            uint8_t identity_type, identity[6];
            uint16_t interval, latency, timeout;
        } connected;
        struct {
            uint8_t reason;
        } disconnected;
        struct {
            uint8_t rand[8];
            uint16_t ediv;
        } ltk_request;
        struct {
            bool enabled;
            bool refresh; /* Key Refresh Complete rather than Encryption Change. */
            uint8_t key_size; /* From Read Encryption Key Size, 16 if unknown. */
        } encryption;
        struct {
            uint16_t count;
        } completed;
        struct {
            uint16_t interval, latency, timeout;
        } updated;
        struct {
            uint16_t tx_octets, rx_octets;
        } data_length;
    };
} ble_event_t;

void ble_controller_event(ble_host_t *host, const ble_event_t *event);
/* One received ACL packet. boundary is BLE_ACL_FIRST_FLUSHABLE (or
 * BLE_ACL_FIRST) for the start of an L2CAP PDU, BLE_ACL_CONTINUE after. */
void ble_controller_acl(ble_host_t *host, uint16_t handle, uint8_t boundary, const uint8_t *data,
                        uint16_t size);
