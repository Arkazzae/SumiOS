#pragma once
#include "sumios/files.h"

/* Called on every app exit, including G0 and app-requested close. An OS_WRITE
 * file still open is dropped, an OS_APPEND one keeps what was written. */
void s3_files_release(void);

/* The last time the card was looked for, it answered but held no FAT16 or
 * FAT32: exFAT, another format or none. */
bool s3_card_foreign(void);

/* Private writer without a directory entry. Only finish with a free
 * path publishes the chain. Closing or passing NULL discards it. */
os_file_t *s3_temp_open(void);
bool s3_temp_finish(os_file_t *file, const char *path);
/* The same, but the chain also takes the place of a file at path. One
 * sector of the folder is written for that, so a power cut leaves either
 * the whole old file or the whole new one. */
bool s3_temp_replace(os_file_t *file, const char *path);

/* For the Portal. A place in a folder stays valid while files come and
 * go: 0 at the start, else what file_place gave between two entries. */
uint32_t file_place(const os_folder_t *folder);
void file_resume(os_folder_t *folder, uint32_t place);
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
