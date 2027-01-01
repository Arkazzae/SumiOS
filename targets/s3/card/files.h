#pragma once
#include "sumios/files.h"

/* Called on every app exit, including G0 and app-requested close. An OS_WRITE
 * file still open is dropped, an OS_APPEND one keeps what was written. Only
 * the caller's own files are closed, and the volume stays mounted while the
 * Portal or the rest of the system has any open. */
void s3_files_release(void);
/* The same, but the files from s3_temp_open stay open, for an app that goes on
 * as its other table. */
void s3_files_release_named(void);
/* Clears the buffers that no open file needs, after a file with a secret. */
void s3_files_wipe(void);

/* The Portal works between the turns of the shell and an app, and has a table
 * of open files of its own. In front of its work it calls this with true and
 * OS_OK, and after it with false and what the first call gave: the error that
 * os_error() has for the others. Neither side can use a handle of the other,
 * and a file that one has open is busy for both. */
os_error_t s3_files_guest(bool on, os_error_t error);

/* The system has one file or folder of its own, for a screenshot. Its `room` of
 * S3_FILES_OWN bytes, aligned to 8, is lent by the caller from before the
 * first turn until s3_files_release has run in the last one, then NULL. A turn
 * begins with true and OS_OK and ends with false and what the first call gave,
 * as for the Portal. None may begin within one of the Portal. */
enum { S3_FILES_OWN = 928 };
void s3_files_own(void *room);
os_error_t s3_files_turn(bool on, os_error_t error);

/* The table of open files as memory for the owner of a lent card, zeroed and
 * aligned to 8 bytes. NULL unless blocks_lend(true) holds and no file is
 * open. Nothing here touches it until s3_files_return, which clears it and
 * comes before blocks_lend(false). A handle from before stays invalid. */
void *s3_files_lend(unsigned size);
void s3_files_return(void);

/* The last time the card was looked for, it answered but held no FAT16 or
 * FAT32: exFAT, another format or none. */
bool s3_card_foreign(void);
/* Reads from the card now. Looking at "/" need not, and so may miss that the
 * card was taken out. os_error() is OS_NO_CARD without one. */
bool s3_card_here(void);

/* Whether a file named .app came, went or changed on the card since the last
 * call, whoever did it: the Portal, an app or the system. */
bool s3_files_packages(void);

/* Private writer without a directory entry. Only finish with a free
 * path publishes the chain. Closing or passing NULL discards it. */
os_file_t *s3_temp_open(void);
bool s3_temp_finish(os_file_t *file, const char *path);
/* Bytes that were written, for a check before the file gets its name. */
bool s3_temp_read(os_file_t *file, uint32_t at, void *data, size_t size);
/* As s3_temp_finish, but the chain also takes the place of a file at path. One
 * sector of the folder is written for that, so a power cut leaves either
 * the whole old file or the whole new one. */
bool s3_temp_replace(os_file_t *file, const char *path);

/* For the Portal. A place in a folder stays valid while files come and
 * go: 0 at the start, else what file_place gave between two entries. */
uint32_t file_place(const os_folder_t *folder);
void file_resume(os_folder_t *folder, uint32_t place);
/* os_seek for a file that is read, in steps: reading at a place far into a
 * file of many small clusters first looks up each one before it. A call
 * reads at most FILE_REACH sectors of the table. 1 once it is there, 0 to be
 * called again, -1 with os_error(). */
enum { FILE_REACH = 8 };
int file_reach(os_file_t *file, uint32_t position);
/* An open file keeps this one from being changed. */
bool file_held(const char *path);
/* Whether the card can store every name on this path. */
bool file_storable(const char *path);
/* os_space without its long count on a card that does not say how much is
 * free: false with OS_OK while that goes on, a little in every call. */
bool volume_space(uint32_t *free_kb, uint32_t *total_kb);

#ifdef S3_BOOT_APPS
/* Private read-only handle. Survives app exits and never consumes one
 * of the four SDK slots. Reads fail across an unmount. */
bool s3_stream_open(const char *path, uint32_t *size);
void s3_stream_close(void);
bool s3_stream_read(uint32_t position, void *data, size_t count);
#endif
