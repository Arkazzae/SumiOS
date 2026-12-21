/* Register access shared by the receive and transmit halves of the MAC
 * driver. Private to mac.c and mac_tx.c. Offsets are from
 * WIFI_MAC_BASE. */
#pragma once
#include "mac.h"

static inline uint32_t rd(wifi_mac_t *m, unsigned offset)
{
    if (m->config.io)
        return m->config.io->read(m->config.context, offset);
    return *(volatile uint32_t *)(uintptr_t)(WIFI_MAC_BASE + offset);
}

static inline void wr(wifi_mac_t *m, unsigned offset, uint32_t value)
{
    if (m->config.io)
        m->config.io->write(m->config.context, offset, value);
    else
        *(volatile uint32_t *)(uintptr_t)(WIFI_MAC_BASE + offset) = value;
}

static inline uint32_t address(wifi_mac_t *m, const void *p)
{
    if (m->config.address)
        return m->config.address(m->config.context, p);
    return (uint32_t)(uintptr_t)p;
}
