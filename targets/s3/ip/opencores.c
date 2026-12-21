/* OpenCores ethmac, from the core's specification (rev. 1.19). The
 * 128 buffer descriptors start at offset 0x400. The first TX_BD_NUM of
 * them transmit, the rest receive. Each holds a status word, with the
 * length in the top 16 bits, and a buffer address. */
#include "opencores.h"
#include <string.h>

#define BASE 0x600cd000u
#define REG(off) (*(volatile uint32_t *)(uintptr_t)(BASE + (off)))
#define BD(i) ((volatile uint32_t *)(uintptr_t)(BASE + 0x400 + (i) * 8))

enum {
    MODER = 0x00, INT_SOURCE = 0x04, INT_MASK = 0x08, PACKETLEN = 0x18, TX_BD_NUM = 0x20,
    MAC_ADDR0 = 0x40, MAC_ADDR1 = 0x44,
};
enum { RXEN = 1, TXEN = 2, FULLD = 1 << 10, RESET = 1 << 11, CRCEN = 1 << 13, PAD = 1 << 15 };
/* Descriptor status bits. */
enum {
    READY = 1 << 15,  /* TX: owned by the MAC. RX: empty, owned by the MAC. */
    WRAP = 1 << 13,
    TX_PAD = 1 << 12,
    TX_CRC = 1 << 11,
    RX_ERRORS = 0x7f, /* Overrun, invalid symbol, dribble, too long, short, CRC, collision. */
};

static void give(unsigned i, unsigned last, uint32_t flags)
{
    BD(i)[0] = flags | (i == last ? WRAP : 0);
}

static uint8_t *buffer(void *context)
{
    oeth_t *e = context;
    return BD(e->tx_next)[0] & READY ? NULL : e->tx[e->tx_next];
}

static bool submit(void *context, unsigned size)
{
    oeth_t *e = context;
    if (size > OETH_BUFFER || BD(e->tx_next)[0] & READY)
        return false;
    give(e->tx_next, OETH_TX - 1, (uint32_t)size << 16 | READY | TX_PAD | TX_CRC);
    e->tx_next = (e->tx_next + 1) % OETH_TX;
    return true;
}

static unsigned receive(void *context, const uint8_t **frame)
{
    oeth_t *e = context;
    for (;;) {
        unsigned i = OETH_TX + e->rx_next;
        if (e->held) {
            /* The stack is done with the previous frame. */
            give(i, OETH_TX + OETH_RX - 1, READY);
            e->held = false;
            e->rx_next = (e->rx_next + 1) % OETH_RX;
            continue;
        }
        uint32_t status = BD(i)[0];
        if (status & READY)
            return 0;
        unsigned size = status >> 16;
        if (status & RX_ERRORS || size < 18 || size > OETH_BUFFER) {
            ++e->errors;
            give(i, OETH_TX + OETH_RX - 1, READY);
            e->rx_next = (e->rx_next + 1) % OETH_RX;
            continue;
        }
        /* The length counts the frame check sequence. */
        e->held = true;
        *frame = e->rx[e->rx_next];
        return size - 4;
    }
}

static const ip_link_ops_t ops = {buffer, submit, receive};

bool oeth_open(oeth_t *e)
{
    memset(e, 0, sizeof *e);
    REG(MODER) = RESET;
    REG(MODER) = 0;
    if (REG(TX_BD_NUM) != 0x40) /* The reset value. */
        return false;
    REG(INT_MASK) = 0;
    REG(INT_SOURCE) = 0x7f;
    REG(TX_BD_NUM) = OETH_TX;
    REG(PACKETLEN) = 64u << 16 | OETH_BUFFER;
    for (unsigned i = 0; i < OETH_TX; ++i) {
        BD(i)[1] = (uint32_t)(uintptr_t)e->tx[i];
        give(i, OETH_TX - 1, 0);
    }
    for (unsigned i = 0; i < OETH_RX; ++i) {
        BD(OETH_TX + i)[1] = (uint32_t)(uintptr_t)e->rx[i];
        give(OETH_TX + i, OETH_TX + OETH_RX - 1, READY);
    }
    uint32_t low = REG(MAC_ADDR0), high = REG(MAC_ADDR1);
    uint8_t *mac = e->link.mac;
    mac[0] = high >> 8;
    mac[1] = high;
    mac[2] = low >> 24;
    mac[3] = low >> 16;
    mac[4] = low >> 8;
    mac[5] = low;
    e->link.ops = &ops;
    e->link.context = e;
    REG(MODER) = RXEN | TXEN | FULLD | CRCEN | PAD;
    return true;
}

void oeth_close(oeth_t *e)
{
    REG(MODER) = 0;
    e->link.up = false;
}
