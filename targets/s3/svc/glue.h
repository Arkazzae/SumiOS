/* The release direct services (direct.c, feeds.c and api.c) on the
 * native service layer: News and Nami. Those files compile unchanged with
 * -Dcalloc=svc_direct_calloc, -Dmalloc=svc_direct_malloc and
 * -Dfree=svc_direct_free, so every block they ask for comes from a fixed
 * pool sized for their largest use. One request runs at a time, as the
 * release's job layer allows. */
#pragma once
#include <stddef.h>

void *svc_direct_calloc(size_t count, size_t size);
void *svc_direct_malloc(size_t size);
void svc_direct_free(void *p);

/* Blocks in use, and requests that found no block. */
unsigned svc_direct_used(void);
unsigned svc_direct_failures(void);
