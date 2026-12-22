/* Per-foreground-app leases, including the forced exit path in run.c. */
#include "sumios/devices.h"
#include "board/audio.h"
#include "board/motion.h"
#include "board/pins.h"
#include "driver/rmt_tx.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "radio/radio.h"
#include "sumios/system.h"
#include "system/services.h"
#include <string.h>
#ifdef SUMIOS_USB_HID
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tusb.h"

static const uint8_t reports[] = {TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(1)),
                                  TUD_HID_REPORT_DESC_MOUSE(HID_REPORT_ID(2))};
static const uint8_t config[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN, 0, 100),
    TUD_HID_DESCRIPTOR(0, 0, HID_ITF_PROTOCOL_NONE, sizeof reports, 0x81, 16, 5)};
uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    return reports;
}
uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t id, hid_report_type_t type,
                               uint8_t *buffer, uint16_t n)
{
    (void)instance;
    (void)id;
    (void)type;
    (void)buffer;
    (void)n;
    return 0;
}
void tud_hid_set_report_cb(uint8_t instance, uint8_t id, hid_report_type_t type,
                           const uint8_t *buffer, uint16_t n)
{
    (void)instance;
    (void)id;
    (void)type;
    (void)buffer;
    (void)n;
}
#endif

static int voice, hid;
static bool caller(const char *id)
{
    const char *name = app_caller();
    return name && !strcmp(name, id);
}
static void silence(void)
{
    if (voice == OS_MICROPHONE)
        microphone_stop();
    if (voice == OS_SPEAKER)
        audio_stop();
    voice = OS_VOICE_OFF;
}
bool os_voice(int mode)
{
    if (!caller("recorder") && !(caller("tuner") && mode != OS_SPEAKER))
        return false;
    app_hold();
    if (mode != voice) {
        silence();
        if ((mode == OS_MICROPHONE && microphone_start()) || (mode == OS_SPEAKER && audio_start()))
            voice = mode;
    }
    app_release();
    return mode == voice;
}
size_t os_record(int16_t *samples, size_t count)
{
    if (!samples || voice != OS_MICROPHONE || count > 512)
        return 0;
    app_hold();
    size_t read = microphone_read(samples, count);
    app_release();
    return read;
}
bool os_replay(const int16_t *samples, size_t count)
{
    if (!samples || voice != OS_SPEAKER || count > 512)
        return false;
    app_hold();
    while (count) {
        int16_t frame[256];
        size_t chunk = count < 64 ? count : 64;
        for (size_t i = 0; i < chunk * 4; i++)
            frame[i] = samples[i / 4];
        audio_play(frame, 4 * chunk);
        samples += chunk;
        count -= chunk;
    }
    app_release();
    return true;
}
/* Only the native build opens a large app. */
void *os_memory(size_t *size)
{
    if (size)
        *size = 0;
    return NULL;
}
/* Only the native build plays notes. */
bool os_notes(const uint8_t *notes, int count, os_wave_t wave)
{
    (void)notes;
    (void)count;
    (void)wave;
    return false;
}
bool os_ir(uint8_t address, uint8_t command, bool samsung)
{
    if (!caller("remote"))
        return false;
    app_hold();
    uint32_t bits = address | ((uint32_t)(samsung ? address : 255 - address) << 8) |
                    ((uint32_t)command << 16) | ((uint32_t)(255 - command) << 24);
    rmt_symbol_word_t pulse[34] = {
        {.level0 = 1, .duration0 = samsung ? 4500 : 9000, .duration1 = 4500}};
    for (int i = 0; i < 32; i++)
        pulse[i + 1] = (rmt_symbol_word_t){
            .level0 = 1, .duration0 = 560, .duration1 = (bits >> i) & 1 ? 1690 : 560};
    pulse[33] = (rmt_symbol_word_t){.level0 = 1, .duration0 = 560, .duration1 = 560};
    rmt_channel_handle_t tx = NULL;
    rmt_encoder_handle_t encoder = NULL;
    const rmt_tx_channel_config_t settings = {.clk_src = RMT_CLK_SRC_DEFAULT,
                                              .gpio_num = PIN_IR,
                                              .mem_block_symbols = 48,
                                              .resolution_hz = 1000000,
                                              .trans_queue_depth = 1};
    const rmt_carrier_config_t carrier = {.frequency_hz = 38000, .duty_cycle = 0.33f};
    const rmt_copy_encoder_config_t copy = {};
    const rmt_transmit_config_t options = {0};
    bool sent = false;
    if (rmt_new_tx_channel(&settings, &tx) == ESP_OK && rmt_apply_carrier(tx, &carrier) == ESP_OK &&
        rmt_new_copy_encoder(&copy, &encoder) == ESP_OK && rmt_enable(tx) == ESP_OK) {
        sent = rmt_transmit(tx, encoder, pulse, sizeof pulse, &options) == ESP_OK &&
               rmt_tx_wait_all_done(tx, 160) == ESP_OK;
        rmt_disable(tx);
    }
    if (encoder)
        rmt_del_encoder(encoder);
    if (tx)
        rmt_del_channel(tx);
    app_release();
    return sent;
}

static bool report(unsigned id, const uint8_t *p, size_t n)
{
    if (hid == OS_HID_BLE)
        return bt_send(id, p, n);
#ifdef SUMIOS_USB_HID
    if (hid == OS_HID_USB) {
        for (int i = 0; i < 20 && tud_mounted() && !tud_hid_ready(); i++)
            vTaskDelay(1);
        if (!tud_hid_ready())
            return false;
        /* TinyUSB adds horizontal pan to the BLE mouse format. */
        if (id == 2)
            return tud_hid_mouse_report(2, p[0], (int8_t)p[1], (int8_t)p[2], (int8_t)p[3], 0);
        return tud_hid_report(id, p, n);
    }
#endif
    return false;
}
static void disconnect(void)
{
    if (!hid)
        return;
    const uint8_t none[8] = {0};
    report(1, none, 8);
    report(2, none, 4);
    if (hid == OS_HID_BLE)
        bt_release();
#ifdef SUMIOS_USB_HID
    else {
        vTaskDelay(pdMS_TO_TICKS(12));
        tinyusb_driver_uninstall();
    }
#endif
    hid = 0;
}
bool os_hid(int transport)
{
    if (!caller("keyboard"))
        return false;
    app_hold();
    if (hid != transport) {
        disconnect();
        if (transport == OS_HID_BLE) {
            bt_hold();
            hid = transport;
        }
#ifdef SUMIOS_USB_HID
        if (transport == OS_HID_USB) {
            tinyusb_config_t settings = TINYUSB_DEFAULT_CONFIG();
            settings.descriptor.full_speed_config = config;
            if (tinyusb_driver_install(&settings) == ESP_OK)
                hid = transport;
        }
#endif
    }
    app_release();
    return hid == transport;
}
void os_hid_state(os_hid_t *out)
{
    if (!out)
        return;
    app_hold();
    *out = (os_hid_t){.code = -1, .failed = !hid};
    if (hid == OS_HID_BLE) {
        bt_facts_t state = {0};
        bt_facts(&state);
        out->failed = state.state == RADIO_FAILED;
        out->online = state.state == RADIO_ONLINE;
        out->pairing = state.pairing;
        out->code = state.code;
        if (out->online && state.connected >= 0 && state.connected < state.count) {
            radio_name_t *name = state.devices + state.connected;
            memcpy(out->peer, name->bytes, name->length);
        }
    }
#ifdef SUMIOS_USB_HID
    if (hid == OS_HID_USB)
        out->online = tud_mounted();
#endif
    app_release();
}
bool os_hid_send(unsigned id, const uint8_t *bytes, size_t size)
{
    if (!bytes || !((id == 1 && size == 8) || (id == 2 && size == 4)))
        return false;
    app_hold();
    bool ok = report(id, bytes, size);
    app_release();
    return ok;
}
bool os_turn(int16_t xyz[3])
{
    os_tilt_t raw;
    if (!caller("keyboard") || !os_tilt(&raw))
        return false;
    app_hold();
    bool ok = motion_turn(xyz);
    app_release();
    return ok;
}
void devices_end_app(void)
{
    silence();
    disconnect();
}
