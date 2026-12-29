/* A file that one app hands to another: the test says which apps there are, and which file the app is
 * opened with. The rules for a path and the note are the device's own. */
#include "stage/internal.h"
#include "stage/stage.h"

#include "system/opener.h"

#include <string.h>

static struct {
    char ending[OPENER_ENDING];
    os_opener_t opener;
} there[16];
static int count;
static char next[OPENER_PATH];         /* The file for the next app, "" for none, */
static opener_note_t given;            /* and for the open one. */
static opener_note_t asked;            /* What the open app asked for, until it closes. */
static char file[OPENER_PATH], to[OPENER_ID]; /* The same, for the test. */

/* One name does for the open app: the stage has no other. */
static const char APP[] = "app";

void stage_opener(const char *ending, const os_opener_t *opener)
{
    if (!ending) {
        count = 0;
        return;
    }
    stage_require(count < (int)(sizeof there / sizeof *there), "too many openers for the stage");
    stage_require(opener_ending(ending, there[count].ending) && opener && opener->id[0],
                  "an opener without an ending or an id");
    there[count++].opener = *opener;
}

void stage_opened(const char *path)
{
    char ending[OPENER_ENDING];
    stage_require(!path || opener_path(path, ending), "the system never hands over such a path");
    strcpy(next, path ? path : "");
}

const char *stage_asked(const char **id)
{
    static char out[OPENER_PATH];
    if (!file[0])
        return NULL;
    strcpy(out, file);
    file[0] = 0;
    if (id)
        *id = to;
    return out;
}

void stage_handed_start(void)
{
    if (next[0])
        stage_require(opener_ask(&given, next, APP, "", false) && opener_go(&given), "no room for a path");
    next[0] = 0;
}

void stage_handed_end(void)
{
    opener_clear(&given);
    opener_clear(&asked);
}

bool stage_hands(void)
{
    return opener_go(&asked);
}

/* The `i`th for this ending, in the order the test gave them. */
static const os_opener_t *opener(const char *ending, int i, const char *id)
{
    char lower[OPENER_ENDING];
    if (!opener_ending(ending, lower))
        return NULL;
    for (int k = 0; k < count; k++)
        if (!strcmp(there[k].ending, lower) && (id ? !strcmp(there[k].opener.id, id) : !i--))
            return &there[k].opener;
    return NULL;
}

bool os_opener(const char *ending, int i, os_opener_t *out)
{
    const os_opener_t *o = ending && out && i >= 0 ? opener(ending, i, NULL) : NULL;
    if (o)
        *out = *o;
    return o;
}

bool os_open_with(const char *path, const char *id)
{
    char ending[OPENER_ENDING];
    os_entry_t entry;
    if (!stage_in_key() || !path || !id || !opener_path(path, ending) || !os_look(path, &entry) ||
        entry.folder)
        return false;
    const os_opener_t *o = opener(ending, 0, id);
    if (!o || !opener_ask(&asked, path, id, APP, o->state != OS_OPENER_READY))
        return false;
    strcpy(file, asked.path);
    strcpy(to, asked.target);
    return true;
}

bool os_opened(char *path, size_t room)
{
    return path && stage_app() && opener_read(&given, APP, path, room);
}
