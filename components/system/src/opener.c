#include "system/opener.h"

#include <string.h>

/* The states of a note. After the power was off the memory holds anything, so 1 and 2 will not do. */
enum {
    WAITS = 0x4E504F31, /* The asking app is still open. */
    GIVEN = 0x4E504F32, /* The other one is starting and has not asked for the path. */
    TAKEN = 0x4E504F33, /* It has. Only the way back is left. */
};

bool opener_ending(const char *from, char ending[OPENER_ENDING])
{
    int n = 0;
    for (; from[n]; n++) {
        char c = from[n];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 'a' - 'A');
        if (n == OPENER_ENDING - 1 || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
            return false;
        ending[n] = c;
    }
    ending[n] = 0;
    return n;
}

bool opener_path(const char *path, char ending[OPENER_ENDING])
{
    if (path[0] != '/' || strnlen(path, OPENER_PATH) == OPENER_PATH)
        return false;
    const char *name = path;
    while (*name == '/') {
        size_t n = strcspn(++name, "/");
        if (!n || (n <= 2 && name[0] == '.' && name[n - 1] == '.'))
            return false;
        if (!name[n])
            break;
        name += n;
    }
    const char *dot = strrchr(name, '.');
    return dot && dot != name && opener_ending(dot + 1, ending);
}

void opener_start(opener_list_t *l, const char *ending, const opener_known_t *known)
{
    l->ending = ending;
    l->known = known;
    l->count = 0;
}

static bool names_ending(const char *opens, const char *ending)
{
    for (; opens && *opens; opens += strlen(opens) + 1)
        if (!strcmp(opens, ending))
            return true;
    return false;
}

static bool in_table(const opener_list_t *l, const char *id)
{
    for (const opener_known_t *k = l->known; k->ending; k++)
        if (!strcmp(k->ending, l->ending) && !strcmp(k->id, id))
            return true;
    return false;
}

bool opener_wanted(const opener_list_t *l, const char *id, const char *opens)
{
    return names_ending(opens, l->ending) || in_table(l, id);
}

const opener_t *opener_find(const opener_list_t *l, const char *id)
{
    for (int i = 0; i < l->count; i++)
        if (!strcmp(l->list[i].id, id))
            return &l->list[i];
    return NULL;
}

static bool before(const opener_t *a, const opener_t *b)
{
    if (a->state != b->state)
        return a->state < b->state;
    if (a->official != b->official)
        return a->official;
    return strcmp(a->id, b->id) < 0;
}

static void insert(opener_list_t *l, opener_t o)
{
    if (opener_find(l, o.id))
        return;
    int at = l->count;
    while (at && before(&o, &l->list[at - 1]))
        at--;
    if (at == OPENER_LIST_MAX)
        return;
    if (l->count < OPENER_LIST_MAX)
        l->count++;
    memmove(l->list + at + 1, l->list + at, (size_t)(l->count - 1 - at) * sizeof *l->list);
    l->list[at] = o;
}

void opener_add(opener_list_t *l, const char *id, const char *name, const char *names,
                const char *opens, bool official)
{
    if (opener_wanted(l, id, opens))
        insert(l, (opener_t){id, name, names,
                             names_ending(opens, l->ending) ? OPENER_READY : OPENER_OLD, official});
}

void opener_missing(opener_list_t *l)
{
    /* An installed one was wanted as well. If it is not on the list, better ones fill that, and this
     * would come after it. */
    for (const opener_known_t *k = l->known; k->ending; k++)
        if (!strcmp(k->ending, l->ending))
            insert(l, (opener_t){k->id, k->name, k->names, OPENER_MISSING, true});
}

void opener_clear(opener_note_t *n)
{
    memset(n, 0, sizeof *n);
}

bool opener_ask(opener_note_t *n, const char *path, const char *target, const char *from,
                bool store)
{
    size_t bytes = strnlen(path, OPENER_PATH) + 1;
    size_t to = strnlen(target, OPENER_ID) + 1, back = strnlen(from, OPENER_ID) + 1;
    if (n->state == WAITS || bytes > OPENER_PATH || to > OPENER_ID || back > OPENER_ID || to == 1)
        return false;
    opener_clear(n);
    memcpy(n->path, path, bytes);
    memcpy(n->target, target, to);
    /* An app that opens a file in itself is left with one Esc, not two. */
    if (strcmp(target, from))
        memcpy(n->back, from, back);
    n->store = store;
    n->state = WAITS;
    return true;
}

const char *opener_go(opener_note_t *n)
{
    if (n->state != WAITS)
        return NULL;
    n->state = GIVEN;
    return n->target;
}

bool opener_read(opener_note_t *n, const char *id, char *path, size_t room)
{
    if (n->state != GIVEN || strcmp(n->target, id))
        return false;
    size_t bytes = strlen(n->path) + 1;
    if (bytes > room)
        return false;
    memcpy(path, n->path, bytes);
    n->state = TAKEN;
    return true;
}

bool opener_back(opener_note_t *n, const char *id, char back[OPENER_ID])
{
    bool way = (n->state == GIVEN || n->state == TAKEN) && !strcmp(n->target, id) && n->back[0];
    if (way)
        memcpy(back, n->back, OPENER_ID);
    opener_clear(n);
    return way;
}

void opener_lock(opener_note_t *n)
{
    if (n->state == TAKEN)
        opener_clear(n);
    else if (n->state == WAITS || n->state == GIVEN)
        n->back[0] = 0;
}
