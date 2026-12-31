#pragma once
#include "sd.h"

/* A quick format of an entire microSD. No secure erase. The caller
 * writes and checks the metadata in order, committing sector zero last. */
typedef struct {
    uint32_t length, fat, clusters, steps;
    uint8_t span, reserved, root;
    bool wide;
} card_plan_t;

bool card_plan(card_plan_t *plan, uint64_t sectors);
uint32_t card_metadata(const card_plan_t *plan, uint32_t step, uint32_t serial,
                       uint8_t out[SD_BYTES]);
