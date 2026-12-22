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

#ifdef S3_BOOT_APPS
/* Private read-only handle. Survives app exits and never consumes one
 * of the four SDK slots. Reads fail across an unmount. */
bool s3_stream_open(const char *path, uint32_t *size);
void s3_stream_close(void);
bool s3_stream_read(uint32_t position, void *data, size_t count);
#endif
