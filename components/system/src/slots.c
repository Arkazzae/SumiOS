#include "system/slots.h"

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"

static const char TAG[] = "slots";

/* A system that has not drawn its home screen by then never will. */
#define TRIAL_US   (20 * 1000 * 1000)
#define CONFIRM_US (2 * 1000 * 1000)

static bool on_trial;
static esp_timer_handle_t timer;

static void give_up(void *unused)
{
    ESP_LOGE(TAG, "nothing on the screen in time, going back to the previous system");
    esp_restart();
}

static void keep(void *unused)
{
    ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
    on_trial = false;
    ESP_LOGI(TAG, "the trial went well, this system stays");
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
    on_trial = state == ESP_OTA_IMG_PENDING_VERIFY;

    ESP_LOGI(TAG, "CardOS %s from %s%s, reset reason %d", esp_app_get_description()->version,
             self->label, on_trial ? " on trial" : "", esp_reset_reason());
    if (on_trial)
        start_timer(give_up, TRIAL_US);
}

void slots_confirm(void)
{
    if (!on_trial)
        return;
    esp_timer_stop(timer);
    esp_timer_delete(timer);
    start_timer(keep, CONFIRM_US);
}

bool slots_on_trial(void)
{
    return on_trial;
}
