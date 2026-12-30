#pragma once

#include <string.h>

#include "pictures/pictures.h"

/* --- From rows of the source to the screen --- */

/* Every output pixel is the mean of the source pixels under it, weighted by how much of each lies
 * there. Weights are 256ths of an output pixel, and their sum is always 256. The source goes in row
 * by row and channel by channel, so a channel may come in a lower resolution. */
typedef struct {
    uint16_t *pixels;
    uint32_t w, h;          /* The source, before it is turned. */
    uint32_t to_w, to_h;    /* All of it scaled, */
    int32_t left, top;      /* and the window into that. */
    int32_t columns, rows;
    int32_t origin, across, down; /* Where a pixel of the window lies on the screen. */
    bool clear, painted;
    bool ycc, grey; /* The channels are Y, Cb and Cr. Only the first one counts. */
    struct {
        int32_t at, step; /* In 2^-22 output pixels. */
        uint32_t sum;
    } feed[3];
    uint8_t line[3][PICTURE_W];
    uint16_t sum[3][PICTURE_W];
} sink_t;

/* `turn` is the orientation of Exif, 1 to 8. */
void picture_sink_start(sink_t *s, const picture_view_t *v, uint32_t w, uint32_t h, int turn);
/* The source pixels that the window needs, last ones not included. */
void picture_sink_needs(const sink_t *s, uint32_t *x0, uint32_t *x1, uint32_t *y0, uint32_t *y1);

/* A row of a channel: begin, feed as often as needed, end. Each value covers `unit` pixels of the
 * source, the first one from first * unit. */
void picture_sink_begin(sink_t *s, int channel, uint32_t first, uint32_t unit);
void picture_sink_feed(sink_t *s, int channel, const uint8_t *from, int stride, int count);
void picture_sink_end(sink_t *s, int channel);

/* The line covers the source rows y0 to y1. Rows come in order. */
void picture_sink_down(sink_t *s, uint32_t y0, uint32_t y1);
/* For rows out of order: the line goes to the output rows whose middle lies in source row y. */
void picture_sink_exact(sink_t *s, uint32_t y);
/* The first output row that can have its middle in source row y, or one before it. */
int32_t picture_sink_first(const sink_t *s, uint32_t y);
/* For pixels out of order: the source pixel in the middle of a column or a row of the window, and
 * one pixel of the window. */
uint32_t picture_sink_column(const sink_t *s, int x);
uint32_t picture_sink_row(const sink_t *s, int y);
void picture_sink_put(sink_t *s, int x, int y, const uint8_t rgb[3]);

/* --- A picture --- */

struct picture {
    _Alignas(8) picture_source_t source; /* What follows the structure is aligned as well. */
    uint32_t width, height; /* In the file. */
    uint8_t format, turn;
    bool lost;
    uint8_t held;  /* What the card code still has in this call, see pictures.c. */
    int32_t work;  /* Left in this step. */
    int32_t reads; /* What the card may still take in this call, whatever the file says. */
    uint32_t sector; /* The last one that was read. */
    uint32_t room; /* Bytes behind this structure, */
    uint32_t used; /* and those taken. */
    void *state;   /* Of the format, in that room. */
    picture_view_t view;
    sink_t sink;
};

/* NULL when there is no room. Aligned to 8 bytes. */
void *picture_take(picture_t *p, size_t size);

/* Reads exactly `size` bytes. False behind the end, or when the source fails, which sets `lost`. */
bool picture_read_at(picture_t *p, uint32_t at, void *data, size_t size);
/* For a jump of any length. False when the step is over on the way there: ask again in the next one.
 * Also true when the source fails, as the read behind it then does. */
bool picture_near(picture_t *p, uint32_t at);

/* A file read forwards through a buffer. */
typedef struct {
    uint8_t *data;
    uint32_t at;  /* In the file, behind the buffer. */
    uint32_t end; /* Nothing is read from here on. */
    uint16_t size, next, count;
} pieces_t;

bool picture_pieces_more(picture_t *p, pieces_t *b);
/* A buffer of up to `most` bytes, a power of two, but not less than a sector. */
bool picture_pieces_room(picture_t *p, pieces_t *b, uint32_t most, uint32_t end);

/* -1 at the end. */
static inline int next_byte(picture_t *p, pieces_t *b)
{
    return b->next < b->count || picture_pieces_more(p, b) ? b->data[b->next++] : -1;
}

static inline uint32_t pieces_at(const pieces_t *b)
{
    return b->at - b->count + b->next;
}

static inline void pieces_seek(pieces_t *b, uint32_t at)
{
    b->at = at;
    b->next = b->count = 0;
}

/* The same, but what the buffer has of it stays. */
static inline void pieces_go(pieces_t *b, uint32_t at)
{
    if (at >= b->at || at < b->at - b->count)
        pieces_seek(b, at);
    else
        b->next = (uint16_t)(at - (b->at - b->count));
}

static inline uint32_t big16(const uint8_t *p)
{
    return (uint32_t)p[0] << 8 | p[1];
}

static inline uint32_t big32(const uint8_t *p)
{
    return big16(p) << 16 | big16(p + 2);
}

static inline uint32_t little16(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8;
}

static inline uint32_t little32(const uint8_t *p)
{
    return little16(p) | little16(p + 2) << 16;
}

/* What lies under a transparent pixel. White and black drawings are both seen on it. */
enum { UNDER = 0xBF };

picture_result_t picture_jpeg_open(picture_t *p);
void picture_jpeg_view(picture_t *p);
picture_result_t picture_jpeg_step(picture_t *p);

picture_result_t picture_png_open(picture_t *p);
void picture_png_view(picture_t *p);
picture_result_t picture_png_step(picture_t *p);

picture_result_t picture_gif_open(picture_t *p);
void picture_gif_view(picture_t *p);
picture_result_t picture_gif_step(picture_t *p);

picture_result_t picture_bmp_open(picture_t *p);
void picture_bmp_view(picture_t *p);
picture_result_t picture_bmp_step(picture_t *p);
