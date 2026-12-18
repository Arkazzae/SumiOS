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
 * shelf waits, until library_refresh finds free pages to move it to.
 *
 * Nothing here knows the device: the partition and the folder are functions, so all of it is
 * tested on a computer. */
#pragma once

#include "system/catalog.h"

enum {
    LIBRARY_PAGES_MAX = 64,  /* Of the partition, the shelf included. */
    LIBRARY_SHELF_MAX = 400, /* Packages on the shelf. */
    LIBRARY_NAME_MAX = 63,   /* Bytes of a file name. */
    LIBRARY_NEW_MAX = 16,    /* New files read in one look, see library_refresh. */
    LIBRARY_LIST_MAX = CATALOG_APPS_MAX + LIBRARY_SHELF_MAX,
    LIBRARY_WORK = 2 * CATALOG_SECTOR + 4 * LIBRARY_SHELF_MAX, /* See library_refresh. */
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
    uint16_t last;  /* The page of the shelf. */
    bool waiting;   /* An app from before the shelf is in its page. */
    uint32_t shelf; /* Bytes of the shelf, 0 for none. */
    bool more;      /* The last look left new files for the next one. */
    uint16_t count;
    uint16_t list[LIBRARY_LIST_MAX]; /* By id, see library.c. */
    uint16_t twin[CATALOG_APPS_MAX]; /* The card's version of each app in flash. */
    uint16_t copy[CATALOG_APPS_MAX]; /* The entry whose package each app in flash is, or 0. */
} library_t;

/* Finds the apps in flash and on the shelf. `catalog` has the whole partition at each call. */
void library_start(library_t *l);

/* Reads the folder. If a file was added, changed or removed since the shelf was made, reads the
 * new and changed ones and makes the shelf again. A file that cannot be read is left out until a
 * later look can, and so are the new files past LIBRARY_NEW_MAX, which sets `more`. False when
 * there is no card. `work` has LIBRARY_WORK bytes. Changes the list. */
bool library_refresh(library_t *l, uint8_t *work);

/* Everything that can be opened, one entry per id, ordered by id. */
typedef struct {
    const char *id;
    const char *name; /* In the language asked for if the app has it, otherwise in English. */
    const char *english;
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

/* The cover of entry `i`, OS_COVER_BYTES as sdk/package.h has it: where it lies in flash, or read
 * from the card into `to` when the entry is not in flash and `to` is not NULL. NULL when there is
 * none, or the file on the card is not the one the shelf knows. */
const uint8_t *library_cover(const library_t *l, int i, uint8_t *to);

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
