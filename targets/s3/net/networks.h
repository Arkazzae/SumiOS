/* The networks that Wi-Fi knows, for the Portal: http.c calls this for a
 * paired session. A build without Wi-Fi has none, nor the setting that shows
 * them. A password goes in and never comes out. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "portal/request.h"

enum { NETWORKS_BODY = 512 }; /* The longest request. */

bool networks_there(void);
/* {"max","networks":[{"id","name","locked"}]}, or 0 without the room. */
size_t networks_list(void *out, size_t room);

/* "usb":false,"wifi":{"name","bars"} of the network in use, or null, for the
 * Portal's state over Wi-Fi. */
void network_shown(char *out, size_t room);

/* What became of a request. */
typedef enum {
    NETWORKS_DONE,
    NETWORKS_INVALID, /* Not a request. */
    NETWORKS_BAD,     /* A name or a password that can be none. */
    NETWORKS_MISSING,
    NETWORKS_MANY,    /* No room for a ninth. */
    NETWORKS_UNSAVED, /* The store took no more, and nothing changed. */
} networks_t;
/* {"name","password"}, which comes back clear. */
networks_t networks_keep(void *body, size_t size);
/* The one with the id in the query. */
networks_t networks_forget(const portal_route_t *r);
