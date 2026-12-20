#pragma once
#include <stdint.h>
#include <stdbool.h>

void usb_model_init(void);
bool usb_model_valid(void);
bool usb_model_restored(void);
bool usb_model_connected(void);
void usb_model_event(uint32_t bits);
void usb_model_setup(unsigned type, unsigned request, unsigned value, unsigned index, unsigned length);
void usb_model_out(const uint8_t *bytes, unsigned size);
bool usb_model_bulk(const uint8_t *bytes, unsigned size);
int usb_model_take(unsigned ep, uint8_t packet[64]);
void usb_model_stuck(bool reset, bool flush);
