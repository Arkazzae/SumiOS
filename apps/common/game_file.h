/* A name from an emulator's list, or the whole path handed over by Files. */
#pragma once
#include "ui.h"

static inline const char *game_leaf(const char *name)
{
    const char *slash = strrchr(name, '/');
    return slash ? slash + 1 : name;
}

static inline bool game_given(char *name)
{
    if (os_opened(name, OS_PATH_MAX + 1) && strlen(game_leaf(name)) <= OS_NAME_MAX)
        return true;
    name[0] = 0;
    os_load("last", name, OS_NAME_MAX);
    name[OS_NAME_MAX] = 0;
    return false;
}

static inline void game_path(char *path, const char *folder, const char *name)
{
    if (*name == '/')
        strcpy(path, name);
    else
        snprintf(path, OS_PATH_MAX + 1, "%s/%s", folder, name);
}

/* FAT treats case alike. Only a direct child of the usual directory is in the list. */
static inline bool game_home(const char *path, const char *folder)
{
    while (*folder)
        if (lower(*path++) != *folder++)
            return false;
    return *path == '/' && !strchr(path + 1, '/');
}

/* In a mixed folder, keep the extension so e.g. Run.gb and Run.nes never share
 * a save. Only the original lists may replace the extension as they always did. */
static inline bool game_save_path(char *save, const char *path, bool replace, const char *suffix)
{
    const char *leaf = game_leaf(path);
    const char *end = replace ? strrchr(leaf, '.') : path + strlen(path);
    size_t n = strlen(suffix);
    if (!end || end - leaf + n > OS_NAME_MAX || end - path + n > OS_PATH_MAX)
        return false;
    memcpy(save, path, end - path);
    strcpy(save + (end - path), suffix);
    return true;
}
