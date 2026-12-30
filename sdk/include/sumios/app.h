/* What an app is. */
#pragma once

#include "sumios/key.h"
#include "gfx/surface.h"

enum { SUMIOS_API = 4 };

/* The most an app can ask for. */
enum { OS_MEMORY_MAX = 48 * 1024 };

/* A large app, such as a big game, asks for a state and one block instead: `.memory =
 * OS_LARGE(sizeof(game_t), 160 * 1024)`. While it is open there is no music and no network. A
 * system that has no such block refuses the app. A block below OS_BLOCK_MIN is refused too: 48 KB
 * hold as much, and without this limit a structure of 64 KB would read as a large app. */
enum { OS_STATE_MAX = 8 * 1024, OS_BLOCK_MIN = 32 * 1024, OS_BLOCK_MAX = 200 * 1024 };
#define OS_LARGE(state, block) ((uint32_t)(((block) + 1023u) / 1024u) << 16 | \
                                (uint32_t)((state) < 0xFFFF ? (state) : 0xFFFF))

/* For draw(): nothing moves, draw again after the next key. */
#define OS_NEVER INT64_MAX

/* The system calls these functions one after another, never two at once. They have 12 KB of stack,
 * of which drawing needs up to 5.
 *
 * `app` is the app's memory, full of zeros when it opens. Everything that changes lives there: an
 * app has no global variables except constants. An app is closed when somebody leaves it, so it
 * saves what it wants to remember and starts where it stopped.
 *
 * `now` counts microseconds and never jumps. In draw() it is the moment the picture will be seen,
 * so movement is a function of `now`, not of the number of frames.
 *
 * The table is a constant called app_ and the app's id, with _ for -. All four functions are
 * required: one that has nothing to do is empty, not NULL. */
typedef struct {
    uint32_t api;    /* SUMIOS_API. */
    uint32_t memory; /* Bytes, usually the size of one structure, or OS_LARGE. */
    void (*open)(void *app, int64_t now);
    /* Save and return within a second. The system takes back memory, files and the sensor. */
    void (*close)(void *app);
    /* False if the app has no use for the key. Esc then closes the app. */
    bool (*key)(void *app, const os_key_t *key, int64_t now);
    /* Draws into the app's layer, 240 x 136 in RGB565, black when the app opens. The last row is
     * never visible. The picture from the last time is still there, so only what changed has to be
     * drawn. Returns when to draw next: `now` for the next frame, a later time, or OS_NEVER. A key
     * always leads to a new picture. */
    int64_t (*draw)(void *app, gfx_surface_t *s, int64_t now);
} os_app_t;

/* The block of a large app, the same from open() to close(), full of zeros when it opens. `size`
 * gets its bytes, at least as many as the app asked for. NULL and 0 in an app that is not large. */
void *os_memory(size_t *size);

/* Optional for apps that do work before drawing. Once called, the system may
 * read the last picture in parallel with that work. Call this before the
 * first access to the pixels in EVERY subsequent draw, including menus and
 * errors. Do not retain the pixels beyond draw. Does nothing on a synchronous
 * display. */
void os_frame_acquire(void);

/* Stream a 240 x 160 BGR555 picture into the centre 202 x 135 pixels.
 * Submit rows in order starting at zero. True copies the row. If the first
 * call returns false use software scaling. Acquire before touching the
 * pixels directly. Returning from draw also completes the queued rows. */
bool os_frame_bgr555(unsigned y, const uint16_t *line);

/* A scheduling hint for starting a picture. A line queue can accept
 * work before the previous transfer finishes. Never waits or acquires. */
bool os_frame_ready(void);
