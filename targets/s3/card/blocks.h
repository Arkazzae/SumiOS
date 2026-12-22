#pragma once
#include "sd.h"

/* Synchronous transfers for the SDK file calls. Only one owner of SPI3
 * can be active. System releases the card before calling into any app. */
uint64_t blocks_start(void);
bool blocks_read(uint32_t lba, uint8_t bytes[SD_BYTES]);
bool blocks_write(uint32_t lba, const uint8_t bytes[SD_BYTES]);
void blocks_stop(void);

/* The card has one owner at a time. While it is lent to the USB drive,
 * blocks_start() answers as without a card and leaves the bus alone. Lending
 * fails while the card is started or reserved. */
bool blocks_lend(bool on);
bool blocks_lent(void);
/* For the update readers, which start the card with an sd_t of their own.
 * False while it is lent. */
bool blocks_reserve(bool on);
bool blocks_reserved(void);
