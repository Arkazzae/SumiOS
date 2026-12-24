/* Compiled, never linked: stops the build when Espressif's headers say
 * something else than wifi_abi.h. */
#include "wifi_abi.h"
#include "esp_wifi.h"
#include "esp_private/wifi_os_adapter.h"
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int32_t s32;
#include "esp_wifi_driver.h"

#define SAME(cond) _Static_assert(cond, #cond)
#define PLACE(mine, a, theirs, b)                                           \
    SAME(offsetof(mine, a) == offsetof(theirs, b));                         \
    SAME(sizeof(((mine *)0)->a) == sizeof(((theirs *)0)->b))
#define CALL(mine, theirs)                                                  \
    PLACE(wa_osi_t, mine, wifi_osi_funcs_t, theirs);                        \
    SAME(__builtin_types_compatible_p(__typeof__(((wa_osi_t *)0)->mine),    \
                                      __typeof__(((wifi_osi_funcs_t *)0)->theirs)))

SAME(sizeof(wa_osi_t) == sizeof(wifi_osi_funcs_t));
SAME(WA_OSI_VERSION == ESP_WIFI_OS_ADAPTER_VERSION);
SAME(WA_OSI_MAGIC == (int32_t)ESP_WIFI_OS_ADAPTER_MAGIC);
SAME((uint32_t)WA_FOREVER == OSI_FUNCS_TIME_BLOCKING);
CALL(version, _version);
CALL(env_is_chip, _env_is_chip);
CALL(set_intr, _set_intr);
CALL(clear_intr, _clear_intr);
CALL(set_isr, _set_isr);
CALL(ints_on, _ints_on);
CALL(ints_off, _ints_off);
CALL(is_from_isr, _is_from_isr);
CALL(spin_lock_create, _spin_lock_create);
CALL(spin_lock_delete, _spin_lock_delete);
CALL(wifi_int_disable, _wifi_int_disable);
CALL(wifi_int_restore, _wifi_int_restore);
CALL(task_yield_from_isr, _task_yield_from_isr);
CALL(semphr_create, _semphr_create);
CALL(semphr_delete, _semphr_delete);
CALL(semphr_take, _semphr_take);
CALL(semphr_give, _semphr_give);
CALL(wifi_thread_semphr_get, _wifi_thread_semphr_get);
CALL(mutex_create, _mutex_create);
CALL(recursive_mutex_create, _recursive_mutex_create);
CALL(mutex_delete, _mutex_delete);
CALL(mutex_lock, _mutex_lock);
CALL(mutex_unlock, _mutex_unlock);
CALL(queue_create, _queue_create);
CALL(queue_delete, _queue_delete);
CALL(queue_send, _queue_send);
CALL(queue_send_from_isr, _queue_send_from_isr);
CALL(queue_send_to_back, _queue_send_to_back);
CALL(queue_send_to_front, _queue_send_to_front);
CALL(queue_recv, _queue_recv);
CALL(queue_msg_waiting, _queue_msg_waiting);
CALL(event_group_create, _event_group_create);
CALL(event_group_delete, _event_group_delete);
CALL(event_group_set_bits, _event_group_set_bits);
CALL(event_group_clear_bits, _event_group_clear_bits);
CALL(event_group_wait_bits, _event_group_wait_bits);
CALL(task_create_pinned_to_core, _task_create_pinned_to_core);
CALL(task_create, _task_create);
CALL(task_delete, _task_delete);
CALL(task_delay, _task_delay);
CALL(task_ms_to_tick, _task_ms_to_tick);
CALL(task_get_current_task, _task_get_current_task);
CALL(task_get_max_priority, _task_get_max_priority);
CALL(malloc, _malloc);
CALL(free, _free);
CALL(event_post, _event_post);
CALL(get_free_heap_size, _get_free_heap_size);
CALL(rand, _rand);
CALL(dport_stall_start, _dport_access_stall_other_cpu_start_wrap);
CALL(dport_stall_end, _dport_access_stall_other_cpu_end_wrap);
CALL(pm_sleep_lock_acquire, _wifi_pm_sleep_lock_acquire);
CALL(pm_sleep_lock_release, _wifi_pm_sleep_lock_release);
CALL(phy_disable, _phy_disable);
CALL(phy_enable, _phy_enable);
CALL(phy_update_country_info, _phy_update_country_info);
CALL(read_mac, _read_mac);
CALL(timer_arm, _timer_arm);
CALL(timer_disarm, _timer_disarm);
CALL(timer_done, _timer_done);
CALL(timer_setfn, _timer_setfn);
CALL(timer_arm_us, _timer_arm_us);
CALL(wifi_reset_mac, _wifi_reset_mac);
CALL(wifi_clock_enable, _wifi_clock_enable);
CALL(wifi_clock_disable, _wifi_clock_disable);
CALL(wifi_rtc_enable_iso, _wifi_rtc_enable_iso);
CALL(wifi_rtc_disable_iso, _wifi_rtc_disable_iso);
CALL(esp_timer_get_time, _esp_timer_get_time);
CALL(nvs_set_i8, _nvs_set_i8);
CALL(nvs_get_i8, _nvs_get_i8);
CALL(nvs_set_u8, _nvs_set_u8);
CALL(nvs_get_u8, _nvs_get_u8);
CALL(nvs_set_u16, _nvs_set_u16);
CALL(nvs_get_u16, _nvs_get_u16);
CALL(nvs_open, _nvs_open);
CALL(nvs_close, _nvs_close);
CALL(nvs_commit, _nvs_commit);
CALL(nvs_set_blob, _nvs_set_blob);
CALL(nvs_get_blob, _nvs_get_blob);
CALL(nvs_erase_key, _nvs_erase_key);
CALL(get_random, _get_random);
CALL(get_time, _get_time);
CALL(random, _random);
CALL(slowclk_cal_get, _slowclk_cal_get);
CALL(log_write, _log_write);
CALL(log_writev, _log_writev);
CALL(log_timestamp, _log_timestamp);
CALL(malloc_internal, _malloc_internal);
CALL(realloc_internal, _realloc_internal);
CALL(calloc_internal, _calloc_internal);
CALL(zalloc_internal, _zalloc_internal);
CALL(wifi_malloc, _wifi_malloc);
CALL(wifi_realloc, _wifi_realloc);
CALL(wifi_calloc, _wifi_calloc);
CALL(wifi_zalloc, _wifi_zalloc);
CALL(wifi_create_queue, _wifi_create_queue);
CALL(wifi_delete_queue, _wifi_delete_queue);
CALL(coex_init, _coex_init);
CALL(coex_deinit, _coex_deinit);
CALL(coex_enable, _coex_enable);
CALL(coex_disable, _coex_disable);
CALL(coex_status_get, _coex_status_get);
CALL(coex_condition_set, _coex_condition_set);
CALL(coex_wifi_request, _coex_wifi_request);
CALL(coex_wifi_release, _coex_wifi_release);
CALL(coex_wifi_channel_set, _coex_wifi_channel_set);
CALL(coex_event_duration_get, _coex_event_duration_get);
CALL(coex_pti_get, _coex_pti_get);
CALL(coex_schm_status_bit_clear, _coex_schm_status_bit_clear);
CALL(coex_schm_status_bit_set, _coex_schm_status_bit_set);
CALL(coex_schm_interval_set, _coex_schm_interval_set);
CALL(coex_schm_interval_get, _coex_schm_interval_get);
CALL(coex_schm_curr_period_get, _coex_schm_curr_period_get);
CALL(coex_schm_curr_phase_get, _coex_schm_curr_phase_get);
CALL(coex_schm_process_restart, _coex_schm_process_restart);
CALL(coex_schm_register_cb, _coex_schm_register_cb);
CALL(coex_register_start_cb, _coex_register_start_cb);
CALL(coex_schm_flexible_period_set, _coex_schm_flexible_period_set);
CALL(coex_schm_flexible_period_get, _coex_schm_flexible_period_get);
CALL(coex_schm_get_phase_by_idx, _coex_schm_get_phase_by_idx);
CALL(magic, _magic);

SAME(sizeof(wa_scan_t) == sizeof(wifi_scan_config_t));
PLACE(wa_scan_t, ssid, wifi_scan_config_t, ssid);
PLACE(wa_scan_t, bssid, wifi_scan_config_t, bssid);
PLACE(wa_scan_t, channel, wifi_scan_config_t, channel);
PLACE(wa_scan_t, show_hidden, wifi_scan_config_t, show_hidden);
PLACE(wa_scan_t, type, wifi_scan_config_t, scan_type);
PLACE(wa_scan_t, time, wifi_scan_config_t, scan_time);
PLACE(wa_scan_t, time.passive, wifi_scan_config_t, scan_time.passive);
PLACE(wa_scan_t, home_dwell, wifi_scan_config_t, home_chan_dwell_time);
PLACE(wa_scan_t, channels, wifi_scan_config_t, channel_bitmap);
PLACE(wa_scan_t, channels.ghz_2, wifi_scan_config_t, channel_bitmap.ghz_2_channels);
PLACE(wa_scan_t, coex_background, wifi_scan_config_t, coex_background_scan);
PLACE(wa_scan_t, most, wifi_scan_config_t, max_scan_ap_num);
SAME(WA_SCAN_ACTIVE == WIFI_SCAN_TYPE_ACTIVE && WA_SCAN_PASSIVE == WIFI_SCAN_TYPE_PASSIVE);

SAME(sizeof(wa_ap_t) == sizeof(wifi_ap_record_t));
PLACE(wa_ap_t, bssid, wifi_ap_record_t, bssid);
PLACE(wa_ap_t, ssid, wifi_ap_record_t, ssid);
PLACE(wa_ap_t, channel, wifi_ap_record_t, primary);
PLACE(wa_ap_t, rssi, wifi_ap_record_t, rssi);
PLACE(wa_ap_t, auth, wifi_ap_record_t, authmode);
PLACE(wa_ap_t, pairwise, wifi_ap_record_t, pairwise_cipher);
PLACE(wa_ap_t, group, wifi_ap_record_t, group_cipher);
PLACE(wa_ap_t, country, wifi_ap_record_t, country.cc);
SAME(WA_AUTH_OPEN == WIFI_AUTH_OPEN && WA_AUTH_WEP == WIFI_AUTH_WEP && WA_AUTH_WPA == WIFI_AUTH_WPA_PSK);
SAME(WA_AUTH_WPA2 == WIFI_AUTH_WPA2_PSK && WA_AUTH_WPA_WPA2 == WIFI_AUTH_WPA_WPA2_PSK);
SAME(WA_AUTH_WPA3 == WIFI_AUTH_WPA3_PSK && WA_AUTH_WPA2_WPA3 == WIFI_AUTH_WPA2_WPA3_PSK);
SAME(WA_CIPHER_CCMP == WIFI_CIPHER_TYPE_CCMP && WA_CIPHER_TKIP_CCMP == WIFI_CIPHER_TYPE_TKIP_CCMP);

SAME(sizeof(wa_init_t) == sizeof(wifi_init_config_t));
PLACE(wa_init_t, osi, wifi_init_config_t, osi_funcs);
PLACE(wa_init_t, crypto, wifi_init_config_t, wpa_crypto_funcs);
PLACE(wa_init_t, static_rx, wifi_init_config_t, static_rx_buf_num);
PLACE(wa_init_t, dynamic_rx, wifi_init_config_t, dynamic_rx_buf_num);
PLACE(wa_init_t, tx_type, wifi_init_config_t, tx_buf_type);
PLACE(wa_init_t, static_tx, wifi_init_config_t, static_tx_buf_num);
PLACE(wa_init_t, dynamic_tx, wifi_init_config_t, dynamic_tx_buf_num);
PLACE(wa_init_t, mgmt_rx_type, wifi_init_config_t, rx_mgmt_buf_type);
PLACE(wa_init_t, mgmt_rx, wifi_init_config_t, rx_mgmt_buf_num);
PLACE(wa_init_t, cache_tx, wifi_init_config_t, cache_tx_buf_num);
PLACE(wa_init_t, csi, wifi_init_config_t, csi_enable);
PLACE(wa_init_t, ampdu_rx, wifi_init_config_t, ampdu_rx_enable);
PLACE(wa_init_t, ampdu_tx, wifi_init_config_t, ampdu_tx_enable);
PLACE(wa_init_t, amsdu_tx, wifi_init_config_t, amsdu_tx_enable);
PLACE(wa_init_t, nvs, wifi_init_config_t, nvs_enable);
PLACE(wa_init_t, nano, wifi_init_config_t, nano_enable);
PLACE(wa_init_t, rx_ba_window, wifi_init_config_t, rx_ba_win);
PLACE(wa_init_t, core, wifi_init_config_t, wifi_task_core_id);
PLACE(wa_init_t, beacon_most, wifi_init_config_t, beacon_max_len);
PLACE(wa_init_t, mgmt_short, wifi_init_config_t, mgmt_sbuf_num);
PLACE(wa_init_t, features, wifi_init_config_t, feature_caps);
PLACE(wa_init_t, disconnected_pm, wifi_init_config_t, sta_disconnected_pm);
PLACE(wa_init_t, espnow_encrypted, wifi_init_config_t, espnow_max_encrypt_num);
PLACE(wa_init_t, hetb_queues, wifi_init_config_t, tx_hetb_queue_num);
PLACE(wa_init_t, dump_hesigb, wifi_init_config_t, dump_hesigb_enable);
PLACE(wa_init_t, privacy, wifi_init_config_t, privacy_enhancements);
PLACE(wa_init_t, mac_reset_hours, wifi_init_config_t, rmac_auto_reset_int);
PLACE(wa_init_t, stack, wifi_init_config_t, wifi_task_stack_size);
PLACE(wa_init_t, magic, wifi_init_config_t, magic);
SAME(WA_INIT_MAGIC == WIFI_INIT_CONFIG_MAGIC);
SAME(WA_FEATURE_WPA3 == CONFIG_FEATURE_WPA3_SAE_BIT);

SAME(WA_MODE_NULL == WIFI_MODE_NULL && WA_MODE_STA == WIFI_MODE_STA);
SAME(WA_STORAGE_RAM == WIFI_STORAGE_RAM);
SAME(WA_EVENT_READY == WIFI_EVENT_WIFI_READY && WA_EVENT_SCAN_DONE == WIFI_EVENT_SCAN_DONE);
SAME(WA_EVENT_STA_START == WIFI_EVENT_STA_START && WA_EVENT_STA_STOP == WIFI_EVENT_STA_STOP);
SAME(WA_NO_MEMORY == ESP_ERR_NO_MEM && WA_BAD_ARGUMENT == ESP_ERR_INVALID_ARG);

SAME(sizeof(wa_country_t) == sizeof(wifi_country_t));
PLACE(wa_country_t, code, wifi_country_t, cc);
PLACE(wa_country_t, first, wifi_country_t, schan);
PLACE(wa_country_t, n, wifi_country_t, nchan);
PLACE(wa_country_t, most_dbm, wifi_country_t, max_tx_power);
PLACE(wa_country_t, manual, wifi_country_t, policy);
SAME(WIFI_COUNTRY_POLICY_MANUAL == 1);

SAME(sizeof(wa_hooks_t) == sizeof(struct wpa_funcs));
PLACE(wa_hooks_t, sta_start, struct wpa_funcs, wpa_sta_init);
PLACE(wa_hooks_t, sta_stop, struct wpa_funcs, wpa_sta_deinit);
