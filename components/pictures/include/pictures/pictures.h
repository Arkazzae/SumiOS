/* Opens JPEG, PNG, GIF and BMP pictures from a file that is read in pieces, scaled to a part of the
 * screen. All memory is one block of the caller, and a step ends after the work it was given. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The most a view shows. */
enum { PICTURE_W = 240, PICTURE_H = 135 };

/* The least memory picture_open takes. What else fits depends on the format, see the README. */
enum { PICTURE_LEAST = 8 * 1024 };

typedef struct {
    /* Copies `size` bytes from `at` and returns how many it had. */
    size_t (*read)(void *user, uint32_t at, void *data, size_t size);
    void *user;
    uint32_t size;
} picture_source_t;

typedef enum {
    PICTURE_MORE,    /* Fine so far, call picture_step again. */
    PICTURE_DONE,    /* The view is complete. */
    PICTURE_DAMAGED, /* The file is broken or ends early. What was readable is on the screen. */
    PICTURE_LARGE,   /* It needs more memory than there is. */
    PICTURE_FOREIGN, /* A format or a variety of one that is not read here. */
    PICTURE_LOST,    /* The source gave less than it should have. */
} picture_result_t;

typedef enum {
    PICTURE_UNKNOWN,
    PICTURE_JPEG,
    PICTURE_PNG,
    PICTURE_GIF,
    PICTURE_BMP,
    PICTURE_WEBP, /* Recognised, never opened. */
    PICTURE_HEIC, /* The same. */
} picture_format_t;

/* The whole picture is scaled to `width` x `height`, and w x h of it from (left, top) go to (x, y)
 * on the screen. It may be up to 8 times as large as in the file. `clear` makes the screen black
 * before the first pixel. */
typedef struct {
    int32_t width, height, left, top;
    int16_t x, y, w, h;
    bool clear;
} picture_view_t;

typedef struct picture picture_t;

/* Reads the header. `memory` is aligned to 8 bytes and stays with the picture. PICTURE_MORE when
 * the picture can be shown. After anything else only picture_format may be asked. */
picture_result_t picture_open(void *memory, size_t size, const picture_source_t *source);

picture_format_t picture_format(const picture_t *p);

/* As it is shown, so after the orientation that a camera wrote. */
void picture_size(const picture_t *p, uint32_t *width, uint32_t *height);

/* Starts to draw a view. It may be called at any time, also in the middle of another one. */
void picture_view(picture_t *p, const picture_view_t *view);

/* Goes on for about `work` microseconds, a rough guess for an ESP32-S3 at 240 MHz with a card.
 * `pixels` is the screen in RGB565, PICTURE_W pixels in a row and PICTURE_H rows. */
picture_result_t picture_step(picture_t *p, uint16_t *pixels, int32_t work);

/* Whether the view has drawn anything yet. */
bool picture_painted(const picture_t *p);
