/* The release direct services (direct.c, feeds.c and api.c) on the
 * native service layer: News, Nami, Mail and FTP. Those files compile unchanged with
 * -Dcalloc=svc_direct_calloc, -Dmalloc=svc_direct_malloc and
 * -Dfree=svc_direct_free, so every block they ask for comes from a fixed
 * pool sized for their largest use. One request runs at a time, as the
 * release's job layer allows. */
#pragma once
#include <stddef.h>

void *svc_direct_calloc(size_t count, size_t size);
void *svc_direct_malloc(size_t size);
void svc_direct_free(void *p);

/* mail.c's one block (4,353 or 13,569 bytes for a message) is a lease
 * on the app page the open app lends to the service room, not a fixed
 * block: mail.c compiles with -Dmalloc=svc_lent_malloc and
 * -Dfree=svc_lent_free. NULL with nothing lent, and Mail then fails the
 * request. */
void *svc_lent_malloc(size_t size);
void svc_lent_free(void *p);

/* Blocks in use, and requests that found no block. */
unsigned svc_direct_used(void);
unsigned svc_direct_failures(void);
