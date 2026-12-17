/* Between the shell and the radios and updates: their facts into a link_t, its requests out to
 * them. */
#pragma once

#include "shell/link.h"
#include "system/settings.h"

/* Starts the radios with the switches in `s`. Call it after settings_load. */
void link_start(link_t *link, const settings_t *s);

/* Copies what changed. Returns whether anything did. */
bool link_update(link_t *link);

/* Carries out a request about the radios. */
void link_ask(link_t *link, link_request_t *r);

/* For the status bar: 1 to 3 while connected, else 0. */
uint8_t link_bars(const link_t *link);
