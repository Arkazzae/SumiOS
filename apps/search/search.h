/* What the app remembers. */
#pragma once
#include "../common/russian.h"
#include "../qr/qr.h"
#include "clean.h"
#include "json.h"

enum {
    PIECE = 4096, /* Of an answer at a time. */
    ANSWER_MAX = 512 << 10,
    HITS = 10,
    FEW = 3, /* Results that are enough to show the list. */
    RECENT = 8,
    QUESTION = 96,
    TITLE_SIZE = 96,
    ADDRESS = 368, /* One more than the largest code holds. */
    ABOUT_SIZE = 240,
    SUMMARY_SIZE = 1024,
};

typedef struct {
    bool cut; /* The address was longer. */
    char title[TITLE_SIZE]; /* Empty when there is none: the domain stands in for it. */
    char url[ADDRESS], about[ABOUT_SIZE];
} hit_t;

typedef enum {
    FIELD,
    WAITING,
    LIST,
    HIT,
    CODE,
    NOTHING,
    OFFLINE,
    REFUSED,
    FAILED,
} screen_t;

typedef struct search search_t;
/* Somebody who answers. */
typedef struct {
    const char *name;
    /* The address of the request, false when there is nothing to ask. */
    bool (*url)(char *out, size_t room, const char *question);
    void (*start)(search_t *a);
    void (*feed)(search_t *a, const char *piece, size_t n);
    bool (*whole)(const search_t *a); /* After the last piece: nothing was missing. */
} source_t;

struct search {
    screen_t screen;
    char query[QUESTION]; /* In the field. */
    char asked[QUESTION];
    char recent[RECENT][QUESTION];
    uint8_t recents;
    int at; /* The chosen question or row, -1 for the field or for the summary. */

    /* The answer. */
    uint8_t count; /* Complete ones. The next is on its way. */
    hit_t hits[HITS];
    bool summarized;
    struct {
        bool cut;
        char title[TITLE_SIZE], url[ADDRESS], about[SUMMARY_SIZE];
    } summary;

    /* The request. */
    const source_t *from; /* NULL for none. */
    uint16_t status;
    bool strange;                  /* Not what the source sends. */
    bool titled, ambiguous, found; /* The page of Wikipedia. */
    json_t json;
    cleaner_t cleaner;

    /* The screen. */
    bool touched; /* The owner has moved in the list, so nothing there may jump. */
    int scroll;   /* Of the list. */
    int down;     /* Of the text of one result. */
    bool coded;   /* `qr` has the address of the open result. */
    bool stale;
    int64_t said; /* When the question was asked. */
    int64_t frame;
    qr_t qr;
    char piece[PIECE];
};
