/* The store: the official apps as the repository offers them, installed, updated and removed while
 * the store is open. docs/apps.md has the index it reads.
 *
 * The worker uses a temporary file on the selected card or free flash pages. The screen
 * task commits the flash changes and refreshes the library before offering Open. */
#pragma once

#include <stdbool.h>

#include "shell/link.h"

/* Copies the facts if they changed since the last call, and says whether they did. The list they
 * point to stays until a new page or selection is requested or the store closes. */
bool store_facts(link_store_t *out);
/* Another reader on the screen task, without consuming change notifications. */
void store_peek(link_store_t *out);

/* Reads the index. Wi-Fi must be on in Settings. */
void store_look(void);
bool store_page(uint32_t page);
bool store_select(const char *id);

/* Installs or updates app `app` of the list. */
bool store_install(int app, uint32_t token);
void store_stop(void);

/* Removes an app from its original medium. Its saved values stay. */
bool store_remove(int app, uint32_t token);

/* Stops what runs and lets the list go. */
void store_close(void);

/* In the screen task, with no app in front: keeps an app that was written, takes one away, and
 * lets the list go once nothing runs. True when the installed apps changed. Sets
 * `refresh` if a new look at the card is needed, even if the store has closed. */
bool store_settle(bool *refresh);

/* Wait for the new shelf before offering to open a package just written to the card. */
bool store_indexing(void);
void store_indexed(bool ok, const uint16_t *listed, int count);

/* A download runs, so the daily look of system updates waits. */
bool store_busy(void);

/* An install runs, or an app was written or taken away and store_settle has not kept it yet.
 * Until then the free pages of the partition are not free, so nothing else writes there. */
bool store_writing(void);
