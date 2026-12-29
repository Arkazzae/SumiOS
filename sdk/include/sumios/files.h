/* Files on the microSD card. Paths start at the root of the card: "/notes/weekend.txt". Names are
 * UTF-8.
 *
 * Reading a few kilobytes takes milliseconds, so larger work is split between several calls of
 * draw(). An app can have four files or folders open at a time. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The longest name and the longest path, in bytes. */
enum { OS_NAME_MAX = 255, OS_PATH_MAX = 511 };

/* Why the last call failed. */
typedef enum {
    OS_OK,
    OS_NO_CARD,
    OS_NOT_FOUND,
    OS_EXISTS,
    OS_FULL,   /* No space, or too many files open. */
    OS_FAILED, /* Anything else. */
} os_error_t;

os_error_t os_error(void);

typedef struct os_file os_file_t;

typedef enum {
    OS_READ,
    OS_WRITE,  /* Creates the file or empties it. */
    OS_APPEND, /* Creates the file or goes on at its end. */
    OS_TEMP,   /* os_open("", OS_TEMP). Read/write scratch space released on close or exit. */
} os_mode_t;

/* NULL on failure. A folder gives OS_NOT_FOUND for OS_READ and OS_FAILED for the others. */
os_file_t *os_open(const char *path, os_mode_t mode);

/* How many bytes were read. Less than `size` at the end of the file and on failure. */
size_t os_read(os_file_t *file, void *data, size_t size);

/* True when all of it was written. */
bool os_write(os_file_t *file, const void *data, size_t size);

bool os_seek(os_file_t *file, uint32_t position);

/* True when everything has arrived on the card. */
bool os_close(os_file_t *file);

typedef struct os_folder os_folder_t;

typedef struct {
    char name[OS_NAME_MAX + 1];
    bool folder;
    uint32_t size;
    uint32_t changed; /* Seconds since 1970 on the clock of the device, 0 if not known. */
} os_entry_t;

/* Entries come in no particular order, without "." and "..". */
os_folder_t *os_folder_open(const char *path);
bool os_folder_next(os_folder_t *folder, os_entry_t *entry);
void os_folder_close(os_folder_t *folder);

/* One file or folder. The builds differ about "/", so do not ask for it: os_space tells whether
 * there is a card. */
bool os_look(const char *path, os_entry_t *entry);
bool os_make_folder(const char *path);
bool os_rename(const char *from, const char *to);
bool os_remove(const char *path); /* A file or an empty folder. */

/* Opening a file in the app made for it. An app says in "opens" of its app.json which endings it
 * opens, see docs/reference/app-json.md. */
typedef enum {
    OS_OPENER_READY,
    OS_OPENER_OLD,     /* Installed, but its version does not open such files. */
    OS_OPENER_MISSING, /* Not installed. The Store has it. */
} os_opener_state_t;

typedef struct {
    char id[16];
    char name[32]; /* In the owner's language. */
    os_opener_state_t state;
} os_opener_t;

/* App `i` for files with this ending, such as "epub", in capitals or not. False past the last one.
 * The first one is the best. Ready ones come before old ones, and those before missing ones. */
bool os_opener(const char *ending, int i, os_opener_t *out);

/* Opens the file in the app with this id, one that os_opener gives for its ending. Works only in
 * key(), and once for a key. After key() returns this app closes as usual, and Esc in the other one
 * opens it again, from open(). For an app that is old or missing its page in the Store opens instead,
 * and nothing comes back. The path is absolute, without "." and "..", of an existing file. False
 * when nothing will happen. */
bool os_open_with(const char *path, const char *id);

/* The path of the file this app was opened with. Ask in open(): it is true once, and only in an app
 * that was opened with a file. `room` is best OS_PATH_MAX + 1. A path that does not fit gives false. */
bool os_opened(char *path, size_t room);

/* Kilobytes on the card. */
bool os_space(uint32_t *free_kb, uint32_t *total_kb);
