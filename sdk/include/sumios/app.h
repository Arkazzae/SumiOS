/* What an app is. */
#pragma once

#include "sumios/key.h"
#include "gfx/surface.h"

enum { SUMIOS_API = 4 };

/* The most an app can ask for. */
enum { OS_MEMORY_MAX = 48 * 1024 };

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
    uint32_t memory; /* Bytes, usually the size of one structure. */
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
