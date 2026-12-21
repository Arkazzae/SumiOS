/* The few FreeRTOS types and macros the release services use, mapped
 * onto fibers. A tick is one millisecond. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef int BaseType_t;
typedef unsigned UBaseType_t;
typedef uint32_t TickType_t;
typedef struct svc_task *TaskHandle_t;
/* Nothing runs between two parks, so a critical section needs no lock. */
typedef int portMUX_TYPE;

#define portMUX_INITIALIZER_UNLOCKED 0
#define pdPASS 1
#define pdFAIL 0
#define pdTRUE 1
#define pdFALSE 0
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
