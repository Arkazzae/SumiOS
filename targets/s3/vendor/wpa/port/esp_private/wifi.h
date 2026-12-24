#pragma once
#include "esp_wifi_types.h"
int esp_wifi_internal_tx(wifi_interface_t interface, void *frame, uint16_t size);
