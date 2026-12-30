/* Which app opens a file, and the note that hands the file from one app to the other. Everything here
 * is plain memory: the system finds the apps, keeps the note and starts them. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    OPENER_ENDING = 5, /* Bytes of an ending with its zero, */
    OPENER_ID = 16,    /* of an id, */
    OPENER_PATH = 512, /* and of a path, OS_PATH_MAX and the zero. */
    OPENER_LIST_MAX = 12,
};

/* Whether an app may hand over a file with this path: absolute, of names only, so nothing empty, "."
 * or "..", and with an ending of 1 to 4 letters or digits. `ending` gets it in lower case. Whether the
 * file is there, and is not the system's, is for the caller to find out. */
bool opener_path(const char *path, char ending[OPENER_ENDING]);

/* `from` as an ending in lower case, or false when it cannot be one. Without the dot. */
bool opener_ending(const char *from, char ending[OPENER_ENDING]);

/* An app of the project and an ending it opens, from its app.json. A table of these is ordered by
 * ending, then id, and its last row has NULLs. tools/apps/openers.py makes it. */
typedef struct {
    const char *ending, *id, *name;
    const char *names; /* As in a package, see sdk/package.h, or NULL. */
} opener_known_t;

typedef enum {
    OPENER_READY,
    OPENER_OLD,     /* Installed, but a version that does not name the ending. */
    OPENER_MISSING, /* Not installed. */
} opener_state_t;

typedef struct {
    const char *id, *name, *names;
    opener_state_t state;
    bool official;
} opener_t;

/* The apps for one ending: the ready ones, then the old, then the missing. In each part the official
 * ones come first, and then the id decides. Past OPENER_LIST_MAX the last ones are left out. */
typedef struct {
    const char *ending;
    const opener_known_t *known;
    int count;
    opener_t list[OPENER_LIST_MAX];
} opener_list_t;

void opener_start(opener_list_t *l, const char *ending, const opener_known_t *known);

/* Whether an installed app belongs on the list: it names the ending in `opens`, which is as in a
 * package or NULL, or the table has it for the ending. */
bool opener_wanted(const opener_list_t *l, const char *id, const char *opens);

/* Adds an installed app, the version that would start. An app that is not wanted, or is on the list
 * already, changes nothing. */
void opener_add(opener_list_t *l, const char *id, const char *name, const char *names,
                const char *opens, bool official);

/* After every installed app: adds those of the table that are not on the list. */
void opener_missing(opener_list_t *l);

/* The app with this id, or NULL. */
const opener_t *opener_find(const opener_list_t *l, const char *id);

/* A file on its way from one app to another, and the way back. It lies in memory that keeps its
 * contents over a restart, so it is cleared at every start, and nothing in it counts unless `state` is
 * one of the three values opener.c gives it. */
typedef struct {
    uint32_t state;
    uint32_t store;         /* 1 when the target's page in the Store is to open, not the target. */
    char target[OPENER_ID]; /* The app the file is for, */
    char back[OPENER_ID];   /* and the one that opens again after it, "" for none. */
    char path[OPENER_PATH];
} opener_note_t;

void opener_clear(opener_note_t *n);

/* `from` asks for the file to be opened in `target`, or for its page in the Store. False when a text does not fit, or when a file
 * waits already, which stays as it is. An app that has been opened with a file can hand over
 * another one. The way back is then to it, and the earlier way back is forgotten. */
bool opener_ask(opener_note_t *n, const char *path, const char *target, const char *from,
                bool store);

/* The app to start for the file that waits, or NULL. The file is that app's from here on. */
const char *opener_go(opener_note_t *n);

/* Gives the path to the app it is for, once. False for any other, and when `room` is too small. */
bool opener_read(opener_note_t *n, const char *id, char *path, size_t room);

/* The app `id` was closed by its owner. True with the app to go back to, once, in `back`. The note is
 * cleared in any case. */
bool opener_back(opener_note_t *n, const char *id, char back[OPENER_ID]);

/* The screen was locked. The app the file is for still gets it, but there is no way back. */
void opener_lock(opener_note_t *n);
