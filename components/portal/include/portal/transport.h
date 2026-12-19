/* Socket policy shared by the experimental server and its host test. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "lwip/sockets.h"
#include "portal_usb.h"
#endif

bool portal_over_usb(void);

/* Never let an empty or truncated name turn a device binding into INADDR_ANY. */
static inline bool portal_usb_interface(struct ifreq *iface)
{
    const char *name = portal_usb_ifname();
    if (!name || !*name || strlen(name) >= sizeof iface->ifr_name)
        return false;
    memset(iface, 0, sizeof *iface);
    strcpy(iface->ifr_name, name);
    return true;
}

static inline bool portal_usb_accept(int fd)
{
    struct sockaddr_in local, peer;
    socklen_t n = sizeof local;
    if (!portal_usb_ready() ||
        getsockname(fd, (struct sockaddr *)&local, &n) || n != sizeof local ||
        local.sin_family != AF_INET || !portal_usb_address() ||
        ntohl(local.sin_addr.s_addr) != portal_usb_address())
        return false;
    n = sizeof peer;
    return !getpeername(fd, (struct sockaddr *)&peer, &n) && n == sizeof peer &&
           peer.sin_family == AF_INET && portal_usb_peer(ntohl(peer.sin_addr.s_addr));
}
