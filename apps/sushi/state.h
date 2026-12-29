/* What Sushi remembers while it is open. Everything lies in one structure, and the screens share
 * three buffers: `data` is what the owner put on the plate, `result` what the steps made of it, and
 * `work` belongs to whoever is on the screen. */
#pragma once
#include "../common/beside.h"
#include "../common/russian.h"
#include "../qr/qr.h"
#include "ops.h"

#define T0(id) text_in(os_language(), (text_t)(id))

enum {
    AT_START,
    AT_TYPE,
    AT_VALUE,
    AT_STEPS,
    AT_BELT,
    AT_SHIFT,
    AT_KEY,
    AT_BROKEN,
    AT_MAKE,
    AT_SERVE,
    AT_CODE,
    AT_NAME,
    AT_COMPUTER,
    AT_FILES,
    AT_CUT,
    AT_NOTE,
    AT_HISTORY,
    AT_RECIPES,
    AT_INBOX,
};

enum {
    NO_OP = OPS,       /* In place of an operation: none, */
    HEAD_OF_FILE = OPS, /* and on the belt of a large file: its first bytes. */
    PEEK = 64,         /* Bytes of a preview, with the zero. */
    NAME_MAX_ = 48,    /* Of a file on the plate or a recipe. */
    HEAD_MAX = 840,    /* The first line of a session with seven steps and the longest keys. */
    KEPT_MAX = 200,    /* Sessions on the card. */
    LAST_MAX = 1000,   /* Bytes of the session kept without a card. */
    VISIBLE = 3,       /* Rows of a list with pieces. */
};

/* What is known about an operation on the belt. */
enum { UNTRIED, FITS, REFUSED, TOO_LONG };

/* Where typing into the computer is. */
enum { READY, SENDING, DONE, STOPPED, LOST };

/* The pictures of AT_NOTE. */
enum { NOTE_CARD, NOTE_PLATE, NOTE_CRACKED };

/* One session or recipe in a list. */
typedef struct {
    uint32_t id; /* 0: nothing is known yet. */
    bool damaged;
    uint8_t steps;
    uint8_t op[STEPS_MAX], off[STEPS_MAX];
    char line[PEEK];
} bill_t;

typedef struct {
    _Alignas(8) uint8_t data[DATA_MAX];
    _Alignas(8) uint8_t result[DATA_MAX];
    _Alignas(8) uint8_t work[DATA_MAX];
    int n, out;
    uint8_t screen, from;
    int64_t now, moved; /* `moved` is when the last animation began. */

    /* The session. */
    step_t step[STEPS_MAX];
    uint8_t steps, at;
    uint8_t sum;    /* The hash of a large file that became the data, or NO_OP. */
    bool loaded;    /* Not typed: Backspace does not lead to the field. */
    bool waiting;   /* A recipe without data. */
    bool made, served, changed;
    uint32_t number; /* In the history, 0 until it is there. */
    char name[NAME_MAX_];

    int8_t broke; /* The step that stopped the recipe, or -1. */
    int why, bad; /* Its answer. */
    step_t guess;
    bool guessed;
    char peek[PEEK]; /* What the guess gives, or the recipe. */
    bool hex;
    uint8_t act;  /* What the sticks hold on the tray. */
    int scroll, lines;

    /* The belt. */
    uint8_t row[OPS + 1], order[OPS + 1], state[OPS + 1];
    char preview[OPS + 1][PEEK];
    uint8_t rows, ordered;
    bool coming; /* The belt comes in, and its order is being found. */
    uint8_t tried, batch;
    int64_t coming_from, last_picture, frame;
    int pick;
    double belt; /* Where it is, in rows. */
    char filter[24];
    uint8_t size[MAKES]; /* Which of its sizes each generator has. */

    /* Lists and menus. */
    int menu, first, count, used, hidden;
    bool asking, yes, reading;
    int64_t since; /* When reading or waiting began. */
    os_folder_t *folder;
    bill_t bill[VISIBLE];
    bool wiping, only_last;
    bool examples, unread;
    uint32_t half; /* A session that was being written when the power went, or 0. */

    /* Files. */
    char path[OS_PATH_MAX + 1], back_to[NAME_MAX_];
    char large[OS_PATH_MAX + 1];
    uint32_t large_size, large_changed;
    bool sums;
    os_file_t *file;
    sum_t adding;
    uint32_t cut;
    uint32_t inbox;
    int note, note_hint;
    uint8_t note_scene;

    /* Serving. */
    int says[4]; /* A text instead of the usual one at the right of a row, 0 for none. */
    char wrote[2][NAME_MAX_]; /* The picture of the code, and the file. */
    char field[NAME_MAX_];

    /* Typing into a computer. */
    uint8_t way, typing, tries;
    bool allowed, open, down, leaving;
    int sent, signs, all, unknown;
    int64_t drawn, moving, ask;
} app_t;

_Static_assert(sizeof(app_t) <= 44 * 1024, "the app has at most 44 KB");

/* Lists and menus take the arrows from ; , . and /, and in Russian ask for characters too, so that
 * the first letter is in the right layout. */
static void go(app_t *a, int screen)
{
    a->screen = (uint8_t)screen;
    a->asking = false;
    if (screen == AT_START || screen == AT_VALUE || screen == AT_BELT)
        list_typing();
    else
        os_typing(screen == AT_TYPE || screen == AT_KEY || screen == AT_NAME);
}

static bool idle(const app_t *a)
{
    return a->now - a->moved >= 260000;
}

/* The hash of a large file takes the place of a step on the board. */
static int pieces(const app_t *a)
{
    return a->steps + (a->sum != NO_OP);
}

static bool full_board(const app_t *a)
{
    return pieces(a) >= STEPS_MAX;
}
