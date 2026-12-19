/* Local USB Ethernet, owned by the Portal task. Addresses are in host order. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Start and stop are serialized by the caller. Stop HTTP and mDNS first. */
bool portal_usb_start(void);
bool portal_usb_stop(void);
bool portal_usb_ready(void);
const char *portal_usb_ifname(void); /* Valid from successful start through stop. */
uint32_t portal_usb_address(void);
bool portal_usb_peer(uint32_t address);
