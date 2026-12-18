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
#elif BEHAVIOUR_restart
    /* A restart on purpose, such as for an app that does not stop, waits until the system is kept. */
    slots_confirm();
    vTaskDelay(pdMS_TO_TICKS(1000));
    slots_restart();
#else
    slots_confirm();
#endif
}
