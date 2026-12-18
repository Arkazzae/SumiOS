/* The store: the official apps as the repository offers them, installed, updated and removed while
 * the store is open. docs/apps.md has the index it reads.
 *
 * Downloads run in a task of their own and write only into free pages. Whatever else changes the
 * installed apps happens in the screen task, in store_settle. */
#pragma once

#include <stdbool.h>

#include "shell/link.h"

/* Copies the facts if they changed since the last call, and says whether they did. The list they
 * point to stays until the next store_close. */
bool store_facts(link_store_t *out);

/* Reads the index. Wi-Fi must be on in Settings. */
void store_look(void);

/* Installs or updates app `app` of the list. */
void store_install(int app);
void store_stop(void);

/* Takes app `app` of the list away, in the next store_settle. Its values stay. */
void store_remove(int app);

/* Stops what runs and lets the list go. */
void store_close(void);

/* In the screen task, with no app in front: keeps an app that was written, takes one away, and
 * lets the list go once nothing runs. True when the installed apps changed. */
bool store_settle(void);

/* A download runs, so the daily look of system updates waits. */
bool store_busy(void);

/* An install runs, or an app was written or taken away and store_settle has not kept it yet.
 * Until then the free pages of the partition are not free, so nothing else writes there. */
bool store_writing(void);
