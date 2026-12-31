/* The covers of the project's own games for the Store. The one of a game that is installed is in
 * its package, but the Store shows it before that, and the signed list has no pictures. In flash.
 */
#include <string.h>

#include "covers.h"
#include "store_covers.h"

const ui_store_cover_t *svc_store_cover(const char *id)
{
    for (size_t i = 0; i < sizeof store_covers / sizeof *store_covers; ++i)
        if (!strcmp(id, store_cover_ids[i]))
            return &store_covers[i];
    return NULL;
}
