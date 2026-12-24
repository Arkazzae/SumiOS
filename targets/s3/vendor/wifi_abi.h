/* What Espressif's closed Wi-Fi library for the ESP32-S3 expects in memory:
 * the table of functions it calls for tasks, queues, timers and memory, and
 * the few structures of its interface that we fill in. Written for ESP-IDF
 * 6.1.1. vendor/abi_check.c compares every size and place with Espressif's
 * own headers whenever the library is built in, so a new version of the
 * library cannot change them unseen. */
#pragma once
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    WA_OSI_VERSION = 9,
    WA_INIT_MAGIC = 0x1f2f3f4f,
    WA_FOREVER = -1,                    /* as uint32_t: a wait without an end */
    WA_OK = 0, WA_FAIL = -1,
    WA_NO_MEMORY = 0x101, WA_BAD_ARGUMENT = 0x102,
    WA_NVS_CLOSED = 0x1101,
    WA_FEATURE_WPA3 = 1,
};
#define WA_OSI_MAGIC ((int32_t)0xdeadbeaf)

typedef struct {
    int32_t version;
    bool (*env_is_chip)(void);
    void (*set_intr)(int32_t cpu, uint32_t source, uint32_t number, int32_t priority);
    void (*clear_intr)(uint32_t source, uint32_t number);
    void (*set_isr)(int32_t number, void *fn, void *arg);
    void (*ints_on)(uint32_t mask);
    void (*ints_off)(uint32_t mask);
    bool (*is_from_isr)(void);
    void *(*spin_lock_create)(void);
    void (*spin_lock_delete)(void *lock);
    uint32_t (*wifi_int_disable)(void *mux);
    void (*wifi_int_restore)(void *mux, uint32_t old);
    void (*task_yield_from_isr)(void);
    void *(*semphr_create)(uint32_t max, uint32_t init);
    void (*semphr_delete)(void *s);
    int32_t (*semphr_take)(void *s, uint32_t ticks);
    int32_t (*semphr_give)(void *s);
    void *(*wifi_thread_semphr_get)(void);
    void *(*mutex_create)(void);
    void *(*recursive_mutex_create)(void);
    void (*mutex_delete)(void *m);
    int32_t (*mutex_lock)(void *m);
    int32_t (*mutex_unlock)(void *m);
    void *(*queue_create)(uint32_t room, uint32_t item);
    void (*queue_delete)(void *q);
    int32_t (*queue_send)(void *q, void *item, uint32_t ticks);
    int32_t (*queue_send_from_isr)(void *q, void *item, void *woken);
    int32_t (*queue_send_to_back)(void *q, void *item, uint32_t ticks);
    int32_t (*queue_send_to_front)(void *q, void *item, uint32_t ticks);
    int32_t (*queue_recv)(void *q, void *item, uint32_t ticks);
    uint32_t (*queue_msg_waiting)(void *q);
    void *(*event_group_create)(void);
    void (*event_group_delete)(void *e);
    uint32_t (*event_group_set_bits)(void *e, uint32_t bits);
    uint32_t (*event_group_clear_bits)(void *e, uint32_t bits);
    uint32_t (*event_group_wait_bits)(void *e, uint32_t bits, int clear, int all, uint32_t ticks);
    int32_t (*task_create_pinned_to_core)(void *fn, const char *name, uint32_t stack, void *arg,
                                          uint32_t priority, void *handle, uint32_t core);
    int32_t (*task_create)(void *fn, const char *name, uint32_t stack, void *arg,
                           uint32_t priority, void *handle);
    void (*task_delete)(void *task);
    void (*task_delay)(uint32_t ticks);
    int32_t (*task_ms_to_tick)(uint32_t ms);
    void *(*task_get_current_task)(void);
    int32_t (*task_get_max_priority)(void);
    void *(*malloc)(size_t size);
    void (*free)(void *p);
    int32_t (*event_post)(const char *base, int32_t id, void *data, size_t size, uint32_t ticks);
    uint32_t (*get_free_heap_size)(void);
    uint32_t (*rand)(void);
    void (*dport_stall_start)(void);
    void (*dport_stall_end)(void);
    void (*pm_sleep_lock_acquire)(void);
    void (*pm_sleep_lock_release)(void);
    void (*phy_disable)(void);
    void (*phy_enable)(void);
    int (*phy_update_country_info)(const char *country);
    int (*read_mac)(uint8_t *mac, unsigned type);
    void (*timer_arm)(void *t, uint32_t ms, bool repeat);
    void (*timer_disarm)(void *t);
    void (*timer_done)(void *t);
    void (*timer_setfn)(void *t, void *fn, void *arg);
    void (*timer_arm_us)(void *t, uint32_t us, bool repeat);
    void (*wifi_reset_mac)(void);
    void (*wifi_clock_enable)(void);
    void (*wifi_clock_disable)(void);
    void (*wifi_rtc_enable_iso)(void);
    void (*wifi_rtc_disable_iso)(void);
    int64_t (*esp_timer_get_time)(void);
    int (*nvs_set_i8)(uint32_t h, const char *key, int8_t v);
    int (*nvs_get_i8)(uint32_t h, const char *key, int8_t *v);
    int (*nvs_set_u8)(uint32_t h, const char *key, uint8_t v);
    int (*nvs_get_u8)(uint32_t h, const char *key, uint8_t *v);
    int (*nvs_set_u16)(uint32_t h, const char *key, uint16_t v);
    int (*nvs_get_u16)(uint32_t h, const char *key, uint16_t *v);
    int (*nvs_open)(const char *name, unsigned mode, uint32_t *h);
    void (*nvs_close)(uint32_t h);
    int (*nvs_commit)(uint32_t h);
    int (*nvs_set_blob)(uint32_t h, const char *key, const void *v, size_t n);
    int (*nvs_get_blob)(uint32_t h, const char *key, void *v, size_t *n);
    int (*nvs_erase_key)(uint32_t h, const char *key);
    int (*get_random)(uint8_t *to, size_t n);
    int (*get_time)(void *t);
    unsigned long (*random)(void);
    uint32_t (*slowclk_cal_get)(void);
    void (*log_write)(unsigned level, const char *tag, const char *format, ...);
    void (*log_writev)(unsigned level, const char *tag, const char *format, va_list args);
    uint32_t (*log_timestamp)(void);
    void *(*malloc_internal)(size_t size);
    void *(*realloc_internal)(void *p, size_t size);
    void *(*calloc_internal)(size_t n, size_t size);
    void *(*zalloc_internal)(size_t size);
    void *(*wifi_malloc)(size_t size);
    void *(*wifi_realloc)(void *p, size_t size);
    void *(*wifi_calloc)(size_t n, size_t size);
    void *(*wifi_zalloc)(size_t size);
    void *(*wifi_create_queue)(int room, int item);
    void (*wifi_delete_queue)(void *q);
    int (*coex_init)(void);
    void (*coex_deinit)(void);
    int (*coex_enable)(void);
    void (*coex_disable)(void);
    uint32_t (*coex_status_get)(void);
    void (*coex_condition_set)(uint32_t type, bool dissatisfy);
    int (*coex_wifi_request)(uint32_t event, uint32_t latency, uint32_t duration);
    int (*coex_wifi_release)(uint32_t event);
    int (*coex_wifi_channel_set)(uint8_t primary, uint8_t secondary);
    int (*coex_event_duration_get)(uint32_t event, uint32_t *duration);
    int (*coex_pti_get)(uint32_t event, uint8_t *pti);
    void (*coex_schm_status_bit_clear)(uint32_t type, uint32_t status);
    void (*coex_schm_status_bit_set)(uint32_t type, uint32_t status);
    int (*coex_schm_interval_set)(uint32_t interval);
    uint32_t (*coex_schm_interval_get)(void);
    uint8_t (*coex_schm_curr_period_get)(void);
    void *(*coex_schm_curr_phase_get)(void);
    int (*coex_schm_process_restart)(void);
    int (*coex_schm_register_cb)(int type, int (*cb)(int));
    int (*coex_register_start_cb)(int (*cb)(void));
    int (*coex_schm_flexible_period_set)(uint8_t period);
    uint8_t (*coex_schm_flexible_period_get)(void);
    void *(*coex_schm_get_phase_by_idx)(int i);
    int32_t magic;
} wa_osi_t;

/* esp_wifi_types_generic.h and esp_wifi.h */
enum { WA_MODE_NULL, WA_MODE_STA };
enum { WA_STORAGE_FLASH, WA_STORAGE_RAM };
enum { WA_EVENT_READY, WA_EVENT_SCAN_DONE, WA_EVENT_STA_START, WA_EVENT_STA_STOP };
enum { WA_SCAN_ACTIVE, WA_SCAN_PASSIVE };
enum { WA_AUTH_OPEN, WA_AUTH_WEP, WA_AUTH_WPA, WA_AUTH_WPA2, WA_AUTH_WPA_WPA2, WA_AUTH_WPA3 = 6, WA_AUTH_WPA2_WPA3 };
enum { WA_CIPHER_TKIP = 3, WA_CIPHER_CCMP, WA_CIPHER_TKIP_CCMP };

typedef struct {
    uint8_t *ssid, *bssid;
    uint8_t channel;
    bool show_hidden;
    uint32_t type;
    struct {
        uint32_t active_min, active_max, passive;   /* ms */
    } time;
    uint8_t home_dwell;
    struct {
        uint16_t ghz_2;
        uint32_t ghz_5;
    } channels;
    bool coex_background;
    uint8_t most;
} wa_scan_t;

typedef struct {
    uint8_t bssid[6];
    uint8_t ssid[33];
    uint8_t channel;
    uint32_t second;
    int8_t rssi;
    uint32_t auth, pairwise, group, antenna, phy;
    char country[3];                    /* zeros where it does not say */
    uint8_t rest[21];
} wa_ap_t;

typedef struct {
    wa_osi_t *osi;
    uint32_t crypto[13];                /* size, version, functions */
    int static_rx, dynamic_rx;
    int tx_type, static_tx, dynamic_tx;
    int mgmt_rx_type, mgmt_rx, cache_tx;
    int csi, ampdu_rx, ampdu_tx, amsdu_tx;
    int nvs, nano, rx_ba_window, core;
    int beacon_most, mgmt_short;
    uint64_t features;
    bool disconnected_pm;
    int espnow_encrypted, hetb_queues;
    bool dump_hesigb, privacy;
    uint8_t mac_reset_hours;
    int stack;
    int magic;
} wa_init_t;

/* A country by hand: channels first to first + n - 1. */
typedef struct {
    char code[3];
    uint8_t first, n;
    int8_t most_dbm;
    uint32_t manual;                    /* 1: beacons do not change it */
} wa_country_t;

/* What the library calls for WPA. It asks most entries whether they are NULL
 * before it calls them, but not whether there is a table, and it frees the
 * table itself: give it one from vk_calloc. */
typedef struct {
    bool (*sta_start)(void);
    bool (*sta_stop)(void);
    void (*rest[26])(void);
} wa_hooks_t;
