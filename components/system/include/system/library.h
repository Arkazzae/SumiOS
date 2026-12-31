/* Apps on the microSD card, and which of them flash keeps.
 *
 * Packages live in a folder on the card. Code runs only from flash, so the `apps` partition keeps
 * those opened last, and an app is copied there when it is opened. An app in flash whose exact
 * package is on the card may make room for another one. Any other app in flash exists nowhere else
 * and stays.
 *
 * The last page of the partition is the shelf: what the launcher and opening need of every package
 * in the folder, so that both read it straight from flash and never wait for the card. It stays
 * when the card is taken out. A shelf that was cut off or damaged counts as empty and is made
 * again. A system from before the shelf may have left an app in that page: it stays there, and the
 * shelf waits, until library_look_end finds free pages to move it to.
 *
 * Nothing here knows the device: the partition and the folder are functions, so all of it is
 * tested on a computer. */
#pragma once

#include "system/catalog.h"

enum {
    LIBRARY_PAGES_MAX = 64,  /* Of the partition, the shelf included. */
    LIBRARY_SHELF_MAX = 400, /* Packages on the shelf. */
    LIBRARY_NAME_MAX = 63,   /* Bytes of a file name. */
    LIBRARY_NEW_MAX = 16,    /* New files read in one look, see library_look. */
    LIBRARY_LIST_MAX = CATALOG_APPS_MAX + LIBRARY_SHELF_MAX,
    /* What a look keeps of the shelf, 7 bytes for each entry, and the entries of new files: the
     * look leaves those that do not fit in LIBRARY_ADDED bytes for the next one. */
    LIBRARY_LOOK = 64 + 7 * LIBRARY_SHELF_MAX,
    LIBRARY_ADDED = 2 * CATALOG_SECTOR,
    LIBRARY_WORK = LIBRARY_LOOK + CATALOG_SECTOR + LIBRARY_ADDED, /* See library_look. */
};

/* An entry of the folder. */
typedef struct {
    const char *name; /* Readable until the next call. */
    uint32_t size, changed;
    bool folder;
} library_file_t;

typedef struct {
    /* The whole partition: library_start keeps its last page for the shelf. */
    catalog_t catalog;

    /* The folder, which the owner chooses, so that a test can use one of its own. Names are of
     * entries in it. `folder` starts listing it and is false when there is no card. A card without
     * the folder has an empty one. `next` gives 1 for an entry, 0 at the end and -1 when the card
     * failed. `read` reads on from the file that `open` opened, and says how many bytes it read. */
    bool (*folder)(void);
    int (*next)(library_file_t *f);
    bool (*open)(const char *name);
    uint32_t (*read)(void *to, uint32_t size);
    void (*close)(void);

    /* What the system runs: the app interfaces and the functions of its table. */
    uint16_t api_min, api_max, table;

    /* Or NULL. Called often during long work: as a package is written to flash, with its id and
     * the bytes written of its size, and with NULL as the folder is read. */
    void (*working)(const char *id, uint32_t done, uint32_t size);

    /* When each page was last opened, higher is later and 0 is never. The owner keeps it across
     * restarts: `used_changed` says when to store it. */
    uint8_t used[LIBRARY_PAGES_MAX];
    bool used_changed;

    /* Filled in here. */
    uint16_t last;       /* The page of the shelf. */
    bool waiting;        /* An app from before the shelf is in its page. */
    uint32_t shelf;      /* Bytes of the shelf, 0 for none. */
    bool more;           /* The last look left new files for the next one. */
    uint32_t generation; /* Changes with the list, which a look started before then cannot use. */
    uint16_t count;
    uint16_t list[LIBRARY_LIST_MAX]; /* By id, see library.c. */
    uint16_t twin[CATALOG_APPS_MAX]; /* The card's version of each app in flash. */
    uint16_t copy[CATALOG_APPS_MAX]; /* The entry whose package each app in flash is, or 0. */
} library_t;

/* Finds the apps in flash and on the shelf. `catalog` has the whole partition at each call. */
void library_start(library_t *l);

/* A look at the folder, in three steps so that the card can be read on another task than the one
 * that uses the library. `work` has LIBRARY_WORK bytes and is the look's until it ends.
 *
 * library_look_start notes what the shelf holds, from flash. */
void library_look_start(const library_t *l, uint8_t *work);

/* Then library_look reads the folder, and uses nothing of the library but the functions of the
 * folder, so it may run while the list is used elsewhere. If a file was added, changed or removed
 * since the shelf was made, it reads the new and changed ones. A file that cannot be read is left
 * out until a later look can, and so are the new files past LIBRARY_NEW_MAX or LIBRARY_ADDED bytes,
 * which set `more` at the end. False when there is no card. */
bool library_look(const library_t *l, uint8_t *work);

typedef enum {
    LIBRARY_KEPT,  /* The shelf is as it was. */
    LIBRARY_MADE,  /* The shelf was made again. */
    LIBRARY_WAITS, /* The shelf waits for its page. */
    LIBRARY_AGAIN, /* The list changed since the look started: it was not used. */
} library_shelf_t;

/* Then library_look_end makes the shelf again from the look if anything changed, with flash alone.
 * It first moves an app out of the shelf's page if it can, with a card or without. Changes the
 * list. */
library_shelf_t library_look_end(library_t *l, uint8_t *work);

/* The three steps one after the other. False when there is no card. */
bool library_refresh(library_t *l, uint8_t *work);

/* The shelf without a library_t, for while the library's memory is lent. `page` is the last page of
 * the partition. library_shelf says how many bytes of it are a whole shelf, 0 for none. Then
 * library_shelved gives a package on it, from *at = 0, and is false after the last. */
typedef struct {
    const char *id, *name, *version;
    const char *names; /* As in a package, or NULL. */
    const char *opens; /* The same. */
    uint32_t size, crc;
} library_shelved_t;

uint32_t library_shelf(const uint8_t *page);
bool library_shelved(const uint8_t *page, uint32_t bytes, uint32_t *at, library_shelved_t *out);

/* Whether the card's package is the one to open and not the one in flash: a newer version, or
 * another build of the same. */
bool library_newer(const char *version, uint32_t crc, const os_package_t *flash);

/* Gives up the first `pages` pages, which end below the shelf's, for something that is no app. An
 * app there whose exact file is on the card just goes. One that is nowhere else moves to later
 * pages, in place of apps that are on the card if none are free. Returns how many could not move.
 * While there are any, and `lose` is not set, those stay with all the others, and no page is given
 * up. Otherwise 0 is returned, and catalog.taken is `pages`, which the owner sets again after each
 * start. -1 when there are not so many pages. Look at the card first. `work` has LIBRARY_WORK bytes. Changes the list. */
int library_yield(library_t *l, uint32_t pages, bool lose, uint8_t *work);

/* Everything that can be opened, one entry per id, ordered by id. */
typedef struct {
    const char *id;
    const char *name; /* In the language asked for if the app has it, otherwise in English. */
    const char *english;
    const char *version; /* Of the one that opens. */
    const uint8_t *icon; /* NULL for none. See gfx/path.h. */
    uint8_t group;       /* os_group_t */
    bool flash;          /* Opens without the card. */
    bool installed;      /* Some version of it is in flash. */
} library_app_t;

static inline int library_count(const library_t *l)
{
    return l->count;
}

library_app_t library_app(const library_t *l, int i, const char *language);

/* The cover of entry `i` in flash, or NULL. Never reads the card. */
const uint8_t *library_cover(const library_t *l, int i);

/* Copy the file's details while the shelf is still the one the user chose from. The card can
 * then be read on another task without keeping a pointer into the shelf. */
typedef struct {
    char name[LIBRARY_NAME_MAX + 1];
    uint32_t size, crc;
} library_cover_file_t;

bool library_cover_file(const library_t *l, int i, library_cover_file_t *file);
/* The same for every entry that has a file on the card, also when it opens from flash. */
bool library_card_file(const library_t *l, int i, library_cover_file_t *file);
/* Reads OS_COVER_BYTES into `to` if the package still matches and has a cover. */
bool library_read_cover(const library_t *l, const library_cover_file_t *file, uint8_t *to);

/* The entry with this id, or -1. */
int library_find(const library_t *l, const char *id);

typedef enum {
    LIBRARY_READY,
    LIBRARY_NO_CARD,
    LIBRARY_GONE,    /* The file is no longer there, or damaged. */
    LIBRARY_FULL,    /* Flash holds only apps that are nowhere else. */
    LIBRARY_TOO_NEW, /* It needs a newer system. */
    LIBRARY_TOO_OLD, /* It was built for an interface the system no longer has. */
} library_open_t;

/* Makes app `i` ready to run and gives its index in the catalog. An app in flash is ready at once,
 * unless the card has a newer version or another build of the same one: then that is copied. If the
 * copy cannot be made, the version in flash opens. Its own pages are never room for the copy, as
 * they keep it until the copy is whole. Copying changes the list. `work` has LIBRARY_WORK bytes. */
library_open_t library_open(library_t *l, int i, uint8_t *work, int *index);
