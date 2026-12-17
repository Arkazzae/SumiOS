/* Bluetooth LE as a keyboard, a mouse and media keys: one peripheral with HID over GATT.
 *
 * NimBLE keeps bonds in RAM. They are kept in the settings partition here as one record, because
 * its own storage wants a partition that SumiOS does not have. */
#include <string.h>

#include "esp_random.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "store/config/ble_store_config.h"
#include "task.h"

void ble_store_config_init(void);
void ble_store_config_deinit(void);

enum { CCCDS = 12, FORMAT = 1, APPEARANCE_KEYBOARD = 0x03C1, NONE = 0xFFFF };

typedef struct {
    uint8_t format, peers, ours, cccds;
    struct ble_store_value_sec peer[BT_DEVICES_MAX], our[BT_DEVICES_MAX];
    struct ble_store_value_cccd cccd[CCCDS];
} bonds_t;

/* Three reports: keyboard (modifiers, reserved, six keys), mouse (three buttons, x, y, wheel) and
 * media keys (one 16-bit usage). 119 bytes. */
static const uint8_t REPORT_MAP[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00,
    0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x06,
    0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0, 0x05, 0x01, 0x09,
    0x02, 0xA1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15,
    0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01, 0x05,
    0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03, 0x81,
    0x06, 0xC0, 0xC0, 0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x03, 0x15, 0x00, 0x26, 0xFF, 0x03,
    0x19, 0x00, 0x2A, 0xFF, 0x03, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xC0,
};
static const uint8_t SIZES[] = {8, 4, 2};
static const uint8_t HID_INFORMATION[] = {0x11, 0x01, 0x00, 0x02}; /* HID 1.11, can wake */
static const uint8_t PNP_ID[] = {0x02, 0, 0, 0, 0, 0, 1};

static bonds_t bonds;
static nvs_handle_t store;
/* Bonds change only while pairing, while loading the record and while the owner forgets one.
 * pairing is written only by the radio task, code and conn by it and by NimBLE's host task, always
 * under radio_lock. The host task reads pairing without the lock where a stale value does no harm,
 * and shows a code only after checking pairing under the lock. coded belongs to the host task. */
static bool keep, allowed, on, pairing, failed, full, loading, forgetting;
static bool coded; /* The code was shown on this connection. */
static uint8_t holders, reason, battery = 100;
static int8_t device = -1; /* The paired device at the other end. */
static int32_t code = -1;
static uint16_t conn = NONE, handles[3];
static uint32_t version = 1;

static void changed(void)
{
    version++;
    radio_changed();
}

static int access(uint16_t handle, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    const uint8_t *data;
    size_t size;
    switch ((uintptr_t)arg) {
    case 0:
        data = REPORT_MAP, size = sizeof REPORT_MAP;
        break;
    case 1:
        data = HID_INFORMATION, size = sizeof HID_INFORMATION;
        break;
    case 2:
        data = PNP_ID, size = sizeof PNP_ID;
        break;
    case 3:
        data = &battery, size = 1;
        break;
    case 4: /* The control point: suspend and resume change nothing here. */
        return 0;
    default: { /* An input report read without a change: all keys up. */
        static const uint8_t zeros[8];
        data = zeros, size = SIZES[(uintptr_t)arg - 5];
    }
    }
    return os_mbuf_append(ctxt->om, data, size) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
}

static int reference(uint16_t handle, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    uint8_t id_and_input[2] = {(uint8_t)(uintptr_t)arg, 1};
    return os_mbuf_append(ctxt->om, id_and_input, 2) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
}

#define SAFE    (BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN)
#define UUID(u) BLE_UUID16_DECLARE(u)
#define REPORT(i)                                                                                  \
    {                                                                                              \
        .uuid = UUID(0x2A4D), .access_cb = access, .arg = (void *)(5 + i),                         \
        .flags = SAFE | BLE_GATT_CHR_F_NOTIFY, .val_handle = &handles[i],                          \
        .descriptors = (struct ble_gatt_dsc_def[])                                                 \
        {                                                                                          \
            {.uuid = UUID(0x2908),                                                                 \
             .att_flags = BLE_ATT_F_READ | BLE_ATT_F_READ_ENC,                                     \
             .access_cb = reference,                                                               \
             .arg = (void *)(1 + i)},                                                              \
            {                                                                                      \
                0                                                                                  \
            }                                                                                      \
        }                                                                                          \
    }

static const struct ble_gatt_svc_def SERVICES[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY,
     .uuid = UUID(0x1812),
     .characteristics =
         (struct ble_gatt_chr_def[]){
             {.uuid = UUID(0x2A4B), .access_cb = access, .arg = (void *)0, .flags = SAFE},
             {.uuid = UUID(0x2A4A), .access_cb = access, .arg = (void *)1, .flags = SAFE},
             {.uuid = UUID(0x2A4C),
              .access_cb = access,
              .arg = (void *)4,
              .flags = BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC},
             REPORT(0),
             REPORT(1),
             REPORT(2),
             {0}}},
    {.type = BLE_GATT_SVC_TYPE_PRIMARY,
     .uuid = UUID(0x180A),
     .characteristics = (struct ble_gatt_chr_def[]){{.uuid = UUID(0x2A50),
                                                     .access_cb = access,
                                                     .arg = (void *)2,
                                                     .flags = BLE_GATT_CHR_F_READ},
                                                    {0}}},
    {.type = BLE_GATT_SVC_TYPE_PRIMARY,
     .uuid = UUID(0x180F),
     .characteristics = (struct ble_gatt_chr_def[]){{.uuid = UUID(0x2A19),
                                                     .access_cb = access,
                                                     .arg = (void *)3,
                                                     .flags = BLE_GATT_CHR_F_READ},
                                                    {0}}},
    {0},
};

static int collect(int type, union ble_store_value *v, void *arg)
{
    if (type == BLE_STORE_OBJ_TYPE_PEER_SEC && bonds.peers < BT_DEVICES_MAX)
        bonds.peer[bonds.peers++] = v->sec;
    else if (type == BLE_STORE_OBJ_TYPE_OUR_SEC && bonds.ours < BT_DEVICES_MAX)
        bonds.our[bonds.ours++] = v->sec;
    else if (type == BLE_STORE_OBJ_TYPE_CCCD && bonds.cccds < CCCDS)
        bonds.cccd[bonds.cccds++] = v->cccd;
    return 0;
}

/* Copies NimBLE's bonds into the record, and the record into flash. */
static void save(void)
{
    radio_lock();
    memset(&bonds, 0, sizeof bonds);
    bonds.format = FORMAT;
    ble_store_iterate(BLE_STORE_OBJ_TYPE_PEER_SEC, collect, NULL);
    ble_store_iterate(BLE_STORE_OBJ_TYPE_OUR_SEC, collect, NULL);
    ble_store_iterate(BLE_STORE_OBJ_TYPE_CCCD, collect, NULL);
    changed();
    radio_unlock();
    if (keep) {
        nvs_set_blob(store, "bonds", &bonds, sizeof bonds);
        nvs_commit(store);
    }
}

static int8_t paired(const ble_addr_t *peer);

/* Outside pairing, a device that is not paired cannot change the bonds: it is sent away when it
 * connects, and what it would write is refused here. */
static int written(int type, const union ble_store_value *v)
{
    bool ours = type == BLE_STORE_OBJ_TYPE_CCCD && paired(&v->cccd.peer_addr) >= 0;
    if (!pairing && !loading && !ours)
        return BLE_HS_EREJECT;
    int rc = ble_store_config_write(type, v);
    if (!rc && !loading)
        save();
    return rc;
}

static int deleted(int type, const union ble_store_key *k)
{
    if (!pairing && !forgetting)
        return BLE_HS_EREJECT;
    int rc = ble_store_config_delete(type, k);
    if (!rc)
        save();
    return rc;
}

/* A full store never makes room by dropping a device: pairing is refused when four are paired. */
static int no_room(struct ble_store_status_event *e, void *arg)
{
    return BLE_HS_ESTORE_CAP;
}

static int event(struct ble_gap_event *e, void *arg);

static void advertise(void)
{
    struct ble_hs_adv_fields fields = {
        .flags = (pairing ? BLE_HS_ADV_F_DISC_GEN : 0) | BLE_HS_ADV_F_BREDR_UNSUP,
        .appearance = APPEARANCE_KEYBOARD,
        .appearance_is_present = 1,
        .uuids16 = (ble_uuid16_t[]){BLE_UUID16_INIT(0x1812)},
        .num_uuids16 = 1,
        .uuids16_is_complete = 1,
        .name = (const uint8_t *)"Cardputer",
        .name_len = 9,
        .name_is_complete = 1,
    };
    struct ble_gap_adv_params how = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = pairing ? BLE_GAP_DISC_MODE_GEN : BLE_GAP_DISC_MODE_NON,
    };
    ble_gap_adv_stop();
    if (conn == NONE && ble_gap_adv_set_fields(&fields) == 0)
        ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER, &how, event, NULL);
}

static int8_t paired(const ble_addr_t *peer)
{
    for (int i = 0; i < bonds.peers; i++)
        if (ble_addr_cmp(&bonds.peer[i].peer_addr, peer) == 0)
            return (int8_t)i;
    return -1;
}

static int event(struct ble_gap_event *e, void *arg)
{
    struct ble_gap_conn_desc d;
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT:
        coded = false;
        if (e->connect.status) {
            advertise();
        } else if (!pairing &&
                   (ble_gap_conn_find(e->connect.conn_handle, &d) || paired(&d.peer_id_addr) < 0)) {
            ble_gap_terminate(e->connect.conn_handle, BLE_ERR_AUTH_FAIL);
        } else {
            ble_gap_security_initiate(e->connect.conn_handle);
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        radio_lock();
        conn = NONE;
        device = -1;
        if (pairing)
            code = -1; /* It no longer works. */
        changed();
        radio_unlock();
        coded = false;
        advertise();
        return 0;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        return 0;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (ble_gap_conn_find(e->enc_change.conn_handle, &d))
            return 0;
        /* Only a bond made with the code from the screen may type. */
        if (e->enc_change.status || !d.sec_state.authenticated || !d.sec_state.bonded) {
            if (pairing && d.sec_state.bonded && !d.sec_state.authenticated)
                ble_store_util_delete_peer(&d.peer_id_addr);
            ble_gap_terminate(e->enc_change.conn_handle, BLE_ERR_AUTH_FAIL);
            return 0;
        }
        /* While pairing, a device back with its old bond is sent away and pairing goes on. */
        radio_lock();
        bool now_paired = pairing && coded, old = pairing && !coded;
        if (!old) {
            conn = e->enc_change.conn_handle;
            device = paired(&d.peer_id_addr);
            changed();
        }
        radio_unlock();
        if (old)
            ble_gap_terminate(e->enc_change.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        if (now_paired)
            radio_post(&(radio_event_t){.type = BT_STOP_PAIRING});
        return 0;
    case BLE_GAP_EVENT_PASSKEY_ACTION: {
        struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = esp_random() % 1000000};
        radio_lock();
        coded = pairing && e->passkey.params.action == BLE_SM_IOACT_DISP;
        if (coded) {
            code = (int32_t)io.passkey;
            changed();
        }
        radio_unlock();
        if (coded)
            ble_sm_inject_io(e->passkey.conn_handle, &io);
        else
            ble_gap_terminate(e->passkey.conn_handle, BLE_ERR_AUTH_FAIL);
        return 0;
    }
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        if (!pairing)
            return BLE_GAP_REPEAT_PAIRING_IGNORE;
        if (ble_gap_conn_find(e->repeat_pairing.conn_handle, &d) == 0)
            ble_store_util_delete_peer(&d.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    default:
        return 0;
    }
}

static void host(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static bool start(void)
{
    if (!radio_room(NEED_BT) || nimble_port_init() != ESP_OK)
        return false;
    ble_hs_cfg.sync_cb = advertise;
    ble_hs_cfg.store_status_cb = no_room;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_bonding = ble_hs_cfg.sm_mitm = ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = ble_hs_cfg.sm_their_key_dist =
        BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("Cardputer");
    ble_svc_gap_device_appearance_set(APPEARANCE_KEYBOARD);
    if (ble_gatts_count_cfg(SERVICES) || ble_gatts_add_svcs(SERVICES)) {
        nimble_port_deinit();
        return false;
    }
    ble_store_config_init();
    ble_hs_cfg.store_write_cb = written;
    ble_hs_cfg.store_delete_cb = deleted;
    loading = true;
    for (int i = 0; i < bonds.peers; i++)
        ble_store_write_peer_sec(&bonds.peer[i]);
    for (int i = 0; i < bonds.ours; i++)
        ble_store_write_our_sec(&bonds.our[i]);
    for (int i = 0; i < bonds.cccds; i++)
        ble_store_write_cccd(&bonds.cccd[i]);
    loading = false;
    nimble_port_freertos_init(host);
    return true;
}

static void stop(void)
{
    nimble_port_stop();
    nimble_port_deinit();
    ble_store_config_deinit();
    radio_lock();
    conn = NONE;
    device = -1;
    radio_unlock();
}

static void forget(int i)
{
    if (i < 0 || i >= bonds.peers)
        return;
    ble_addr_t peer = bonds.peer[i].peer_addr;
    if (on) {
        forgetting = true;
        ble_gap_unpair(&peer);
        forgetting = false;
        return;
    }
    /* Off, the record is all there is. It is compacted in place to keep the task's stack small. */
    radio_lock();
    int n = 0;
    for (int k = 0; k < bonds.peers; k++)
        if (ble_addr_cmp(&bonds.peer[k].peer_addr, &peer))
            bonds.peer[n++] = bonds.peer[k];
    memset(&bonds.peer[n], 0, (size_t)(bonds.peers - n) * sizeof bonds.peer[0]);
    bonds.peers = (uint8_t)n;
    n = 0;
    for (int k = 0; k < bonds.ours; k++)
        if (ble_addr_cmp(&bonds.our[k].peer_addr, &peer))
            bonds.our[n++] = bonds.our[k];
    memset(&bonds.our[n], 0, (size_t)(bonds.ours - n) * sizeof bonds.our[0]);
    bonds.ours = (uint8_t)n;
    n = 0;
    for (int k = 0; k < bonds.cccds; k++)
        if (ble_addr_cmp(&bonds.cccd[k].peer_addr, &peer))
            bonds.cccd[n++] = bonds.cccd[k];
    memset(&bonds.cccd[n], 0, (size_t)(bonds.cccds - n) * sizeof bonds.cccd[0]);
    bonds.cccds = (uint8_t)n;
    changed();
    radio_unlock();
    if (keep) {
        nvs_set_blob(store, "bonds", &bonds, sizeof bonds);
        nvs_commit(store);
    }
}

void bt_handle(const radio_event_t *e)
{
    bool was_pairing = pairing;
    switch (e->type) {
    case BT_HOLD:
        holders++;
        failed = full = false;
        break;
    case BT_RELEASE:
        holders -= holders > 0;
        break;
    case BT_ALLOW:
        allowed = e->value;
        failed = false;
        break;
    case BT_PAIR:
        full = bonds.peers >= BT_DEVICES_MAX;
        radio_lock();
        pairing = !full;
        radio_unlock();
        failed = false;
        break;
    case BT_STOP_PAIRING:
        radio_lock();
        pairing = false;
        radio_unlock();
        break;
    case BT_FORGET:
        forget(e->value);
        full = false;
        break;
    }
    bool want = allowed && (holders || pairing) && !failed;
    radio_lock();
    if (!pairing)
        code = -1;
    if (!allowed && (holders || pairing)) {
        failed = true;
        reason = RADIO_NOT_ALLOWED;
    }
    radio_unlock();
    if (want && !on) {
        on = start();
        if (!on) {
            failed = true;
            reason = RADIO_NO_MEMORY;
        }
    } else if (!want && on) {
        stop();
        on = false;
    } else if (on && pairing != was_pairing) {
        /* There is one connection: pairing ends the current one, and its end advertises. */
        radio_lock();
        uint16_t current = conn;
        radio_unlock();
        if (pairing && current != NONE)
            ble_gap_terminate(current, BLE_ERR_REM_USER_CONN_TERM);
        else
            advertise();
    }
    radio_lock();
    if (!on)
        pairing = false;
    changed();
    radio_unlock();
}

void bt_begin(bool allow, bool keep_in_flash)
{
    allowed = allow;
    size_t size = sizeof bonds;
    keep = keep_in_flash &&
           nvs_open_from_partition(RADIO_PARTITION, "bluetooth", NVS_READWRITE, &store) == ESP_OK;
    if (!keep || nvs_get_blob(store, "bonds", &bonds, &size) != ESP_OK || size != sizeof bonds ||
        bonds.format != FORMAT || bonds.peers > BT_DEVICES_MAX || bonds.ours > BT_DEVICES_MAX ||
        bonds.cccds > CCCDS)
        memset(&bonds, 0, sizeof bonds);
}

static void request(uint8_t type, int value)
{
    radio_post(&(radio_event_t){.type = type, .value = (uint8_t)value});
}

bool bt_facts(bt_facts_t *out)
{
    radio_lock();
    bool fresh = out->version != version;
    if (fresh) {
        *out = (bt_facts_t){
            .version = version,
            .state = failed         ? RADIO_FAILED
                     : !on          ? RADIO_OFF
                     : conn == NONE ? RADIO_SEARCHING
                                    : RADIO_ONLINE,
            .reason = failed ? reason
                      : full ? RADIO_FULL
                             : 0,
            .count = bonds.peers,
            .connected = device,
            .pairing = pairing,
            .code = code,
        };
    }
    radio_unlock();
    return fresh;
}

void bt_hold(void)
{
    request(BT_HOLD, 0);
}

void bt_release(void)
{
    request(BT_RELEASE, 0);
}

void bt_allow(bool allow)
{
    request(BT_ALLOW, allow);
}

void bt_pair(void)
{
    request(BT_PAIR, 0);
}

void bt_stop_pairing(void)
{
    request(BT_STOP_PAIRING, 0);
}

void bt_forget(int device)
{
    request(BT_FORGET, device);
}

void bt_battery(uint8_t percent)
{
    battery = percent > 100 ? 100 : percent;
}

bool bt_send(uint8_t report, const uint8_t *bytes, size_t size)
{
    if (report < 1 || report > 3 || size != SIZES[report - 1] || conn == NONE)
        return false;
    struct os_mbuf *om = ble_hs_mbuf_from_flat(bytes, (uint16_t)size);
    return om && ble_gatts_notify_custom(conn, handles[report - 1], om) == 0;
}
