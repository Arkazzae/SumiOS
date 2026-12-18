#include "system/slots.h"

#include <stdatomic.h>

#ifndef SUMIOS_HOST_TEST
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

static const char TAG[] = "slots";

/* A system that has not drawn its home screen by then never will. One that crashes in the first
 * seconds after it, as what starts late comes up, still goes back. The shell's task is watched by
 * the task watchdog, so a shell that hangs in that time panics before it is kept. */
#define TRIAL_US   (20 * 1000 * 1000)
#define CONFIRM_US (20 * 1000 * 1000)

static atomic_bool on_trial;
static esp_timer_handle_t timer;

static void give_up(void *unused)
{
    (void)unused;
    ESP_LOGE(TAG, "nothing on the screen in time, going back to the previous system");
    esp_restart();
}

static void keep(void *unused)
{
    (void)unused;
    ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
    atomic_store(&on_trial, false);
    ESP_LOGI(TAG, "the trial went well, this system stays (at %lld ms)",
             esp_timer_get_time() / 1000);
}

static void start_timer(esp_timer_cb_t callback, uint64_t us)
{
    const esp_timer_create_args_t args = {.callback = callback, .name = "trial"};
    ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
    ESP_ERROR_CHECK(esp_timer_start_once(timer, us));
}

void slots_start(void)
{
    const esp_partition_t *self = esp_ota_get_running_partition();
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    esp_ota_get_state_partition(self, &state);
    atomic_store(&on_trial, state == ESP_OTA_IMG_PENDING_VERIFY);

    ESP_LOGI(TAG, "SumiOS %s from %s%s, reset reason %d", esp_app_get_description()->version,
             self->label, slots_on_trial() ? " on trial" : "", esp_reset_reason());
    if (slots_on_trial())
        start_timer(give_up, TRIAL_US);
}

void slots_confirm(void)
{
    if (!slots_on_trial())
        return;
    esp_timer_stop(timer);
    esp_timer_delete(timer);
    ESP_LOGI(TAG, "first frame at %lld ms, kept if it still runs %d s later",
             esp_timer_get_time() / 1000, CONFIRM_US / 1000000);
    start_timer(keep, CONFIRM_US);
}

bool slots_on_trial(void)
{
    return atomic_load(&on_trial);
}

void slots_restart(void)
{
    if (slots_on_trial())
        ESP_LOGI(TAG, "restarting once this system is kept");
    /* Either timer ends the trial: keep, or give_up, which restarts by itself. Waiting is not
     * hanging, so a watched task feeds the watchdog meanwhile. */
    bool watched = esp_task_wdt_status(NULL) == ESP_OK;
    while (slots_on_trial()) {
        if (watched)
            esp_task_wdt_reset();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    esp_restart();
}
