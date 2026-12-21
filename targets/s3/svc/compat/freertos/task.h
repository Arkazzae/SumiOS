#pragma once
#include "FreeRTOS.h"

typedef void (*TaskFunction_t)(void *);

/* Runs fn on a fiber from a static pool. The stack request must fit a
 * slot. Priority and core are ignored. */
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack, void *arg,
                                   UBaseType_t priority, TaskHandle_t *handle, BaseType_t core);
#define xTaskCreate(fn, name, stack, arg, priority, handle) \
    xTaskCreatePinnedToCore(fn, name, stack, arg, priority, handle, 0)
/* NULL ends the calling task. Another handle is cancelled: its next wait fails. */
void vTaskDelete(TaskHandle_t task);
void vTaskDelay(TickType_t ticks);
#define taskENTER_CRITICAL(mux) ((void)(mux))
#define taskEXIT_CRITICAL(mux) ((void)(mux))
