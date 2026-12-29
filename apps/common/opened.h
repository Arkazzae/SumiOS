#pragma once
#include "picker.h"

/* A single file from Files. Its path may be outside the usual folder or
 * beyond the first PICKS entries. The shorter name is only for the screen. */
static inline bool pick_opened(picker_t *p, char path[OS_PATH_MAX + 1])
{
    if (!os_opened(path, OS_PATH_MAX + 1))
        return false;
    p->folder = "";
    p->count = 1;
    copy_text(p->names[0], sizeof p->names[0], strrchr(path, '/') + 1);
    return true;
}

static inline os_file_t *pick_source(picker_t *p, const char *path, uint32_t *size)
{
    if (!*path)
        return pick_file(p, size);
    os_entry_t e;
    bool there = os_look(path, &e);
    p->no_card = !there && os_error() == OS_NO_CARD;
    if (!there || e.folder)
        return NULL;
    *size = e.size;
    return os_open(path, OS_READ);
}
