/* The supplicant takes its tasks, queues and mutexes from the same table as
 * the library. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_private/wifi_os_adapter.h"
#include "../../../osi.h"
#define WIFI_OSI_FUNCS_INITIALIZER() ((const wifi_osi_funcs_t *)&vo_osi)
