/* Adapter for the release firmware's 240 MHz hardware benchmark. */
#include "bench.h"
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void bench_report(const char *name, uint32_t cycles, int count, const char *unit)
{
    printf("bench: %-34s %8lu cycles %7.2f ms", name, (unsigned long)cycles, cycles / 240e3);
    if (count)
        printf(" %8.1f per %s", (double)cycles / count, unit);
    printf("\n");
    vTaskDelay(1);
}

void bench_check(const char *name, int differences)
{
    printf("bench: %-34s %s\n", name, differences ? "FAIL" : "same");
}

static void task(void *unused)
{
    (void)unused;
    bench();
    printf("bench: done\n");
    vTaskDelete(NULL);
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(2000));
    xTaskCreatePinnedToCore(task, "bench", 12 * 1024, NULL, 5, NULL, 1);
}
