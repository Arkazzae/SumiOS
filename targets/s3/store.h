#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Stable key numbers in the native format. A zero-length value deletes a key. */
enum {
    S3_NOTE, S3_DURATION, S3_QR_FIRST, S3_QR_PLACE = S3_QR_FIRST + 16,
    S3_KEYS, S3_NOTE_MAX = 512, S3_QR_MAX = 6 + 4 + 401 + 64 + 32 + 64,
};
size_t s3_load(unsigned key, void *data, size_t capacity);
bool s3_save(unsigned key, const void *data, size_t size);
unsigned s3_qr_key(const char *name); /* S3_KEYS for an unknown name. */

#define S3_SYSTEM_ID "!system"
#define S3_PLAYED_ID "!played" /* Seconds of each game, by its id. */
#define S3_FRESH_KEY "fresh" /* After a reset, until the first start is done. */
#define S3_TAKEN_KEY "taken" /* Apps that may not connect, see svc/access.h. */
#define S3_PERMIT_KEY "permit" /* Apps from outside that may start, see card/permit.h. */
#define S3_DISPLAY_KEY "display"
enum { S3_DISPLAY_BYTES = 7 };
#define S3_HOME_KEY "home"
#define S3_AUTOMATIC_KEY "automatic" /* The clock is kept right, 1 when absent. */
enum { S3_HOME_BYTES = 6 };

/* SDK values live in a separate namespace for each package. The numbered
 * keys above are values of the id "qr", as volumes have them since before
 * there were namespaces. */
size_t s3_app_load(const char *id, const char *name, void *data, size_t capacity);
bool s3_app_save(const char *id, const char *name, const void *data, size_t size);
size_t s3_store_free(void); /* Remaining bytes for application records. */

enum s3_storage { S3_RAM, S3_FLASH, S3_PENDING, S3_FAILED };
enum s3_storage s3_storage(void);

#ifdef S3_FLASH_STORE
/* Mount scans one bank at a time in word-aligned memory. The primary
 * borrows the framebuffer. Flush runs outside application callbacks. */
enum { S3_STORE_SCRATCH = 12 * 1024 };
bool s3_store_mount(void *scratch, size_t capacity);
bool s3_store_flush(void);
/* Factory reset: takes every value away, in RAM and in all banks, so that
 * nothing is left to read from flash either, and leaves S3_FRESH_KEY to
 * ask for the first start. A cut at any point leaves the
 * old store whole or lets the next mount finish. False when the volume is
 * not ours or flash failed: then values are gone from RAM only. */
bool s3_store_erase(void);
#endif
