/* The state of the app, shared by its screens. */
#pragma once

#include "reader.h"

enum { SHELF, BOOK, PAGE, CONTENTS };
enum { SCAN_START, SCAN_LOAD, SCAN_FOLDER, SCAN_DONE };
enum { SLOTS = 4 }; /* Covers on the shelf: the chosen one and three after it. */

typedef struct {
    uint32_t start; /* Of the page on the screen. */
    uint16_t length;
    uint8_t before;
    char text[PAGE_AHEAD + 512];
} page_text_t;

typedef struct {
    uint8_t screen, back; /* Where Esc goes from the contents. */
    uint8_t scan;
    trouble_t notice; /* Said on the shelf instead of a title, until the shelf moves. */
    bool redraw, converting, place_dirty, shelf_dirty;
    int64_t turned; /* When the last page was turned, to save the place a moment later. */

    /* The shelf. Its list is in work.job.t.shelf while the shelf is on the screen. */
    os_folder_t *folder;
    os_file_t *names;
    uint16_t count, chosen, named;
    uint8_t drawn, needs_about;
    bool about;

    /* The book that is open. */
    char name[OS_NAME_MAX + 1];
    bool handed; /* Esc returns to the app that opened this book. */
    uint32_t book;
    info_t info;
    uint32_t page, offset;
    uint16_t chapter, top;
    uint16_t shown, shown_top; /* What the contents on the screen show. */
    bool started;              /* It has a place. */

    uint16_t row[COVER_W]; /* Of a cover, while it is drawn. */
    union {
        job_t job;
        page_text_t page;
    } work;
} app_t;

/* Colours of the approved screens. */
typedef struct {
    uint16_t paper, ink, dim, track, line;
} colours_t;

colours_t colours(void);

/* The shelf: loading, scanning /books, its order, and its file. */
void shelf_start(app_t *a);
void shelf_step(app_t *a);
void shelf_save(app_t *a);
/* The file name of entry `i` of the list. False when the card failed. */
bool shelf_name(app_t *a, uint16_t i, char *out);
/* Puts the book that is open first, with how far it was read. */
void shelf_touch(app_t *a);
void sort_key(char *key, const char *title);

/* Covers, drawn from the cover file or made from the title. */
void draw_cover(app_t *a, gfx_surface_t *s, uint32_t book, const info_t *info, const char *name,
                int x, int y, int w, int h, int radius);
