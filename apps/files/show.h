/* One picture on the whole screen: fitted, zoomed and moved. It decodes a little in each frame. */
#pragma once

#include "pictures/pictures.h"
#include "sumios.h"

/* What the decoders get. PNG needs all of it, 32 KB for deflate and the rest for a row. */
enum { SHOW_ROOM = 46408 };

typedef struct {
    _Alignas(8) uint8_t memory[SHOW_ROOM]; /* A picture_t and what it takes. */
    os_file_t *file;
    picture_view_t view, drawn; /* Wanted, and what the screen has. */
    picture_result_t result;
    uint32_t width, height;
    int32_t work; /* For a step, adapted to the time that frames take. */
    int64_t since, last;
    uint8_t zoom;
    uint8_t clean; /* From this row of the screen on something lies over the picture. */
    bool opened, seen;
} show_t;

/* `file` stays the caller's, who closes it. */
void show_start(show_t *v, os_file_t *file, uint32_t size, int64_t now);

/* False for a key that means nothing to the picture as it is now. */
bool show_key(show_t *v, int code);
bool show_zoomed(const show_t *v);

typedef enum {
    SHOW_BUSY,   /* Draw again at once. */
    SHOW_WAITS,  /* It is slow, and there is nothing to see yet. */
    SHOW_WHOLE,  /* The picture is on the screen. */
    SHOW_BROKEN, /* The same, but a part is missing. */
    SHOW_FAILED, /* There is nothing to see, `result` says why. */
} show_state_t;

/* Draws the next part. The screen keeps the last picture until there is something of this one. */
show_state_t show_draw(show_t *v, gfx_surface_t *s, int64_t now);
