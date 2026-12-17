#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "system/slots.h"

static inline void crash(void)
{
    __asm__ volatile("ill");
}

void app_main(void)
{
    slots_start();
#if BEHAVIOUR_crash
    crash();
#elif BEHAVIOUR_late
    /* After the first frame, as something that starts late might. */
    slots_confirm();
    vTaskDelay(pdMS_TO_TICKS(5000));
    crash();
#elif BEHAVIOUR_spin
    for (;;) {
    }
#elif BEHAVIOUR_idle
    vTaskDelay(portMAX_DELAY);
#else
    slots_confirm();
#endif
}
