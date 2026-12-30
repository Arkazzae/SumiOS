#pragma once
/* The work behind the page "Boot menu" (components/shell/src/guest.c): the
 * files on the card, the two readings of one, the move of the system to slot
 * A, the guest's start and its removal, one short step a turn. What it says
 * is the link_guest_t that the shell draws, and nothing here draws.
 *
 * All of it lives in memory that the owner lends, zeroed at the opening and
 * lost at the end: the part of the app page that holds the shell's pictures,
 * which no page of Settings has. */
#include "choose.h"
#include "file.h"
#include "install.h"
#include "move.h"
#include "sumios/files.h"
#include "shell/link.h"

enum { GUEST_LISTED = 32, GUEST_PIECE = 4096 };

typedef struct {
    link_guest_t view; /* First: the shell has only this. */
    link_guest_file_t files[GUEST_LISTED];
    enum {
        GUEST_IDLE, GUEST_READS, GUEST_YIELDS, GUEST_BEGINS, GUEST_FEEDS, GUEST_BLANKS, GUEST_ENDS,
        GUEST_REMOVES, GUEST_MOVES, GUEST_RESTARTS, GUEST_LEAVES,
    } phase;
    bool fresh;    /* The phase has not had a step. */
    bool lose;     /* Apps may go for good. */
    bool touched;  /* The guest's room, or the library's pages, are no longer as they were. */
    uint32_t since, blank;
    os_file_t *source;
    guest_file_t file;
    union {
        guest_install_t install;
        guest_move_t move;
    };
    _Alignas(4) uint8_t piece[GUEST_PIECE];
} guest_page_t;

/* Why it opens, which decides what it says first. */
typedef enum {
    GUEST_PAGE_LIST,   /* From Settings or at the start. An interrupted copy comes first. */
    GUEST_PAGE_BACK,   /* The guest ended by itself. */
    GUEST_PAGE_UPDATE, /* An update needs the guest's place. */
} guest_page_why_t;

/* Nothing else may be using the card, the port or flash, see guest_page_free.
 * Reads the folder. */
void guest_page_open(guest_page_t *p, guest_page_why_t why);
/* Lets go of everything, from any state. */
void guest_page_close(guest_page_t *p);

/* Whether no app, transfer, system update, Portal or lent card is in the way. Asked
 * before the page opens and again before each work. */
bool guest_page_free(void);

/* What the owner chose. Each does nothing in a state that does not offer it. */
void guest_page_read(guest_page_t *p, unsigned file); /* LINK_GUEST_SAME for the one in view. */
void guest_page_write(guest_page_t *p, bool lose);
void guest_page_move(guest_page_t *p);
void guest_page_start(guest_page_t *p);
void guest_page_remove(guest_page_t *p);
void guest_page_stop(guest_page_t *p); /* Reading, moving or copying. */
void guest_page_list(guest_page_t *p); /* A page was read: back to the list. */

/* One piece of work, at most one erase of a sector or 16 KB of reading but
 * for four steps that phase 1's functions take whole: giving up the apps'
 * pages, the beginning, the end and the removal. True when the screen should
 * change. */
bool guest_page_step(guest_page_t *p, uint32_t now);
bool guest_page_pending(const guest_page_t *p);
