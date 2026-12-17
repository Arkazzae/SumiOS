/* The player's own file on the card, next to the app's. While it is open the card stays mounted
 * after the app ends. A card that goes fails it like the app's files. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool files_play_open(const char *path, uint32_t *size);
int files_play_read(void *to, size_t size); /* Bytes, 0 at the end, -1 when the card failed. */
bool files_play_seek(uint32_t at);
void files_play_close(void);
