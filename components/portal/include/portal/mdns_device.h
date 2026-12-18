/* The mDNS responder on the device: a socket on UDP 5353 in the group 224.0.0.251, run by a small
 * task of its own while the portal is on. The rules are in portal/mdns.h; this only moves packets.
 *
 * Start, stop and portal_mdns_address are called from one task, the portal's. The name can be
 * read from any. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "portal/mdns.h"

/* Starts probing for sumi.local at the station's IPv4 `address` (a << 24 | ... | d). False when
 * there was not memory for it or the socket would not open; nothing is left behind then. */
bool portal_mdns_start(uint32_t address);

/* Sends the goodbye if a name was held, leaves the group, closes the socket, ends the task and
 * frees all of it. Returns when that is done. Nothing happens if it was not started. */
void portal_mdns_stop(void);

/* The station has another address, as after a DHCP renewal: the name is announced again with it. */
void portal_mdns_address(uint32_t address);

/* The state, and the name held when there is one (an empty string otherwise). */
portal_mdns_state_t portal_mdns_name(char name[PORTAL_MDNS_NAME_MAX + 1]);
