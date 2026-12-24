/* Compiled, never linked: stops the build when Espressif's header and the
 * table in its bt.c say something else than ble_abi.h. build_ble.sh takes the
 * table and the declarations out of bt.c, into espressif_bt.h. */
#define CONFIG_BT_ENABLED 1
#include "esp_bt.h"
typedef void (*intr_handler_t)(void *);
/* Both declare the functions, and the compiler compares them. Three take a
 * type that has two names, theirs and ours. */
#define btdm_controller_init our_init
#define btdm_controller_enable our_enable
#define API_vhci_host_register_callback our_callback
#include "ble_abi.h"
#undef btdm_controller_init
#undef btdm_controller_enable
#undef API_vhci_host_register_callback
#include "espressif_bt.h"

#define SAME(cond) _Static_assert(cond, #cond)
#define PLACE(mine, a, theirs, b)                                           \
    SAME(offsetof(mine, a) == offsetof(theirs, b));                         \
    SAME(sizeof(((mine *)0)->a) == sizeof(((theirs *)0)->b))
#define CALL(mine, theirs)                                                  \
    PLACE(ba_osi_t, mine, struct osi_funcs_t, theirs);                      \
    SAME(__builtin_types_compatible_p(__typeof__(((ba_osi_t *)0)->mine),    \
                                      __typeof__(((struct osi_funcs_t *)0)->theirs)))
#define FIELD(name) PLACE(ba_config_t, name, esp_bt_controller_config_t, name)

SAME(sizeof(ba_osi_t) == sizeof(struct osi_funcs_t));
SAME(BA_OSI_MAGIC == OSI_MAGIC_VALUE && BA_OSI_VERSION == OSI_VERSION);
SAME(OSI_FUNCS_TIME_BLOCKING == UINT32_MAX);
CALL(magic, _magic);
CALL(version, _version);
CALL(interrupt_alloc, _interrupt_alloc);
CALL(interrupt_free, _interrupt_free);
CALL(interrupt_handler_set, _interrupt_handler_set_rsv);
CALL(interrupts_off, _global_intr_disable);
CALL(interrupts_back, _global_intr_restore);
CALL(task_yield, _task_yield);
CALL(task_yield_from_isr, _task_yield_from_isr);
CALL(semphr_create, _semphr_create);
CALL(semphr_delete, _semphr_delete);
CALL(semphr_take_from_isr, _semphr_take_from_isr);
CALL(semphr_give_from_isr, _semphr_give_from_isr);
CALL(semphr_take, _semphr_take);
CALL(semphr_give, _semphr_give);
CALL(mutex_create, _mutex_create);
CALL(mutex_delete, _mutex_delete);
CALL(mutex_lock, _mutex_lock);
CALL(mutex_unlock, _mutex_unlock);
CALL(queue_create, _queue_create);
CALL(queue_delete, _queue_delete);
CALL(queue_send, _queue_send);
CALL(queue_send_from_isr, _queue_send_from_isr);
CALL(queue_recv, _queue_recv);
CALL(queue_recv_from_isr, _queue_recv_from_isr);
CALL(task_create, _task_create);
CALL(task_delete, _task_delete);
CALL(is_in_isr, _is_in_isr);
CALL(software_interrupt, _cause_sw_intr_to_core);
CALL(malloc, _malloc);
CALL(malloc_internal, _malloc_internal);
CALL(free, _free);
CALL(read_mac, _read_efuse_mac);
CALL(srand, _srand);
CALL(rand, _rand);
CALL(cycles_to_half_us, _btdm_lpcycles_2_hus);
CALL(half_us_to_cycles, _btdm_hus_2_lpcycles);
CALL(sleep_check, _btdm_sleep_check_duration);
CALL(sleep_enter_1, _btdm_sleep_enter_phase1);
CALL(sleep_enter_2, _btdm_sleep_enter_phase2);
CALL(sleep_exit_1, _btdm_sleep_exit_phase1);
CALL(sleep_exit_2, _btdm_sleep_exit_phase2);
CALL(sleep_exit_3, _btdm_sleep_exit_phase3);
CALL(coex_wifi_sleep, _coex_wifi_sleep_set);
CALL(coex_dynamic_priority, _coex_core_ble_conn_dyn_prio_get);
CALL(coex_callback, _coex_schm_register_btdm_callback);
CALL(coex_bits_set, _coex_schm_status_bit_set);
CALL(coex_bits_clear, _coex_schm_status_bit_clear);
CALL(coex_interval, _coex_schm_interval_get);
CALL(coex_period, _coex_schm_curr_period_get);
CALL(coex_phase, _coex_schm_curr_phase_get);
CALL(interrupt_enable, _interrupt_enable);
CALL(interrupt_disable, _interrupt_disable);
CALL(power_down, _esp_hw_power_down);
CALL(power_up, _esp_hw_power_up);
CALL(backup_copy, _ets_backup_dma_copy);
CALL(malloc_retention, _malloc_retention);
CALL(delay_us, _ets_delay_us);
CALL(table_ready, _btdm_rom_table_ready);
CALL(wakeup_request, _coex_bt_wakeup_request);
CALL(wakeup_request_end, _coex_bt_wakeup_request_end);
CALL(time_us, _get_time_us);
CALL(failed, _assert);

SAME(sizeof(ba_config_t) == sizeof(esp_bt_controller_config_t));
SAME(BA_CONFIG_MAGIC == ESP_BT_CTRL_CONFIG_MAGIC_VAL && BA_CONFIG_VERSION == ESP_BT_CTRL_CONFIG_VERSION);
FIELD(magic);
FIELD(version);
FIELD(controller_task_stack_size);
FIELD(controller_task_prio);
FIELD(controller_task_run_cpu);
FIELD(bluetooth_mode);
FIELD(ble_max_act);
FIELD(sleep_mode);
FIELD(sleep_clock);
FIELD(ble_st_acl_tx_buf_nb);
FIELD(ble_hw_cca_check);
FIELD(ble_adv_dup_filt_max);
FIELD(coex_param_en);
FIELD(ce_len_type);
FIELD(coex_use_hooks);
FIELD(hci_tl_type);
FIELD(hci_tl_funcs);
FIELD(txant_dft);
FIELD(rxant_dft);
FIELD(txpwr_dft);
FIELD(cfg_mask);
FIELD(scan_duplicate_mode);
FIELD(scan_duplicate_type);
FIELD(normal_adv_size);
FIELD(mesh_adv_size);
FIELD(coex_phy_coded_tx_rx_time_limit);
FIELD(hw_target_code);
FIELD(slave_ce_len_min);
FIELD(hw_recorrect_en);
FIELD(cca_thresh);
FIELD(scan_backoff_upperlimitmax);
FIELD(dup_list_refresh_period);
FIELD(ble_50_feat_supp);
FIELD(ble_cca_mode);
FIELD(ble_data_lenth_zero_aux);
FIELD(ble_chan_ass_en);
FIELD(ble_ping_en);
FIELD(ble_llcp_disc_flag);
FIELD(run_in_flash);
FIELD(dtm_en);
FIELD(enc_en);
FIELD(qa_test);
FIELD(connect_en);
FIELD(scan_en);
FIELD(ble_aa_check);
FIELD(adv_en);
SAME(BA_MODE_BLE == ESP_BT_MODE_BLE);
SAME(BA_POWER_0_DBM == ESP_PWR_LVL_N0 && BA_POWER_0_DBM + 9 / BA_POWER_STEP == ESP_PWR_LVL_P9);
SAME(BA_TARGET_S3 == BLE_HW_TARGET_CODE_CHIP_ECO0);
SAME(BA_CLOCK_XTAL == BTDM_LPCLK_SEL_XTAL && BA_CLOCK_SLOW == BTDM_LPCLK_SEL_RTC_SLOW);
SAME(BA_HCI_CALLS == ESP_BT_CTRL_HCI_TL_VHCI);

SAME(sizeof(ba_hci_t) == sizeof(vhci_host_callback_t));
PLACE(ba_hci_t, notify_host_send_available, vhci_host_callback_t, notify_host_send_available);
PLACE(ba_hci_t, notify_host_recv, vhci_host_callback_t, notify_host_recv);
