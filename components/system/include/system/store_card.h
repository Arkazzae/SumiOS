/* A Store download to the card. Only the Store worker writes at a time. */
#pragma once

#include <stddef.h>

#include "shell/link.h"

typedef enum {
    STORE_CARD_MISSING,
    STORE_CARD_OWNED,
    STORE_CARD_FOREIGN,
    STORE_CARD_ERROR,
} store_card_state_t;

typedef struct {
    store_card_state_t state;
    char version[16];
    uint32_t size, crc, card;
} store_card_info_t;

typedef struct {
    const link_app_t *app; /* Kept through finish or cancel. */
    void *file;
    uint32_t mount, done, crc;
    store_card_info_t old;
    char temp[48];
} store_card_t;

bool store_card_name(const char *name, const char *id, uint32_t crc);
bool store_card_list(const link_app_t *apps, int count, store_card_info_t *out);

/* Pass the list entry even for a missing app. Finish and cancel both release the download. After a
 * successful finish, crc is the checksum of the new package. */
bool store_card_start(store_card_t *ctx, const link_app_t *app, const store_card_info_t *replace);
bool store_card_piece(store_card_t *ctx, const void *bytes, size_t size);
typedef bool (*store_card_verify_t)(void *arg, const void *bytes, size_t size);
/* verify sees the bytes read back from disk and finally (arg, NULL, 0) to check SHA-256. */
bool store_card_finish(store_card_t *ctx, store_card_verify_t verify, void *arg);
void store_card_cancel(store_card_t *ctx);
bool store_card_remove(const char *id, const store_card_info_t *old);
