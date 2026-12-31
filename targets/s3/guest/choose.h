#pragma once
/* What comes after the system's own start: the desktop, the window
 * in which Esc asks for the choice of system, the choice itself, or
 * the page that says why another firmware ended. The last three answers
 * resume a choice made by a compatible loader (window.c). */
#include "record.h"
#include "start.h"

typedef enum { START_SYSTEM, START_WINDOW, START_CHOICE, START_BACK, START_MENU, START_FILES, START_SETTINGS } s3_next_t;

typedef struct {
    bool guest;    /* One is in flash. */
    bool files;    /* The last look at the card found a file for one. */
    bool keyboard; /* It answered. */
    uint16_t key;  /* Esc or Enter before the window or in it. G0 counts as Enter. */
    bool trial;    /* The system has not confirmed itself after an update. */
    bool setup;    /* The owner has not finished the first start. */
    guest_back_t back;
} s3_start_t;

s3_next_t s3_start_next(const s3_start_t *facts);

/* One record in the settings. Without it nothing was seen and nothing goes on. */
#define S3_GUEST_KEY "guest"
enum {
    GUEST_NOTE_FILES = 1,  /* The card had a file in GUEST_FOLDER. */
    GUEST_NOTE_WARNED = 2, /* The owner has read what a guest may do. */
    GUEST_NOTE_COPY = 4,   /* `name` was being copied to flash. */
    GUEST_NOTE_MOVE = 8,   /* The system moves to A first, to go on with `name`. */
};
typedef struct {
    uint8_t flags;
    char name[GUEST_NAME]; /* Of the file. Empty but with the last two. */
} guest_note_t;
void guest_note_load(guest_note_t *note);
/* Writes only what changed. False when the settings are full. */
bool guest_note_save(const guest_note_t *note);
/* Changes these flags only, and takes the name away with the last of its two. */
bool guest_note_set(uint8_t flags, bool on);

#define GUEST_FOLDER "/firmware"
/* A file that the choice lists: *.bin, without what macOS leaves beside each
 * file, and with a name that fits the record. */
bool guest_file_listed(const char *name);
/* After a look at the card that found one: whether there is a file. Reads the
 * folder up to the first. */
void guest_note_card(void);
