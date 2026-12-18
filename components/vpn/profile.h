#pragma once
#include <stddef.h>
#include "vpn/vpn.h"

/* Mutable NUL-terminated profile. Length excludes the terminator. */
vpn_state_t vpn_openvpn_profile(char *data, size_t length);
