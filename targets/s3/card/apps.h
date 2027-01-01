/* Every app the system knows, through the release's library
 * (system/library.h): those in the apps partition and those in /apps on
 * the card. The core has no list of its own and names none of them.
 *
 * The library owns the whole partition and keeps its shelf in the last
 * page. Code runs only from flash, so an app that is only on the card is
 * copied there when it opens, in place of apps whose exact file is still
 * on the card if flash is full.
 *
 * Writes happen only inside s3_apps_look, s3_apps_open, s3_apps_install,
 * s3_apps_remove and s3_apps_add, which run while no app is open: the
 * Portal, which goes on beside one, refuses them meanwhile. With an app open
 * s3_apps_data_add writes its data to free pages, and nobody else. Every
 * write is read back. Nothing here knows the chip: the flash, the official
 * list and the app window are the board's, so a computer can test all of
 * it. */
#pragma once

#include "system/library.h"
#include "system/opener.h"
#include "sumios/app.h"
#include "../boot/loader/image.h"
#include "../boot/loader/sha256.h"
#include "../boot/catalog/map.h"
#include "../boot/catalog/gate.h"
#include "../update/official.h"
#include "../app.h"

enum {
    S3_LIBRARY_PAGES = (S3_END - S3_APPS) / OS_APP_PAGE,
    S3_LIBRARY_BYTES = S3_LIBRARY_PAGES * OS_APP_PAGE,
    S3_LIBRARY_ENTRY = 64, /* MMU entries 64 on. The system uses 16 to 53, apps 256 to 259. */
    S3_LIBRARY_VIEW = 0x3c000000 + S3_LIBRARY_ENTRY * OS_APP_PAGE,
    /* The library's work, then the folder's entry and the open folder and
     * file. A look also offers the card's list of official apps in the
     * same memory. */
    S3_APPS_WORK = LIBRARY_WORK + 288,
};
_Static_assert(S3_LIBRARY_PAGES >= 2 && (int)S3_LIBRARY_PAGES <= (int)LIBRARY_PAGES_MAX, "library pages");
_Static_assert(S3_LIBRARY_ENTRY + S3_LIBRARY_PAGES <= 256, "library view below the app window");
_Static_assert(S3_LIBRARY_ENTRY >= 54, "library view above the system's payload");

/* What the library keeps between calls, in memory the board lends while
 * no app is open: the end of the app page. Made again from flash when it
 * was used for something else meanwhile, which takes a few milliseconds,
 * writes nothing and gives the same list. */
typedef struct {
    library_t library;
} s3_apps_state_t;
enum { S3_APPS_STATE = (sizeof(s3_apps_state_t) + 15) & ~15u };

/* The board's flash for the library's pages, at offsets from S3_APPS.
 * Transfers are word aligned and at most S3_PAGE bytes inside one flash
 * page. An erase is one sector. The view reads them at all times. */
typedef struct {
    const uint8_t *view;
    uint16_t pages;
    bool (*read)(uint32_t at, void *out, unsigned n);
    bool (*program)(uint32_t at, const void *bytes, unsigned n);
    bool (*erase)(uint32_t at);
} s3_apps_flash_t;

typedef enum {
    S3_APPS_READY,
    S3_APPS_NO_CARD,  /* Only on the card, and the card is out. */
    S3_APPS_GONE,     /* Its file is gone or damaged. */
    S3_APPS_FULL,     /* Flash holds only apps that are nowhere else. */
    S3_APPS_TOO_NEW,  /* It needs a newer system. */
    S3_APPS_TOO_OLD,  /* It was built for an older interface. */
    S3_APPS_FOREIGN,  /* Not from an official source. */
    S3_APPS_OFF,      /* The same, and the owner's switch for such apps is off. */
    S3_APPS_RESERVED, /* The same, under an id that only official apps may have. */
    S3_APPS_UNLISTED, /* In place of these three, when an official app has the id: an old
                       * version of it, or a build from somewhere else. Nobody can tell. */
    /* Only from the app host (../app.h), for a large app. */
    S3_APPS_BUSY,     /* Its memory did not get free in time. */
    S3_APPS_PORTAL,   /* The Portal over USB has its memory. */
    S3_APPS_WAIT,     /* Its memory is not free yet. Not a refusal. */
    S3_APPS_ASKS,     /* The owner has to allow it first. Not a refusal. `work` starts
                       * with an s3_apps_question_t. */
} s3_apps_open_t;

typedef struct {
    s3_apps_flash_t flash;
    /* The build's table of official packages, see gate.h. May be empty. */
    const s3_known_t *known;
    unsigned known_count;
    /* Maps the package with this pin at this flash address into the app
     * window, see map.h, and gives its descriptor or NULL. */
    const os_app_t *(*map)(const image_t *pin, uint32_t address);
    /* The stored list of official packages: s3_official and
     * s3_official_named in update/official.h. */
    bool (*listed)(const uint8_t *sha256, uint32_t size, char *id);
    bool (*named)(const char *id, uint32_t size);
    /* What the owner says to an app from outside: permit_says and permit_has
     * in permit.h. Without them, NULL, each is S3_APPS_FOREIGN. */
    s3_apps_open_t (*says)(const char *id, const uint8_t *sha256);
    bool (*allowed)(const uint8_t *sha256);
    /* Store offers from the signed list via s3_official_each. Or NULL. */
    bool (*each)(void (*entry)(void *context, const official_entry_t *entry), void *context);
    /* Offers the card's list in `work`, see s3_official_card. Or NULL. */
    void (*offer)(void *work, size_t size);
    /* When each page was last opened, LIBRARY_PAGES_MAX bytes. */
    bool (*load)(uint8_t *used);
    void (*save)(const uint8_t *used);
    void (*working)(void); /* Called often during long work. Or NULL. */
    /* S3_APPS_STATE bytes aligned to 16, or NULL while they are lent. */
    void *(*memory)(void);
    /* A count that changes each time that memory goes to something else. */
    uint32_t (*lent)(void);
    uint32_t (*random)(void); /* Where data goes, see s3_apps_data_start. Or NULL. */
} s3_apps_board_t;

/* Finds the apps in the library's pages and on the shelf. Reads flash
 * only. `board` stays the library's. `table` is the number of functions
 * in the system's table. Without the board's memory, as while an app is
 * open, the library lists nothing and opens nothing. */
void s3_apps_start(const s3_apps_board_t *board, uint16_t table);

/* Reads /apps and makes the shelf again if the folder changed. With
 * `offer`, first offers the card's list of official apps. `work` has
 * S3_APPS_WORK bytes. False when there is no card. */
bool s3_apps_look(uint8_t *work, bool offer);

/* The first `pages` pages belong to a guest (../guest/README.md) and hold no
 * app. Told before s3_apps_start, and with 0 when it is gone. */
void s3_apps_taken(unsigned pages);
/* Gives them up, see library_yield: 0 when they are free now, how many apps
 * would be lost when that is not allowed, and -1 without the board's memory
 * or when flash does not hold. After s3_apps_look. `work` has S3_APPS_WORK
 * bytes. */
int s3_apps_yield(unsigned pages, bool lose, uint8_t *work);

/* The apps, ordered by id. Their strings and
 * icons point into flash and stay valid until the generation changes. */
int s3_apps_count(void);
/* Physical pages only. Packages on the card can also appear in s3_apps_count. */
bool s3_apps_pages(uint8_t *used, uint8_t *guest, uint8_t *index);
uint32_t s3_apps_generation(void);
library_app_t s3_apps_app(int k, const char *language);
const uint8_t *s3_apps_cover(int k);
/* Its file in /apps when the card was last looked at. False without one. */
bool s3_apps_file(int k, library_cover_file_t *file);
int s3_apps_find(const char *id); /* Or -1. */

/* Copies app `k` to flash if it is only on the card, or if the card has
 * a newer version, checks it against the gate (boot/catalog/gate.h) and
 * maps it. A newer version on the card that is not on the official list
 * is not copied: the version in flash opens. A copy with the id and size
 * of an app on the list but other bytes is taken away again. `work` has
 * S3_APPS_WORK bytes. `package` is its header in the view, which stays
 * readable while the app is open.
 *
 * With the owner's switch for apps from outside on, the card's file is
 * hashed before anything is copied. One that is not official opens if it is
 * allowed, and otherwise gives S3_APPS_ASKS: no app was written or taken
 * away, and the same call copies it once its SHA-256 is allowed. */
s3_apps_open_t s3_apps_open(int k, uint8_t *work, const os_app_t **app,
                            const os_package_t **package);
/* What S3_APPS_ASKS is about. The two opens leave it in `work`, which is
 * aligned to 4 bytes, and s3_apps_install leaves none. */
typedef struct {
    uint8_t sha256[32], installed[32];
    uint32_t size;
    char id[16], version[16];
    bool replaces; /* `installed` is the build in flash that it would replace. */
    bool flash;    /* And that one may open instead, see s3_apps_open_flash. */
    bool titled;   /* An official app has the id, see S3_APPS_UNLISTED. */
} s3_apps_question_t;
_Static_assert(sizeof(s3_apps_question_t) <= S3_APPS_WORK, "the question in the library's work");
/* Opens the version in flash and leaves the card alone. */
s3_apps_open_t s3_apps_open_flash(int k, uint8_t *work, const os_app_t **app,
                                  const os_package_t **package);

/* The owner's answer to a package that is not official, or without a SHA-256
 * to its id: permit_says, with S3_APPS_UNLISTED where that says more. */
s3_apps_open_t s3_apps_says(const char *id, const uint8_t *sha256);
/* Whether these are the id, size and SHA-256 of an official package. */
bool s3_apps_official(const char *id, uint32_t size, const uint8_t sha256[32]);
/* The same source of offers for the on-device Store and USB Portal. */
bool s3_apps_offers(void (*entry)(void *, const official_entry_t *), void *context);
/* The highest version offered for this id. */
bool s3_apps_newest(const char *id, official_entry_t *newest);
/* A specific version in the signed list. An empty version selects the newest. */
bool s3_apps_offer(const char *id, const char *version, official_entry_t *offer);
/* SDK slots available to a downloaded package. */
uint16_t s3_apps_services(void);
/* The packages in flash from page *page on, which moves past the one that
 * is returned. NULL after the last. Only headers are checked, no memory is
 * used and nothing is written, so this works while an app has the board's
 * memory and the list above is empty. */
const os_package_t *s3_apps_next(unsigned *page);
/* The apps for the ending of a list that opener_start has begun, with the
 * table's. They come from flash and the shelf in it, so this works while an
 * app is open too, and of each app the version counts that would open. The
 * strings point into flash. An app is official here if its id and size are
 * on the list, which is enough for the order. Opening it checks all of it. */
void s3_apps_openers(opener_list_t *list);
/* The SHA-256 of a package in flash. Reads all of it. */
void s3_apps_digest(const os_package_t *package, uint8_t sha256[32]);
/* Whether a package in flash is official. Reads all of it. */
bool s3_apps_genuine(const os_package_t *package);
/* Whether it may start: official, or from outside and allowed, with the
 * switch on. Reads all of it. */
bool s3_apps_may(const os_package_t *package);
/* Whether it is from outside and on the owner's list, whatever the switch
 * says. The Stores offer the official version in its place. Reads all of it,
 * but nothing while that list is empty. */
bool s3_apps_outside(const os_package_t *package);
/* The network section of a package and the most bytes it can have, or
 * NULL. rules_section checks what is there. */
const char *s3_apps_network(const os_package_t *package, size_t *room);
/* Writes a whole package, official or allowed, from memory to free pages, in
 * place of another version of the app. For any other it gives the owner's
 * answer, also S3_APPS_ASKS, and writes nothing. `package` is not the
 * board's memory. */
s3_apps_open_t s3_apps_install(const uint8_t *package, uint32_t size);

/* The Portal reads the list and adds packages while the shell or an app has
 * the board's memory. It lends S3_APPS_STATE bytes aligned to 16, for the
 * list and s3_apps_add_start and _end, and calls this with NULL before it
 * uses them for anything else. */
void s3_apps_lend(void *memory);
/* Takes the app out of flash, without that memory. It is gone with the
 * first write, so a power cut leaves it whole or gone. A file of it on the
 * card stays. False when it is still there. */
bool s3_apps_remove(const char *id);
/* Adds an official package in pieces: start sees its first `have` bytes,
 * and then every byte goes through s3_apps_add, which writes it to free
 * pages. Until the end has seen that all of it is official, it is no app
 * and the version it replaces stays. Stopping halfway needs no call. */
typedef struct {
    catalog_writer_t writer;
    s3_sha256_t hash;
} s3_apps_add_t;
s3_apps_open_t s3_apps_add_start(s3_apps_add_t *a, const os_package_t *head, uint32_t have, uint32_t size);
/* The same before any byte of it is there. */
s3_apps_open_t s3_apps_add_begin(s3_apps_add_t *a, const char *id, uint32_t size);
/* The most bytes a package can have in flash now. */
uint32_t s3_apps_room(void);
/* Whether this system runs what the first bytes of a package say: READY,
 * TOO_NEW or TOO_OLD. */
s3_apps_open_t s3_apps_runs(const os_package_t *head);
bool s3_apps_add(s3_apps_add_t *a, const void *bytes, uint32_t n);
s3_apps_open_t s3_apps_add_end(s3_apps_add_t *a);

/* Data of the open app in pages that no app uses, for os_flash_room,
 * os_flash_start and os_flash_add in sumios/flash.h, which say what each of
 * these does. The pages are lent until s3_apps_data_end, and that is only a
 * note in RAM: after a restart they are free like any others, whatever is in
 * them. While there are any, adding a package is refused, as if flash were
 * full. An install that began before must have been stopped.
 *
 * A package starts with a word of its own at the start of a page, so that is
 * where data could pass for one. It never does:
 *  - Data that has this word there is refused.
 *  - Of a page, its first word is written first, alone, into an erased
 *    sector. Cut off halfway it can be any word, but erased bytes follow,
 *    which are no header.
 *  - s3_apps_erase clears the header behind that word before it erases it.
 *    An erase that is cut off can leave any word too. */
uint32_t s3_apps_data_room(uint32_t *longest);
bool s3_apps_data_start(uint32_t size);
const void *s3_apps_data_add(const void *bytes, uint32_t n);
void s3_apps_data_end(void);

/* The catalog's erase and write, on the board's flash. Exposed for tests. */
bool s3_apps_erase(uint32_t at, uint32_t size);
bool s3_apps_write(uint32_t at, const void *data, uint32_t size);
/* Allows those two to write, as an open or a look does. For tests. */
void s3_apps_writable(bool on);

/* The board's flash for the library, in flash.c. */
bool s3_library_read(uint32_t at, void *out, unsigned n);
bool s3_library_program(uint32_t at, const void *bytes, unsigned n);
bool s3_library_erase(uint32_t at);
/* Maps the app window like map_app_window, and the view again when the
 * window showed or shows the library's pages. */
void s3_library_window(unsigned page, uint32_t offset, unsigned pages);
/* Whether the package in the app window has this table, which it names itself
 * while it runs: s3_map_table in boot/catalog/map.h, from the board. */
bool s3_library_table(const os_app_t *app);
