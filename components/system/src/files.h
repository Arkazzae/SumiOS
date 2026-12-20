/* The player's own file on the card, next to the app's. While it is open the card stays mounted
 * after the app ends. A card that goes fails it like the app's files. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sumios/files.h"

bool files_play_open(const char *path, uint32_t *size);
int files_play_read(void *to, size_t size); /* Bytes, 0 at the end, -1 when the card failed. */
bool files_play_seek(uint32_t at);
void files_play_close(void);

/* The web portal's own files, next to the app's and the player's, under the same lock. Enter returns
 * true with the card mounted and the lock held; false means no card, and the lock is let go. The
 * card stays mounted between the portal's requests while it holds it. */
bool files_portal_enter(void);
void files_portal_leave(void);
void files_portal_hold(bool on);

/* The apps folder, read from the screen task while other tasks may use the card. os_error is of
 * whichever call came last, so these say how their own call went. */
os_folder_t *files_folder_open(const char *path, os_error_t *why);
int files_folder_next(os_folder_t *folder, os_entry_t *entry); /* 1, 0 at the end, -1 failed. */

/* Lets the card go if nothing has a file or a folder open on it. */
void files_rest(void);

/* Private, single read under the card lock. */
bool files_chat(char *out, size_t capacity);

/* Private Store operations between enter and leave. Mount zero selects the current card.
 * A later call with the same token fails after a remount. No results depend on os_error. */
os_error_t files_store_enter(uint32_t *mount, uint32_t *card);
void files_store_leave(void);
void files_transferring(bool on);
bool files_store_list(void (*visit)(void *, const char *), void *arg);
bool files_store_folder(void);
void *files_store_open(const char *path, bool create, uint32_t *size);
bool files_store_read(void *file, void *data, size_t size);
bool files_store_write(void *file, const void *data, size_t size);
bool files_store_close(void *file, bool mounted);
bool files_store_seal(void *file, const char *path);
bool files_store_exists(const char *path);
bool files_store_move(const char *from, const char *to);
bool files_store_remove(const char *path);
