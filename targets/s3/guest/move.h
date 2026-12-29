#pragma once
/* The guest takes the place of system B, so SumiOS has to run from A. This
 * copies a running B there, under the same signed header. The next start
 * tries it as it tries an update, and B stays until A has confirmed itself.
 * After that the owner's choice can go on. */
#include "../update/ota.h"

enum { GUEST_MOVE_STEP = 4096 };

typedef struct {
    ota_header_t header;
    s3_sha256_t hash;
    const ota_io_t *io;
    uint32_t done;
    bool closed;
} guest_move_t;

/* False when the system does not run from B, or is not confirmed there. */
bool guest_move_begin(guest_move_t *m, const ota_running_t *running, const ota_io_t *io);
/* Copies up to 4 KB. 1 when there is more, 0 when A is whole and named, and
 * -1 when flash does not hold: A is then no system, and B goes on. */
int guest_move_step(guest_move_t *m);
