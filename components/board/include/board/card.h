/* The microSD card, on its own SPI bus. No pin says whether a card is in, so the only way to know
 * is to talk to it. */
#pragma once

#include <stdbool.h>

#include "sdmmc_cmd.h"

/* Starts the bus and wakes the card up. False when no card answers, after about 25 ms. Until
 * card_stop the bus and the driver take about 2.6 KB. */
bool card_start(sdmmc_card_t *card);

/* Frees everything card_start took, also after it failed. */
void card_stop(sdmmc_card_t *card);
