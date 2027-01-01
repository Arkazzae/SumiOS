/* How large pictures are, in pixels of the screen. */
#pragma once

enum {
    LINE_W = 218, /* A line of text, and the widest picture of a page. */
    LINE_H = 17,
    SHOWN_ROWS = 5, /* Lines of text that a picture takes. Its description fits below. */
    SHOWN_PAD = 3,  /* Free above and below, for the frame of a selected picture. */
    SHOWN_H = SHOWN_ROWS * LINE_H - 2 * SHOWN_PAD,
    LARGE_W = 240, /* A picture that is open alone has the whole screen. */
    LARGE_H = 135,
    ICON_SIZE = 24, /* Of a site, on its tile. */
    SMALLEST = 32,  /* A smaller picture only decorates. */
    ENOUGH = 240,   /* Pixels across that are worth fetching. */
};

/* Whole, as large as the room allows, and never enlarged. */
static inline void picture_fit(int *w, int *h, int room_w, int room_h)
{
    int sw = *w, sh = *h;
    if (sw > room_w || sh > room_h) {
        if (sw * room_h > sh * room_w) {
            *w = room_w;
            *h = (sh * room_w + sw / 2) / sw;
        } else {
            *h = room_h;
            *w = (sw * room_h + sh / 2) / sh;
        }
    }
    if (*w < 1)
        *w = 1;
    if (*h < 1)
        *h = 1;
}
