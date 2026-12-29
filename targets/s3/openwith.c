#include "openwith.h"
#include <string.h>
#include "app.h"
#include "card/apps.h"
#include "home.h"
#include "preferences.h"
#include "sumios/files.h"
#include "system/catalog.h"
#ifndef S3_OPENERS_READY /* A test has its own table. */
#include "openers.h"
#endif

_Static_assert((int)OPENER_PATH == OS_PATH_MAX + 1 && (int)OPENER_ID == sizeof ((os_opener_t *)0)->id,
               "the note holds what the SDK takes");

#ifndef __XTENSA__
opener_note_t s3_open_note;
#endif

void s3_open_start(void)
{
    opener_clear(S3_OPEN_NOTE);
}

void s3_open_forget(void)
{
    if (S3_OPEN_NOTE->state)
        opener_clear(S3_OPEN_NOTE);
}

void s3_open_locked(void)
{
    opener_lock(S3_OPEN_NOTE);
}

/* ---- For apps ---- */

static void openers(opener_list_t *list, const char *ending)
{
    opener_start(list, ending, openers_known);
    s3_apps_openers(list);
}

/* As much of the name as fits, and no half of a letter. */
static void copy_name(char *out, size_t room, const char *name)
{
    size_t n = strnlen(name, room);
    if (n == room)
        for (--n; n && ((uint8_t)name[n] & 0xc0) == 0x80;)
            --n;
    memcpy(out, name, n);
    out[n] = 0;
}

bool os_opener(const char *ending, int i, os_opener_t *out)
{
    static const uint8_t states[] = {
        [OPENER_READY] = OS_OPENER_READY, [OPENER_OLD] = OS_OPENER_OLD, [OPENER_MISSING] = OS_OPENER_MISSING};
    char lower[OPENER_ENDING];
    opener_list_t list;
    if (!ending || !out || i < 0 || !opener_ending(ending, lower))
        return false;
    openers(&list, lower);
    if (i >= list.count)
        return false;
    const opener_t *o = &list.list[i];
    const char *name = o->names ? catalog_name_in(o->names, s3_preferences()->language) : NULL;
    memset(out, 0, sizeof *out);
    memcpy(out->id, o->id, strnlen(o->id, sizeof out->id - 1));
    copy_name(out->name, sizeof out->name, name ? name : o->name);
    out->state = states[o->state];
    return true;
}

bool os_open_with(const char *path, const char *id)
{
    char ending[OPENER_ENDING];
    opener_list_t list;
    os_entry_t entry;
    if (!s3_app_keyed() || !path || !id || !opener_path(path, ending))
        return false;
    /* os_look does not see what belongs to the system either. */
    if (!os_look(path, &entry) || entry.folder)
        return false;
    openers(&list, ending);
    const opener_t *o = opener_find(&list, id);
    return o && opener_ask(S3_OPEN_NOTE, path, o->id, s3_app_id(), o->state != OPENER_READY);
}

bool os_opened(char *path, size_t room)
{
    const char *id = s3_app_id();
    return path && *id && opener_read(S3_OPEN_NOTE, id, path, room);
}

/* ---- For the desktop ---- */

static void close_app(desktop_t *d)
{
    s3_app_close();
    d->lost = s3_app_lost();
    if (d->motion != MOTION_OFF)
        d->motion = MOTION_IDLE;
    s3_reselect(d); /* Opening may have copied it, and moved others. */
}

/* The view is still the closed app's, so the key held is not the new one's. */
static void start(desktop_t *d, const char *id)
{
    int k = s3_apps_find(id);
    if (k >= 0) {
        s3_select(d, APPS + (unsigned)k);
        s3_launch(d);
        return;
    }
    /* Home says so with its id. */
    s3_select(d, SYSTEM);
    memcpy(d->app, id, strnlen(id, sizeof d->app - 1));
    s3_launched(d, S3_APPS_GONE);
}

bool s3_open_asked(desktop_t *d)
{
    const char *target = opener_go(S3_OPEN_NOTE);
    if (!target)
        return false;
    close_app(d);
    if (S3_OPEN_NOTE->store) {
        d->view = HOME;
        if (d->shell)
            s3_home_open_store(d, target);
        s3_open_forget();
    } else {
        start(d, target);
    }
    return true;
}

bool s3_open_back(desktop_t *d)
{
    char back[OPENER_ID];
    if (!opener_back(S3_OPEN_NOTE, s3_app_id(), back))
        return false;
    close_app(d);
    start(d, back);
    return true;
}
