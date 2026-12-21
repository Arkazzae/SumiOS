/* The OpenCores Ethernet MAC (ethmac) that Espressif QEMU puts on the
 * esp32s3 machine with -nic model=open_eth. Polled, no interrupts.
 * This is a test link for QEMU. It must never be linked into board
 * firmware: the Cardputer has no such MAC. */
#pragma once
#include "ip.h"

enum { OETH_RX = 4, OETH_TX = 2, OETH_BUFFER = 1536 };

typedef struct {
    ip_link_t link;
    _Alignas(4) uint8_t rx[OETH_RX][OETH_BUFFER];
    _Alignas(4) uint8_t tx[OETH_TX][OETH_BUFFER];
    unsigned rx_next, tx_next;
    bool held; /* The frame at rx_next is with the stack. */
    uint32_t errors;
} oeth_t;

/* Reset the MAC, set up both rings and fill in e->link. The caller sets
 * e->link.up and attaches it. False if no MAC answers at the address. */
bool oeth_open(oeth_t *e);
void oeth_close(oeth_t *e);
