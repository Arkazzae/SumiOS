/* Screen task only. No pointer to an offer ever leaves this task. */
#pragma once

#include "portal/settings.h"
#include "portal/store.h"
#include "shell/link.h"

void web_store_seed(uint32_t seed);

/* Release the browser's selection when the device needs the Store or memory. */
void web_store_release(link_store_t *shown);
void web_store_tick(link_store_t *shown, int64_t now, bool portal_on);
portal_result_t web_store_exchange(link_store_t *shown, portal_store_request_t *r, int64_t now,
                                   bool local);
