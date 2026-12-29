/* What the app remembers. */
#pragma once
#include "members.h"

enum {
    PIECE = 4096,   /* Of an answer or a file at a time. */
    WINDOW = 24576, /* The part of an article in memory. */
    TAIL = 320,     /* Room behind it for the last paragraphs. */
    ARTICLE_MAX = 4 << 20,
    SEARCH_MAX = 128 << 10,
    ROWS = 8,
    RECENT = 24,
    SETS = 4,
    HEADS = 96,
    BACK = 64,
    LINES = 12, /* Of a page, more than fit. */
    QUERY = 96,
    TITLE_SIZE = 128,
    PATH = 160,
};

typedef struct {
    uint32_t id;           /* In Wikipedia, 0 when it has not said. */
    bool copy;             /* On the card, as an article read before. */
    int8_t set;            /* Which file of articles it is in, -1 for none. */
    uint32_t offset, size; /* There. */
    char title[TITLE_SIZE], about[116];
} row_t;

typedef struct {
    char title[TITLE_SIZE];
    uint32_t changed;
} recent_t;
typedef struct {
    char name[92];
    uint32_t bytes;
} set_t;
typedef struct {
    uint32_t at;
    uint8_t level;
    char name[43];
} head_t;

/* Text on its way from Wikipedia to a plain one, see filter.h. */
typedef struct {
    uint32_t greek;
    bool greek_word, after_name;
    bool phonetic;
    uint8_t word_size, raised_size;
    char word[64];
    uint32_t raised[12];
    /* The line. */
    bool text, space, gap;
    bool maybe; /* It may be a heading and waits in `line`. */
    uint8_t line_size;
    char last;
    char line[240];
    char held[5][168]; /* Headings of the levels 2 to 6 without text so far, empty for none. */
} filter_t;

/* Finds the headings in what goes by. */
typedef struct {
    uint32_t at, line;
    bool skip;
    uint8_t size;
    char text[192];
} index_t;

typedef enum { TEXT_LINE, SECTION, SUBSECTION, TEAR } kind_t;
/* Why the text ends early. */
typedef enum { WHOLE, LINK_LOST, NO_ROOM } cut_t;
typedef struct {
    uint32_t at;
    uint16_t size;
    uint8_t y, kind;
    bool rule;
} line_t;
typedef struct {
    line_t line[LINES];
    uint8_t count;
    uint32_t from, next;
} page_t;

typedef enum { NO_REQUEST, TITLES, WORDS, ARTICLE } request_t;
typedef enum { WAITING, FOUND, NOTHING, OFFLINE, BUSY, FAILED, EMPTY } outcome_t;

typedef struct {
    /* Searching. */
    char lang[3], query[QUERY], asked[QUERY];
    outcome_t outcome;
    int64_t due;       /* When to ask about the query, 0 for not at all. */
    row_t local[ROWS]; /* What the card has. */
    row_t net[ROWS];   /* What Wikipedia has answered last. */
    uint8_t locals, nets, fresh, keep;
    uint8_t shown[ROWS], rows; /* Below ROWS from `local`, the others from `net`. */
    int row;
    bool look; /* For the query in the files of articles. */
    /* The volumes of the shelf that are out or on their way back. */
    int8_t volume, before;
    int64_t slid;

    /* The card. */
    os_folder_t *folder;
    enum { SCAN_SETS, SCAN_RECENT, SCAN_NAMES, SCANNED } scan;
    int64_t scan_since;
    int scan_at;
    set_t sets[SETS];
    recent_t recent[RECENT];
    uint8_t set_count, recents;

    /* The network. */
    request_t request;
    int64_t since;
    bool answered, offline, problem, listed;
    members_t members;

    /* The article. */
    bool reading, contents;
    row_t article;
    outcome_t state; /* WAITING until its first page is there, then FOUND. */
    bool random, done, in_text, overflow, stuck, turning, checking;
    filter_t filter;
    index_t index;
    head_t heads[HEADS];
    uint8_t head_count;
    int pick;
    os_file_t *out, *in;
    char path[PATH];
    uint32_t base;        /* Where the text starts in the file. */
    uint32_t total;       /* Of the text so far. */
    uint32_t start, size; /* The part in `text`. */
    bool filed;           /* The rest is in the file `path`. */
    cut_t cut;
    uint32_t cut_at; /* Where a line stands for what is missing. */
    uint32_t back[BACK];
    uint8_t back_count;
    page_t page;
    uint16_t out_size;
    char out_text[1024];

    int64_t said;  /* Since when something is awaited on the screen. */
    int64_t frame; /* When the piece that runs along moves again. */
    bool late;     /* It has taken long enough to say so. */
    bool stale;    /* The screen shows something older. */
    char piece[PIECE];
    union {
        char text[WINDOW + TAIL + 1];
        row_t rows_to_be[ROWS]; /* While an answer about the query arrives. */
    };
} wiki_t;
