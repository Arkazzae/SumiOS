/* Paint: the state of the app and what its parts share. */
#pragma once

#include "sumios.h"

enum {
    ROW = GFX_W / 2,      /* Bytes of a row of the canvas, two pixels each, the left one high. */
    PIXELS = ROW * GFX_H, /* Bytes of the canvas. */
    COLOURS = 16,
    WHITE = 1,        /* The empty canvas and the eraser. */
    BMP_HEADER = 118, /* File and info header, then the palette. */
    BMP_SIZE = BMP_HEADER + PIXELS,
    /* The most of a header that is read: the newest info header and 16 colours. */
    HEAD_MAX = 14 + 124 + 64,
    NAME_MAX = OS_NAME_MAX - 4, /* Bytes of a name before ".bmp". */
    PATH = 10 + OS_NAME_MAX + 1,
    LIST_MAX = 256,
    POOL = 6 * 1024,
    SLOTS = 5, /* Pictures in the gallery: the chosen one and the next four. */
};

/* Colours of everything that is not the canvas. */
enum {
    NIGHT = 0x17171A,
    TILE = 0x34343B,
    QUIET = 0x77777F,
    RIM = 0x55555E,
    PALE = 0xB4B4BC,
    YELLOW = 0xFFD21F,
    WHITE_RGB = 0xFFFFFF,
    DARK = 0x111111,
};

enum { PENCIL, BRUSH, SPRAY, BUCKET, SHAPE, STAMP, TOOLS };
enum { LINE, RECTANGLE, ELLIPSE };
enum { HEART, STAR, FLOWER, SMILE };
enum { DRAW, CHOOSE, GALLERY };
enum { SCANNING, READY, UNREADABLE };
enum { LOAD_NONE, LOAD_OPEN, LOAD_THUMB };

typedef struct {
    int16_t x0, y0, x1, y1; /* x1 and y1 are not included. Empty when x0 >= x1. */
} box_t;

/* What a BMP header says, once it was checked. */
typedef struct {
    uint32_t offset;
    bool top_down;
    uint8_t map[COLOURS]; /* Index in the file to the nearest of ours. */
} bmp_t;

/* A file read into the spare canvas a part at a time. */
typedef struct {
    os_file_t *file;
    bmp_t bmp;
    uint16_t done;
    uint8_t purpose;
    bool refused; /* The file is not a picture this app can open. */
} load_t;

typedef struct {
    os_file_t *file;
    int16_t row; /* The next row to write, from the bottom up. */
} save_t;

typedef struct {
    uint16_t order[LIST_MAX]; /* Offsets in the pool, newest first. */
    uint8_t pool[POOL]; /* Per drawing four bytes of date, a mark, then the file and a zero. */
    uint16_t count, used, hidden;
    int16_t selected;
    int16_t shown[SLOTS]; /* The entry each picture shows, -1 while it is not drawn. */
    int8_t reading;       /* The picture whose file is being read, -1 for none. */
    uint8_t state, notice;
    os_error_t error;
    os_folder_t *folder;
    bool confirm, naming, full, line;
    bool yes;                    /* The second answer is chosen in a question. */
    uint16_t new_seen, new_left; /* Saves cut short met in this scan, and those left alone. */
    uint16_t losing; /* The key that, pressed again, gives up the drawing that is not saved. */
    int64_t retry_at, notice_until;
    char typed[OS_NAME_MAX + 1]; /* The new name, or the file to choose after a scan. */
} gallery_t;

typedef struct {
    uint8_t canvas[2][PIXELS];
    uint8_t now_on; /* Which canvas is shown. The other one is the undo copy, or room to read in. */
    bool undo_ready;

    uint8_t screen, tool, colour;
    uint8_t size[TOOLS]; /* Index of the size, or the kind for shapes and stamps. */

    /* The brush, in 1/256 px. Its point is a corner between pixels. */
    int32_t x, y;
    int8_t way[2];                              /* -1, 0 or 1 on each axis. */
    uint8_t arrows;                             /* Bits of the arrows that are down. */
    int64_t pressed[2];                         /* When the arrow of each axis went down. */
    int32_t gone[2];                            /* How far it has moved since then. */
    bool painting;                              /* Space is down. */
    int16_t last_x, last_y, anchor_x, anchor_y; /* In pixels. */
    int64_t sprayed, rolled;                    /* Spray and tilt are worked out up to here. */
    uint32_t spray_debt;                        /* Dots owed, in 1/65536. */

    bool tilting;
    os_tilt_t level;
    int32_t speed[2]; /* Of the rolling brush, in 1/256 px per second. */

    /* The screen. */
    box_t damage; /* Must be drawn again from the canvas. */
    box_t ring_at, preview_at;
    uint32_t ring_shown, strip_shown;
    uint8_t ring_tool, message;
    bool full, hint, hint_shown;
    int64_t bar_until, message_until, key_at;
    int64_t seen; /* The latest time the app was given. */

    /* The file. */
    char name[OS_NAME_MAX + 1]; /* The file, empty while the drawing has none. */
    bool touched, dirty, saving_wanted;
    bool opened, failed; /* Opened from Files, and whether that drawing failed to load. */
    os_error_t problem;
    int64_t changed_at, retry_at;
    save_t save;
    load_t load;

    gallery_t gallery;
} paint_t;

/* The colours of the canvas, as 0xRRGGBB. */
extern const uint32_t palette[COLOURS];

/* canvas.c */
uint8_t *canvas(paint_t *p);
int pixel(const uint8_t *c, int x, int y);
void box_add(box_t *b, int x0, int y0, int x1, int y1);
void box_join(box_t *b, const box_t *other);
/* Draws the dot of the tool at a corner between pixels and returns the pixels it may touch. */
box_t dot(paint_t *p, int x, int y);
box_t stroke(paint_t *p, int x0, int y0, int x1, int y1);
box_t spray(paint_t *p, int x, int y, unsigned dots);
box_t bucket(paint_t *p, int x, int y);
box_t stamp(paint_t *p, int x, int y);
/* A shape from corner to corner, into the canvas or, as a preview, onto the screen. */
box_t shape(paint_t *p, gfx_surface_t *screen, int x0, int y0, int x1, int y1);
int brush_radius(const paint_t *p); /* In 1/256 px, how far the tool reaches from its point. */
/* Whether a point in half pixels from the middle of a stamp belongs to it. */
bool stamp_covers(int kind, int x, int y);
extern const uint8_t sizes[TOOLS][4];
extern const uint8_t kinds[TOOLS];

/* file.c */
bool bmp_parse(const uint8_t *head, size_t size, uint32_t file_size, bmp_t *out);
void bmp_header(uint8_t out[BMP_HEADER]);
void drawing_path(char out[PATH], const char *file, const char *ending);
/* True when it changed the folder. */
bool repair(const char *file);
bool load_start(paint_t *p, const char *file, uint8_t purpose);
bool load_path(paint_t *p, const char *path, uint8_t purpose);
/* True when it is done; then `ok` says whether the spare canvas holds the picture. */
bool load_step(paint_t *p, bool *ok);
void load_stop(paint_t *p);
void save_step(paint_t *p, int64_t now);
bool save_now(paint_t *p, int64_t now);
void save_stop(paint_t *p);
uint32_t clock_seconds(void);

/* gallery.c */
void gallery_open(paint_t *p);
void gallery_close(paint_t *p);
bool gallery_key(paint_t *p, const os_key_t *key, int64_t now);
int64_t gallery_draw(paint_t *p, gfx_surface_t *s, int64_t now);

/* app.c */
/* How far an arrow held for `t` microseconds has taken the brush, in 1/256 px. The brush moves by
 * whole pixels: one at once, then after a pause from slow to fast. */
int32_t arrow_distance(int64_t t);
gfx_ink_t ink(uint32_t rgb);
void text(gfx_surface_t *s, int x, int y, const char *line, os_font_t font, gfx_align_t align,
          uint32_t colour);
const char *say_text(int id);
void start_drawing(paint_t *p, int64_t now);
void new_drawing(paint_t *p, int64_t now);
void say(paint_t *p, uint8_t message, int64_t now);
