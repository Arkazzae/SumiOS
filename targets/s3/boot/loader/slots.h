#pragma once
#include "../../update/ota.h"
#include "trial.h"

/* Try signed slots in descending version order. With no valid update the
 * caller still has the original pinned A and the independent rescue. */
bool s3_load_slot(ota_running_t *running, const ota_io_t *io, read_fn read_flash,
                  map_fn map, uint32_t *data, uint32_t *code,
                  const volatile s3_trial_t *last, uint32_t cause);
