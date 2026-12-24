/* What Espressif's closed Bluetooth library for the ESP32-S3 expects, version
 * 0a08c4b3 of esp32c3-bt-lib (ESP-IDF 6.1.1): its table of functions, its
 * settings and the calls that this folder makes. ESP-IDF keeps the table in a
 * source file. ble_abi_check.c compares it with that file whenever the library
 * is linked. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BA_OSI_MAGIC 0xfadebeadu
#define BA_OSI_VERSION 0x0001000bu
#define BA_CONFIG_MAGIC 0x5a5aa5a5u
#define BA_CONFIG_VERSION 0x02509280u

/* Times are ms, UINT32_MAX for ever. A result is 1 for success where nothing
 * else is said. */
typedef struct {
    uint32_t magic, version;
    int (*interrupt_alloc)(int cpu, int source, void (*fn)(void *), void *arg, void **handle); /* 0: done */
    int (*interrupt_free)(void *handle);
    void (*interrupt_handler_set)(int number, void (*fn)(void *), void *arg);
    void (*interrupts_off)(void);
    void (*interrupts_back)(void);
    void (*task_yield)(void);
    void (*task_yield_from_isr)(void);
    void *(*semphr_create)(uint32_t max, uint32_t init);
    void (*semphr_delete)(void *s);
    int (*semphr_take_from_isr)(void *s, void *woken);
    int (*semphr_give_from_isr)(void *s, void *woken);
    int (*semphr_take)(void *s, uint32_t ms);
    int (*semphr_give)(void *s);
    void *(*mutex_create)(void);
    void (*mutex_delete)(void *m);
    int (*mutex_lock)(void *m);
    int (*mutex_unlock)(void *m);
    void *(*queue_create)(uint32_t room, uint32_t item);
    void (*queue_delete)(void *q);
    int (*queue_send)(void *q, void *item, uint32_t ms);
    int (*queue_send_from_isr)(void *q, void *item, void *woken);
    int (*queue_recv)(void *q, void *item, uint32_t ms);
    int (*queue_recv_from_isr)(void *q, void *item, void *woken);
    int (*task_create)(void *fn, const char *name, uint32_t stack, void *arg, uint32_t priority,
                       void *handle, uint32_t core);
    void (*task_delete)(void *task);
    bool (*is_in_isr)(void);
    int (*software_interrupt)(int core, int number);
    void *(*malloc)(size_t size);
    void *(*malloc_internal)(size_t size);
    void (*free)(void *p);
    int (*read_mac)(uint8_t mac[6]);
    void (*srand)(unsigned seed);
    int (*rand)(void);
    uint32_t (*cycles_to_half_us)(uint32_t cycles, uint32_t *rest);
    uint32_t (*half_us_to_cycles)(uint32_t half_us);
    bool (*sleep_check)(int32_t *half_slots);
    void (*sleep_enter_1)(uint32_t cycles);
    void (*sleep_enter_2)(void);
    void (*sleep_exit_1)(void);
    void (*sleep_exit_2)(void);
    void (*sleep_exit_3)(void);
    void (*coex_wifi_sleep)(bool sleep);
    int (*coex_dynamic_priority)(bool *low, bool *high);
    int (*coex_callback)(void *fn);
    void (*coex_bits_set)(uint32_t type, uint32_t status);
    void (*coex_bits_clear)(uint32_t type, uint32_t status);
    uint32_t (*coex_interval)(void);
    uint8_t (*coex_period)(void);
    void *(*coex_phase)(void);
    int (*interrupt_enable)(void *handle);
    int (*interrupt_disable)(void *handle);
    void (*power_down)(void);
    void (*power_up)(void);
    void (*backup_copy)(uint32_t reg, uint32_t memory, uint32_t n, bool to_memory);
    void *(*malloc_retention)(size_t size);
    void (*delay_us)(uint32_t us);
    void (*table_ready)(void);
    bool (*wakeup_request)(void);
    void (*wakeup_request_end)(void);
    int64_t (*time_us)(void);
    void (*failed)(void);               /* an assertion, without saying which */
} ba_osi_t;

/* esp_bt_controller_config_t. The names are ESP-IDF's, whose header explains
 * them. */
typedef struct {
    uint32_t magic, version;
    uint16_t controller_task_stack_size;
    uint8_t controller_task_prio, controller_task_run_cpu;
    uint8_t bluetooth_mode, ble_max_act;
    uint8_t sleep_mode, sleep_clock;
    uint8_t ble_st_acl_tx_buf_nb, ble_hw_cca_check;
    uint16_t ble_adv_dup_filt_max;
    bool coex_param_en;
    uint8_t ce_len_type;
    bool coex_use_hooks;
    uint8_t hci_tl_type;
    void *hci_tl_funcs;
    uint8_t txant_dft, rxant_dft, txpwr_dft;
    uint32_t cfg_mask;
    uint8_t scan_duplicate_mode, scan_duplicate_type;
    uint16_t normal_adv_size, mesh_adv_size;
    uint8_t coex_phy_coded_tx_rx_time_limit;
    uint32_t hw_target_code;
    uint8_t slave_ce_len_min, hw_recorrect_en, cca_thresh;
    uint16_t scan_backoff_upperlimitmax, dup_list_refresh_period;
    bool ble_50_feat_supp;
    uint8_t ble_cca_mode, ble_data_lenth_zero_aux, ble_chan_ass_en, ble_ping_en, ble_llcp_disc_flag;
    bool run_in_flash, dtm_en, enc_en, qa_test, connect_en, scan_en, ble_aa_check, adv_en;
} ba_config_t;

enum {
    BA_MODE_BLE = 1,
    BA_HCI_CALLS = 1,                   /* packets by function calls, not by a UART */
    BA_POWER_0_DBM = 8, BA_POWER_STEP = 3,      /* a level more for that many dBm */
    BA_TARGET_S3 = 0x02010000,
    BA_CLOCK_XTAL = 0, BA_CLOCK_SLOW = 2,       /* of the sleep timer */
};

/* The library. */
int btdm_osi_funcs_register(void *table);
int btdm_controller_init(ba_config_t *config);
void btdm_controller_deinit(void);
int btdm_controller_enable(unsigned mode);
void btdm_controller_disable(void);
void btdm_controller_rom_data_init(void);
bool btdm_power_state_active(void);
bool btdm_lpclk_select_src(uint32_t source);
bool btdm_lpclk_set_div(uint32_t divider);
void sdk_config_extend_set_pll_track(bool enable);
void coex_pti_v2(void);

/* HCI packets with their type byte in front. notify_host_recv runs in the
 * controller's task, and what it gets is gone afterwards. */
typedef struct {
    void (*notify_host_send_available)(void);
    int (*notify_host_recv)(uint8_t *data, uint16_t size);
} ba_hci_t;
int API_vhci_host_register_callback(const ba_hci_t *calls);
/* Waits, for ever if need be, until the controller took the packet before
 * this one. Copies what it gets. */
void API_vhci_host_send_packet(uint8_t *data, uint16_t size);
