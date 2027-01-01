/* Covers: a picture from the book, made small for the screens.
 *
 * The picture is first copied out of the book into the cache. JPEG and PNG are decoded from that
 * copy straight into a cover of 76 x 107, averaged as they go, and the two sizes of the shelf are
 * made from that cover. Each part works a few milliseconds per call. */
#pragma once

/* reader.h includes this after the input and the inflate that it uses. */

/* The Browser asks for a wider picture that is never cut, and shows small ones as they are. */
#ifndef PICTURE_W
#define PICTURE_W     76
#define PICTURE_H     107
#define PICTURE_WHOLE 0
#endif

enum {
    COVER_W = PICTURE_W,
    COVER_H = PICTURE_H,
    SINK_ROWS = 18,     /* Rows of the cover that one row of JPEG blocks can touch, and one more. */
    PNG_ROW = 2560,     /* Bytes of a PNG row: 853 pixels of RGB, 640 of RGBA. */
    PICTURE_MAX = 4096, /* Pixels across and down. */
    JPEG_TABLES = 6,
    DC_ACROSS = PICTURE_MAX / 8,
};

/* What info_t.cover says. */
enum { COVER_UNKNOWN, COVER_MADE, COVER_NONE };

/* The file of the cover that is `width` pixels wide: 76, 68 or 50. */
const char *cover_name(int width);

/* Pixels of a picture averaged into a cover. A part of the picture with the shape of the cover is
 * used, or the whole picture with bars when cutting it would lose too much. */
typedef struct {
    os_file_t *out;
    uint32_t *sum; /* rows x dw x 3 */
    uint16_t *hits;
    uint16_t sw, sh, x0, y0, cw, ch; /* The picture, and the part of it that is used. */
    uint8_t dw, dh, ox, oy, fw, fh;  /* The cover, and where the picture goes in it. */
    uint8_t rows;
    bool failed;
    uint16_t next;           /* The first row not written yet. */
    uint32_t step_x, step_y; /* Cover pixels per picture pixel, times 65536. */
    uint16_t line[COVER_W];
} sink_t;

/* False when the picture is smaller than the cover. */
bool sink_start(sink_t *k, uint32_t *sum, uint16_t *hits, int rows, int sw, int sh, int dw, int dh,
                os_file_t *out);
void sink_add(sink_t *k, int x, int y, int r, int g, int b);
/* Writes the rows that no picture row from `y` on can change. */
void sink_rows_done(sink_t *k, int y);
/* Writes the rest. False when the card failed. */
bool sink_end(sink_t *k);

/* --- JPEG, ITU T.81: baseline and progressive with Huffman codes, 8 bits, 1 or 3 components --- */

typedef struct {
    uint8_t count[17]; /* Codes of each length. */
    uint8_t symbol[256];
    uint16_t fast[256]; /* length << 8 | symbol for codes of up to 8 bits, else 0. */
} huffman_t;

/* One scan of the file, read from where its data starts. */
typedef struct {
    input_t in;
    uint32_t bits;
    uint8_t count;
    bool marker; /* The data ended at a marker, `seen`: zeros follow. */
    uint8_t seen;
    uint8_t comps, comp[3], dc[3], ac[3]; /* Components and the tables they use. */
    uint8_t al;
    uint16_t restart_left;
} scan_t;

typedef struct {
    uint8_t id, h, v, q;
    int32_t pred;
    uint16_t bw, bh; /* Blocks across and down when the component has a scan of its own. */
} jpeg_comp_t;

typedef struct {
    sink_t sink;
    uint32_t sum_[SINK_ROWS * COVER_W * 3];
    uint16_t hits_[SINK_ROWS * COVER_W];
    os_file_t *file;
    uint32_t size;
    input_t head;  /* Reads the markers before the pixels. */
    bool skipping; /* Data of a scan that is not needed. */
    uint8_t phase, progressive, dc_only, comps, hmax, vmax, tables, scans, covered;
    uint8_t current[2][4]; /* Table of each class and number, 1 + its place in `table`. */
    uint16_t width, height, restart, mcus_x, mcus_y, row, column;
    jpeg_comp_t comp[3];
    uint16_t qt[4][64]; /* In zigzag order. */
    uint8_t qt_set;
    huffman_t table[JPEG_TABLES];
    scan_t scan[3];
    uint8_t dc[3][2][DC_ACROSS]; /* One row of blocks at 1/8, as samples. */
} jpeg_t;

void jpeg_start(jpeg_t *p, os_file_t *file, uint32_t size, os_file_t *out);
flow_t jpeg_step(jpeg_t *p);

/* --- PNG, 8 bits a sample, not interlaced --- */

typedef struct {
    sink_t sink;
    uint32_t sum_[COVER_W * 3];
    uint16_t hits_[COVER_W];
    /* Taking the picture apart while it is copied out of the book. */
    uint8_t stage, head_len, type[4];
    uint32_t left, got;
    bool ended, card; /* card: writing failed. */
    uint8_t ihdr[13];
    uint16_t palette_len;
    uint8_t palette[768];
    /* Decoding. */
    uint32_t width, height, row_bytes, at, y, fed;
    uint8_t bpp, colour, filter, keep[4];
    uint8_t row[PNG_ROW];
} png_t;

/* Takes the chunks apart and writes the compressed pixels to `out`. False for a broken file. */
bool png_unpack(png_t *p, const uint8_t *data, size_t n, os_file_t *out);
bool png_unpacked(const png_t *p);
bool png_start(png_t *p, inflate_t *z, os_file_t *file, uint32_t size, os_file_t *out);
flow_t png_step(png_t *p, inflate_t *z);

/* --- Smaller covers for the shelf, from the large one --- */

typedef struct {
    sink_t sink;
    uint32_t sum_[COVER_W * 3];
    uint16_t hits_[COVER_W];
    os_file_t *file;
    uint16_t y;
    uint16_t row[COVER_W];
} shrink_t;

bool shrink_start(shrink_t *p, os_file_t *file, os_file_t *out, int w, int h);
flow_t shrink_step(shrink_t *p);
