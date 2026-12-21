#pragma once

/* Where disk.py puts the card in flash: in the second system slot, after
 * the rescue image. */
enum { CARD_AT = 0x3a0000 };

/* Maps the card's sectors for model_sector. */
void card_map(void);
