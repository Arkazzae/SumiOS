/* Turns a JPEG or PNG file into the pixels of a smaller picture, a few milliseconds per call.
 *
 * Both lie in files of pages: a picture is read from one place of a file and its pixels go to
 * another, often of the same file. The Reader has decoders for its covers. These go further for the
 * web: a progressive JPEG in detail, a PNG with few colours or a clear background on any paper.
 */
#pragma once

#include "../reader/reader.h"
#include "picture_size.h"

/* What goes in and what comes out. */
typedef struct {
    os_file_t *in, *out;
    uint32_t from, size, to;
    uint8_t w, h; /* The room there is. The decoder puts the size of the picture here. */
    uint16_t paper; /* Shows where a PNG is clear. */
} picture_job_t;

/* --- Making it smaller --- */

/* Pixels of the small picture that are not finished. Each sample adds to the pixels it lies on, by
 * the area in sixteenths of a pixel each way. So every pixel ends up with a weight of exactly 256,
 * and the colours of a JPEG may come one after the other and in sizes of their own. */
typedef struct {
    uint16_t *sum;                  /* rows x w x 3 */
    uint8_t w, h, rows, next;       /* next: the first row not written yet. */
    bool photo, grey, luma, failed; /* luma: the colours are light and two differences. */
    uint16_t sw[3], sh[3];
    uint32_t step_x[3], step_y[3];
} canvas_t;

bool canvas_start(canvas_t *k, uint16_t *sum, int rows, int w, int h);
void canvas_plane(canvas_t *k, int c, int sw, int sh);
/* `n` samples of row `y` from `x` on, `stride` bytes apart. */
void canvas_add(canvas_t *k, int c, int x, int y, const uint8_t *samples, int n, int stride);
/* How many rows are finished once the plane has its rows before `y`. */
int canvas_reach(const canvas_t *k, int c, int y);
void canvas_write(canvas_t *k, int end, const picture_job_t *job);

/* --- JPEG: baseline and progressive with Huffman codes, 8 bits, 1 or 3 components --- */

enum { PHOTO_ROWS = 18, PHOTO_TABLES = 8, PHOTO_SCANS = 7, PHOTO_BLOCKS = 2048 };

/* One scan of the file, read from where its data starts. */
typedef struct {
    input_t in;
    uint32_t bits;
    uint8_t count;
    bool marker; /* The data ended at a marker, `seen`: zeros follow. */
    uint8_t seen;
    uint8_t comps, comp[3], dc[3], ac[3]; /* Components and the tables they use. */
    uint8_t shift, first, last;           /* The frequencies it has. */
    uint16_t restart_left, empty;         /* empty: blocks to come without a value. */
} photo_scan_t;

typedef struct {
    uint8_t id, h, v, q;
    uint8_t scale;     /* Samples made of each block, across and down. */
    uint8_t dc, ac[2]; /* Scans that have its mean values and its details, plus one. */
    int32_t last_dc;
    uint16_t bw, bh, row; /* Blocks when it has a scan of its own, and its place in `mean`. */
} photo_part_t;

typedef struct {
    canvas_t canvas;
    picture_job_t *job;
    uint16_t sum[PHOTO_ROWS * LARGE_W * 3];
    input_t head;
    bool skipping, decoding, progressive;
    uint8_t comps, hmax, vmax, tables, scans, known;
    uint8_t current[2][4]; /* Table of each class and number, plus one. */
    uint16_t width, height, restart, across, down, row;
    photo_part_t part[3];
    uint16_t quant[4][64];
    huffman_t table[PHOTO_TABLES];
    photo_scan_t scan[PHOTO_SCANS];
    int16_t mean[PHOTO_BLOCKS];
} photo_t;

void photo_start(photo_t *p, picture_job_t *job);
flow_t photo_step(photo_t *p);

/* Looks at a JPEG on its way. A progressive one begins with all that a small picture needs, so most
 * of it can stay on the server. */
typedef struct {
    uint8_t state, marker, at, head[16];
    uint8_t comps, mean, detail; /* A bit for each component that is there. */
    uint8_t light;               /* The last detail of the first one. */
    uint16_t left;
    uint8_t id[3];
    bool progressive, whole;
} photo_watch_t;

/* True once the rest is not needed. */
bool photo_watch(photo_watch_t *w, const uint8_t *data, size_t n);

/* --- PNG, not interlaced --- */

enum { PNG_ROW_MAX = 4864, DRAWING_ROWS = 2 }; /* 1,200 pixels with 4 bytes each fit. */

/* Written in front of the compressed pixels, which stay in one piece that way. Between them come
 * the palette and how clear each of its colours is, one byte each. */
typedef struct {
    uint16_t width, height;
    uint8_t depth, colour;
    uint16_t colours;
} drawing_head_t;
typedef uint8_t palette_t[256][3];

typedef struct {
    uint8_t stage, count, type[4];
    uint32_t left, got, size;  /* size: bytes written so far. */
    bool started, ended, card; /* card: writing failed. */
    uint8_t header[13], clear[256];
    drawing_head_t head;
    palette_t palette;
} drawing_take_t;

/* Takes the file apart on its way and writes what decoding needs. False for a broken one. */
bool drawing_take(drawing_take_t *t, const uint8_t *data, size_t n, os_file_t *out);

typedef struct {
    canvas_t canvas;
    picture_job_t *job;
    uint16_t sum[DRAWING_ROWS * LARGE_W * 3];
    drawing_head_t head;
    uint32_t row_bytes, at, y, fed;
    uint8_t step, filter, keep[8]; /* step: bytes from a pixel to the next, at least 1. */
    union {
        uint8_t row[PNG_ROW_MAX];
        /* A pixel with a palette takes a byte at most, so the end of the row is free for that. */
        struct {
            uint8_t numbers[PICTURE_MAX];
            palette_t palette;
        };
    };
    inflate_t z;
} drawing_t;
_Static_assert(PICTURE_MAX + sizeof(palette_t) <= PNG_ROW_MAX, "the palette lies behind the row");

bool drawing_start(drawing_t *p, picture_job_t *job);
flow_t drawing_step(drawing_t *p);
