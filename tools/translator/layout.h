#pragma once

#include "sumios.h"
#include <string.h>

/* Keep the legacy, manually copied files separate from managed installations.
 * The tiny selection is the last file committed after all three hashes match. */
#define MT_DIR     "/translator/mt2"
#define MT_MANAGER "mtmodels"

enum { MT_MANUAL, MT_Q4, MT_INT8 };

static inline const char *mt_selection(bool english)
{
    return english ? MT_DIR "/enpl.use" : MT_DIR "/plen.use";
}

static inline unsigned mt_active(bool english)
{
    os_file_t *f = os_open(mt_selection(english), OS_READ);
    if (!f)
        return MT_MANUAL;
    char tag[5];
    size_t n = os_read(f, tag, sizeof tag);
    if (!os_close(f) || n != 4)
        return MT_MANUAL;
    if (!memcmp(tag, "MTQ4", 4))
        return MT_Q4;
    return !memcmp(tag, "MTI8", 4) ? MT_INT8 : MT_MANUAL;
}

static inline const char *mt_request(bool english)
{
    return english ? "/translator/enpl.smt" : "/translator/plen.smt";
}
