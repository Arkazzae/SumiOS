#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lwip/pbuf.h"

bool ncm_start(const uint8_t mac[6]);
bool ncm_stop(void);
void usb_input(const uint8_t *data, uint16_t len);
struct pbuf *usb_output(void);
