/* A cooperative TinyUSB task owns the controller and all NCM callbacks. The
 * Portal waits for initialization and teardown, never for a network packet. */
#include "portal_usb.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "descriptors_control.h"
#include "esp_private/usb_phy.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hal/usb_serial_jtag_hal.h"
#include "net.h"
#include "usb_descriptors.h"

#if !CONFIG_IDF_TARGET_ESP32S3 || !CFG_TUD_NCM
#error USB Portal requires ESP32-S3 with the USB NCM defaults
#endif

static atomic_bool attached, stopping;
/* An unconfirmed teardown must fail every subsequent stop until reset.
 * The Portal must not open another listener with a stale interface. */
static bool running, result, fault;
static SemaphoreHandle_t completed;
static char host_mac[13];

bool portal_usb_ready(void)
{
    return atomic_load(&attached);
}

bool tud_network_recv_cb(const uint8_t *src, uint16_t size)
{
    usb_input(src, size);
    tud_network_recv_renew();
    return true;
}

uint16_t tud_network_xmit_cb(uint8_t *dst, void *ref, uint16_t size)
{
    return pbuf_copy_partial(ref, dst, size, 0);
}

void tud_network_init_cb(void)
{
}

static void pump(void)
{
    struct pbuf *pending = NULL;
    while (!atomic_load(&stopping)) {
        tud_task_ext(2, false);
        bool ready = tud_ready();
        atomic_store(&attached, ready);
        for (int i = 0; i < 4; i++) {
            if (!pending)
                pending = usb_output();
            if (!pending)
                break;
            if (ready) {
                if (!tud_network_can_xmit(pending->tot_len))
                    break;
                /* NCM copies into its own NTB synchronously in xmit_cb. */
                tud_network_xmit(pending, pending->tot_len);
            }
            pbuf_free(pending);
            pending = NULL;
        }
    }
    atomic_store(&attached, false);
    if (pending)
        pbuf_free(pending);
}

static void console(void)
{
    /* usb_del_phy does not restore the S3's software PHY mux. */
    usb_serial_jtag_hal_phy_set_external(NULL, false);
}

static void run(void *arg)
{
    (void)arg;
    const tinyusb_desc_config_t desc = {0};
    const usb_phy_config_t phy = {
        .controller = USB_PHY_CTRL_OTG, .target = USB_PHY_TARGET_INT,
        .otg_mode = USB_OTG_MODE_DEVICE, .otg_speed = USB_PHY_SPEED_FULL,
    };
    const tusb_rhport_init_t init = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL};
    usb_phy_handle_t handle = NULL;
    result = false;
    if (!tusb_inited() && tinyusb_descriptors_set(TINYUSB_PORT_FULL_SPEED_0, &desc) == ESP_OK) {
        tinyusb_descriptors_set_string(host_mac, tusb_get_mac_string_id());
        if (esp_register_shutdown_handler(console) == ESP_OK) {
            if (usb_new_phy(&phy, &handle) == ESP_OK) {
                if (tusb_rhport_init(0, &init)) {
                    result = true;
                    xSemaphoreGive(completed);
                    pump();
                    tud_disconnect();
                    vTaskDelay(pdMS_TO_TICKS(20));
                }
                /* Stop on the same core that registered the DWC2 interrupt.
                 * Do this even if initialization failed part way through. */
                if (!tusb_deinit(0) || usb_del_phy(handle) != ESP_OK)
                    fault = true;
                console();
            }
            esp_unregister_shutdown_handler(console);
        }
        tinyusb_descriptors_free();
    }
    xSemaphoreGive(completed);
    vTaskDelete(NULL);
}

bool ncm_start(const uint8_t mac[6])
{
    static StaticSemaphore_t storage;
    if (!completed)
        completed = xSemaphoreCreateBinaryStatic(&storage);
    snprintf(host_mac, sizeof host_mac, "%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5] ^ 1);
    atomic_store(&stopping, false);
    if (xTaskCreatePinnedToCore(run, "portal-ncm", 4096, NULL, 4, NULL, 0) != pdPASS)
        return false;
    xSemaphoreTake(completed, portMAX_DELAY);
    running = result;
    return result;
}

bool ncm_stop(void)
{
    if (!running)
        return !fault;
    atomic_store(&stopping, true);
    xSemaphoreTake(completed, portMAX_DELAY);
    running = false;
    return !fault;
}
