/* One shell session. Both scrollback and history disappear when it closes. */
#pragma once

#include "sumios.h"

enum {
    COLS = 28,
    ROWS = 9,
    BACK = 64,
    HISTORY = 12,
    INPUT = 512,
    PATH_SIZE = OS_PATH_MAX + 1,
    STAGES = 4,
    WORDS = 32,
    LINE = 2048,
    PREFIX = STAGES * 12,
};

typedef enum { PLAIN, DIRECTORY, PROMPT, ERROR, HINT, ACCENT } colour_t;
typedef struct {
    char text[COLS * 3 + 1];
    uint8_t colour;
} row_t;

typedef struct {
    const char *args[WORDS];
    int count;
} command_t;

enum { MATCH, FIRST, COUNT };
typedef struct {
    int kind;
    const char *pattern;
    bool invert, insensitive, number;
    bool lines, words, bytes;
    uint32_t limit, seen, selected, total_words, total_bytes;
} filter_t;

typedef struct {
    char cwd[PATH_SIZE], previous[PATH_SIZE];
    char input[INPUT], history[HISTORY][INPUT], draft[INPUT];
    int cursor, saved, recalled;
    row_t output[BACK];
    int last, used, scroll;
    int status;

    /* Only these fields live across frames of a single command. 'args' points into 'words'. */
    char words[INPUT + PATH_SIZE];
    command_t commands[STAGES];
    int stages, filters;
    filter_t pipe[STAGES];
    bool stop, all, details;
    os_folder_t *folder;
    os_file_t *file;
    char line[PREFIX + LINE + 1];
    int length;
    uint32_t back, lines_left; /* Bytes before the next backwards read in tail. */
    bool last_byte;

    /* A directory listing and a completion never run at the same time. */
    bool completing, directories;
    char token[INPUT];
    int token_at, matches;
    char common[OS_NAME_MAX + 1];
    bool directory;
} terminal_t;

extern const os_app_t app_terminal;

bool term_parse(terminal_t *t);
bool term_path(const terminal_t *t, const char *s, char out[PATH_SIZE]);
void term_completion_step(terminal_t *t);
bool term_contains(const char *text, const char *pattern, bool insensitive);
void term_print(terminal_t *t, colour_t colour, const char *text);
void term_run(terminal_t *t);
void term_complete(terminal_t *t);
void term_step(terminal_t *t);
void term_cancel(terminal_t *t);
