/* The web front of the portal as the firmware carries it: a table that tools/portal/pack.py makes
 * from components/portal/web at build time. */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Each file is gzipped and sent as it is, with Content-Encoding: gzip. */
typedef struct {
    const char *path; /* As the browser asks for it, such as "/app.js". */
    const char *type;
    const uint8_t *data;
    uint32_t size;
    const char *etag; /* Quoted, as the header carries it. */
} portal_web_file_t;

extern const portal_web_file_t portal_web_files[];
extern const size_t portal_web_count;

/* The windows of the services the firmware has, each an extension file as the card would hold it. */
#include "portal/extension.h"
extern const portal_extension_t portal_extensions[];
extern const size_t portal_extension_count;
