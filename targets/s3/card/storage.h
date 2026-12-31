#pragma once
#include "shell/link.h"

/* Call from Settings with the file owners idle. A count can be abandoned.
 * A format holds the card and the file table until its last checked write. */
void storage_init(link_memory_t *m);
void storage_look(link_memory_t *m);
void storage_cancel_count(link_memory_t *m);
void storage_format(link_memory_t *m, uint32_t now);
bool storage_step(link_memory_t *m, uint32_t now);
