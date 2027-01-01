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
 * required: one that has nothing to do is empty, not NULL. An app can have more tables, for
 * os_become, with any names. */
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

/* Goes on as another table of the same package, such as from an ordinary one that loads something from
 * the network to one with OS_LARGE that works on it, and back. The app stays open for its user.
 *
 * Only in key() and draw(). True: no function of this table is called again but close(), which comes
 * once this one has returned. Then `next` opens with new memory, as any app does. The last picture
 * stays until it draws. False, and nothing happens: `next` is no table among the constants of the
 * package, the other one is asked for already, or it is large and the Portal has the memory. */
bool os_become(const os_app_t *next);

typedef enum {
    OS_BECAME_NOTHING, /* It was opened as always. */
    OS_BECAME_THIS,    /* os_become opened it. */
    OS_BECAME_BACK,    /* os_become closed it, the other one got no memory, and so it is open again. */
} os_became_t;

/* How the open table was opened. The same from open() to close(). */
os_became_t os_became(void);

enum { OS_KEPT_MAX = 4096 };
/* As os_become, and `next` gets these bytes from os_kept. Files from os_open("", OS_TEMP) stay open for
 * it as well, so what it gets can have the pointers to them. Only memory has the bytes, never flash or
 * the card, so a password or a cookie can be among them. They end with the app. */
bool os_become_with(const os_app_t *next, const void *kept, size_t size);

/* Copies what the table before has kept and returns how many bytes that are, 0 when there is nothing
 * or `room` is too small. It can be read once. After OS_BECAME_BACK a table gets its own. */
size_t os_kept(void *out, size_t room);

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
