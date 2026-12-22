/* The Store over the network on the native build: the release Store's worker on a
 * fiber. It reads a source's sumios.json (docs/apps.md) and installs a
 * package where the board keeps it.
 *
 * The board pins each package it takes by size and SHA-256. An offer is
 * installable only when the version this system runs is exactly the pinned
 * package. The interactive board does not link this Store yet: its library
 * (../card/apps.h) knows apps by id, and this one by a number. The same checks as the release follow on the downloaded
 * bytes: length, SHA-256 against the offer, and the package header's
 * magic, size, id and version against the offer.
 *
 * Calls return at once. One job runs at a time on a task from the pool in
 * tasks.c. Nothing installs by itself. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "shell/link.h"
#include "../boot/loader/image.h"

/* The official source, as the release has it. Packages are relative to it. */
#ifndef SVC_STORE_SOURCE
#define SVC_STORE_SOURCE "https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/"
#endif

enum {
    SVC_STORE_PACKAGES = 32, /* pinned packages a board may name */
    SVC_STORE_SOURCE_MAX = 160,
};

/* What only the board has. Index i is the board's package number. */
typedef struct {
    const char *const *names;    /* package ids in pin order */
    unsigned count;
    const image_t *(*pin)(unsigned i);
    /* A copy that matches the pin is in flash already. NULL: unknown. */
    bool (*present)(unsigned i);
    /* Room for one whole package in RAM, NULL while it is lent elsewhere. */
    uint8_t *(*buffer)(unsigned size);
    /* Writes a checked package to flash. */
    bool (*stage)(unsigned i, const uint8_t *bytes);
} svc_store_board_t;

/* One pinned package as the index offers it. */
typedef struct {
    char version[16];  /* offered, or "" when the index has none */
    uint8_t state;     /* link_app_state_t: TOO_NEW when it is not the pinned package */
} svc_store_offer_t;

void svc_store_bind(const svc_store_board_t *board);

/* Copies the facts if they changed since the last call. `apps` stays
 * NULL: svc_store_offer has the offers. `count` is the pinned packages the
 * index offers, `total` every valid offer, `app` the package an install is
 * about. */
bool svc_store_facts(link_store_t *out);
const svc_store_offer_t *svc_store_offer(unsigned i);

/* Reads the index of `source`, an https:// address ending in /, or the
 * official one for NULL. */
bool svc_store_look(const char *source);
/* Installs package i from the source of the last look. */
bool svc_store_install(unsigned i, uint32_t token);
void svc_store_stop(void);
void svc_store_close(void);
/* A job runs, so the daily look for system updates waits. */
bool svc_store_busy(void);
