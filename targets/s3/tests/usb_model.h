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
/* The bulk pair with the host's data toggles, as on the wire. A packet with
 * the other toggle is acknowledged and dropped (USB 2.0, 8.6). */
enum { USB_WIRE_DROPPED = 0, USB_WIRE_TAKEN = 1, USB_WIRE_NAK = -1, USB_WIRE_STALL = -2,
       USB_WIRE_REPEAT = -3 };
typedef struct {
    bool in, out;
} usb_wire_t;
int usb_model_wire_out(usb_wire_t *host, const uint8_t *bytes, unsigned size);
int usb_model_wire_in(usb_wire_t *host, uint8_t packet[64]);
void usb_model_stuck(bool reset, bool flush);
