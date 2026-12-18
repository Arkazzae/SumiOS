/* Device only. The Portal and the public file API share the same FAT boundary. */
#pragma once

#include "ff.h"
#include "portal/path.h"
#include "portal/private.h"

static inline bool hidden_root(const FILINFO *info)
{
    if (chat_filename(info->fname) || portal_vpn_root(info->fname, strlen(info->fname)))
        return true;
#if FF_USE_LFN
    return chat_filename(info->altname) || portal_vpn_root(info->altname, strlen(info->altname));
#else
    return false;
#endif
}

/* The spelling of a short alias is chosen by whoever formatted the card. Resolve
 * the first component under the same card lock that protects the operation. */
static inline FRESULT public_root(const char *path)
{
    if (!path[1])
        return FR_OK;
    char first[PORTAL_PATH_MAX + 2];
    size_t n = strcspn(path + 1, "/") + 1;
    if (n >= sizeof first)
        return FR_INVALID_NAME;
    memcpy(first, path, n);
    first[n] = 0;
    FILINFO info = {0};
    FRESULT r = f_stat(first, &info);
    if (r == FR_NO_FILE || r == FR_NO_PATH)
        return FR_OK;
    return r == FR_OK && hidden_root(&info) ? FR_INVALID_NAME : r;
}
