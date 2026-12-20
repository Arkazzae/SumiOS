#pragma once
#include <stdbool.h>
#include <stdint.h>

/* One full-speed control endpoint and one interrupt IN endpoint. */
enum { USB_STALL = -1, USB_LED = -2, USB_CONTROL = 160, USB_INTERRUPT = 16 };
int hid_setup(const uint8_t setup[8], uint8_t reply[USB_CONTROL]);
bool hid_output(const uint8_t *packet, unsigned count);
void hid_reset(void);
void hid_suspend(bool suspend);

bool otg_start(void);
void otg_connect(bool on);
void otg_release(void);
bool otg_poll(void);
void otg_address(unsigned value);
bool otg_interrupt(bool on, bool halted);
bool otg_ready(void);
void otg_send(const uint8_t *packet, unsigned count);

/* Only these operations differ between the board and the two bus models. */
uint32_t otg_read(uint32_t address);
void otg_write(uint32_t address, uint32_t value);
void otg_delay(unsigned us);
