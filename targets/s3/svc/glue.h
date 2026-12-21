/* The release direct services (direct.c, feeds.c, api.c, mail.c and
 * ftp.c) on the native service layer: News, Nami, Mail and FTP. Those
 * files compile unchanged with -Dcalloc=svc_direct_calloc,
 * -Dmalloc=svc_direct_malloc and -Dfree=svc_direct_free (mail.c with
 * svc_lent_malloc and svc_lent_free, the same thing), so every block they
 * ask for is a lease on the page the open app lends to the service room.
 * With nothing lent the request fails. One request runs at a time, as the
 * job layer allows. */
#pragma once
#include <stddef.h>

void *svc_direct_calloc(size_t count, size_t size);
void *svc_direct_malloc(size_t size);
void svc_direct_free(void *p);
void *svc_lent_malloc(size_t size);
void svc_lent_free(void *p);

/* Blocks in use, and requests that found no room. */
unsigned svc_direct_used(void);
unsigned svc_direct_failures(void);
