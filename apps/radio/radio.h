/* Radio: a dial of station covers. The stations come from a file on the card. */
#pragma once

#include "sumios.h"

#define RADIO_FILE "/radio/stations.m3u"

enum {
    COVERS = 20,      /* Drawn covers, for stations known by name. */
    LETTERS = 8,      /* Colours for the others, which show their first letter. */
    LINE_MAX = 640,   /* Bytes of a line of the file. A longer one is skipped. */
    TITLE_MAX = 95,   /* Bytes of a name. A longer one is cut between characters. */
    FILE_MAX = 65536, /* Bytes of the file that are read at most. */
    BIG = 76,         /* Covers on the dial: under it, beside it and at the edges. */
    MID = 54,
    SMALL = 34,
};

/* The colours of a background, as the system computes them from a picture: 3 rows of 5, RGB. */
typedef struct {
    uint8_t rgb[3][5][3];
} backdrop_t;

typedef struct {
    uint16_t source, title; /* Offsets into the texts. */
    uint8_t look;           /* A cover below COVERS, or COVERS + one of the letter colours. */
} station_t;

typedef enum { LIST_EMPTY, LIST_READING, LIST_READY, LIST_FAILED } list_state_t;

typedef struct {
    station_t stations[OS_TRACKS_MAX];
    char text[OS_TRACKS_TEXT];
    uint16_t used;
    uint8_t count;
    uint8_t state;             /* list_state_t */
    bool more;                 /* The file had stations that did not fit. */
    bool skipping;             /* The rest of a line that was too long. */
    uint16_t length;           /* Of `line` so far. */
    uint32_t read;             /* Bytes of the file so far. */
    char title[TITLE_MAX + 1]; /* From the last #EXTINF, for the address that follows. */
    char line[LINE_MAX];
} list_t;

typedef struct {
    uint8_t version;
    uint8_t station;
    uint8_t heard;   /* 1 when what plays has played, so a wait is a loss. */
    uint32_t played; /* list_hash of the list the system was given. */
} saved_t;

typedef struct {
    list_t list;
    os_file_t *file;
    uint32_t size; /* Of the file, to tell its end from a failure. */
    uint32_t hash;
    saved_t saved;
    int sel;      /* The station under the dial. */
    int32_t from; /* Where the dial was when it last moved, in 1/256 of a station. */
    int64_t moved, tune_at, look_at;
    os_playing_t seen;
    bool mine; /* What plays is this list. */
    bool failed, full, moving;
    bool covers, prompt, save_failed, album;
    uint8_t notice, failed_at, mark;
    uint32_t shown; /* The line under the name, to tell when it changed. */
} radio_t;

/* A cover at a size of the dial, stored like os_picture_t. */
typedef struct {
    uint16_t colours[16];
    uint8_t pixels[BIG * BIG / 2];
} cover_big_t;

typedef struct {
    uint16_t colours[16];
    uint8_t pixels[MID * MID / 2];
} cover_mid_t;

typedef struct {
    uint16_t colours[16];
    uint8_t pixels[SMALL * SMALL / 2];
} cover_small_t;

extern const os_picture_t radio_covers[COVERS];
extern const cover_big_t radio_big[COVERS];
extern const cover_mid_t radio_mid[COVERS];
extern const cover_small_t radio_small[COVERS];
extern const backdrop_t radio_backdrops[COVERS + LETTERS];
extern const backdrop_t radio_grey;
extern const uint16_t radio_letters[LETTERS];
extern const char radio_starting[]; /* The starting list, the same bytes as stations.m3u. */

/* The cover of a station by its name, ignoring case, spaces, the marks of Polish letters and the
 * dots of ё. */
uint8_t radio_look(const char *title);

/* Takes in the next `size` bytes of the file, into a list that starts as zeros. Returns false
 * once nothing more fits. */
bool list_feed(list_t *l, const char *data, size_t size);
/* The end of the file. */
void list_end(list_t *l);
/* A hash of the names and addresses, to know the list again. */
uint32_t list_hash(const list_t *l);
/* The dial without stations, on a background that is already there: a radio in the place of the
 * cover under it, or the list with its end torn off when it cannot be read. */
void radio_nothing(gfx_surface_t *s, bool unreadable);
