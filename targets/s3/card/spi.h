#pragma once
#include <stdbool.h>
#include <stdint.h>

/* SPI mode 0, software CS. A NULL transmit buffer sends ones on MOSI. */
void card_spi_start(void);
void card_spi_fast(void);
void card_spi_select(bool active);
bool card_spi_transfer(const uint8_t *tx, uint8_t *rx, unsigned count);
void card_spi_stop(void);
