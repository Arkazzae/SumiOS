#include "show.h"

#include <string.h>

enum {
    ZOOM_MOST = 1920, /* Small pictures grow up to this, */
    GROW_MOST = 8,    /* and at most so many times. */
    MOVE = 48,        /* Pixels for an arrow. */
    SILENT = 400000,
    WORK_FIRST = 12000,
    WORK_LEAST = 2000,
    WORK_MOST = 40000,
    FRAME_SLOW = 40000, /* Two refreshes and a little. Keys and sound go on well below it. */
};

static size_t read_file(void *user, uint32_t at, void *data, size_t size)
{
    show_t *v = user;
    return os_seek(v->file, at) ? os_read(v->file, data, size) : 0;
}

static picture_t *picture(show_t *v)
{
    return (picture_t *)(void *)v->memory;
}

/* The size of the picture at a zoom. 0 fits the screen, each one doubles it, and one of them has
 * exactly the pixels of the file. False when there is no such zoom. */
static bool size_at(const show_t *v, int zoom, int32_t *w, int32_t *h)
{
    uint32_t pw = v->width, ph = v->height;
    if (pw <= GFX_W && ph <= GFX_H) {
        *w = (int32_t)pw;
        *h = (int32_t)ph;
    } else if ((uint64_t)pw * GFX_H > (uint64_t)ph * GFX_W) {
        *w = GFX_W;
        *h = (int32_t)(((uint64_t)ph * GFX_W + pw / 2) / pw);
    } else {
        *h = GFX_H;
        *w = (int32_t)(((uint64_t)pw * GFX_H + ph / 2) / ph);
    }
    *w += !*w;
    *h += !*h;
    for (; zoom; zoom--) {
        if (*w < (int32_t)pw || *h < (int32_t)ph) {
            *w *= 2;
            *h *= 2;
            if (*w >= (int32_t)pw || *h >= (int32_t)ph) {
                *w = (int32_t)pw;
                *h = (int32_t)ph;
            }
            continue;
        }
        *w *= 2;
        *h *= 2;
        if (*w > ZOOM_MOST || *h > ZOOM_MOST || *w > (int32_t)pw * GROW_MOST)
            return false;
    }
    return true;
}

static int32_t within(int32_t v, int32_t most)
{
    return v < 0 ? 0 : v > most ? most : v;
}

/* Puts the part from (left, top) of a picture w x h on the screen. */
static void aim(show_t *v, int32_t w, int32_t h, int32_t left, int32_t top)
{
    picture_view_t *to = &v->view;
    to->width = w;
    to->height = h;
    to->w = (int16_t)(w < GFX_W ? w : GFX_W);
    to->h = (int16_t)(h < GFX_H ? h : GFX_H);
    to->x = (int16_t)((GFX_W - to->w) / 2);
    to->y = (int16_t)((GFX_H - to->h) / 2);
    to->left = within(left, w - to->w);
    to->top = within(top, h - to->h);
    to->clear = !v->seen;
    v->result = PICTURE_MORE;
    picture_view(picture(v), to);
}

void show_start(show_t *v, os_file_t *file, uint32_t size, int64_t now)
{
    memset((uint8_t *)v + SHOW_ROOM, 0, sizeof *v - SHOW_ROOM);
    v->file = file;
    v->since = now;
    v->work = WORK_FIRST;
    v->clean = GFX_H;
    picture_source_t source = {read_file, v, size};
    v->result = picture_open(v->memory, sizeof v->memory, &source);
    if (v->result != PICTURE_MORE)
        return;
    int32_t w, h;
    v->opened = true;
    picture_size(picture(v), &v->width, &v->height);
    size_at(v, 0, &w, &h);
    aim(v, w, h, 0, 0);
}

bool show_zoomed(const show_t *v)
{
    return v->zoom;
}

bool show_key(show_t *v, int code)
{
    picture_view_t *at = &v->view;
    int32_t w, h, left = at->left, top = at->top;
    if (!v->opened)
        return false;
    int zoom = v->zoom + (code == '+' || code == '=') - (code == '-' || code == '_');
    if (zoom != v->zoom) {
        if (zoom < 0 || !size_at(v, zoom, &w, &h))
            return true;
        /* The middle stays where it is. */
        left = (int32_t)((int64_t)(2 * left + at->w) * w / (2 * at->width)) - (w < GFX_W ? w : GFX_W) / 2;
        top = (int32_t)((int64_t)(2 * top + at->h) * h / (2 * at->height)) - (h < GFX_H ? h : GFX_H) / 2;
        v->zoom = (uint8_t)zoom;
        aim(v, w, h, left, top);
        return true;
    }
    if (!v->zoom)
        return false;
    left += (code == OS_KEY_RIGHT) * MOVE - (code == OS_KEY_LEFT) * MOVE;
    top += (code == OS_KEY_DOWN) * MOVE - (code == OS_KEY_UP) * MOVE;
    left = within(left, at->width - at->w);
    top = within(top, at->height - at->h);
    if (left != at->left || top != at->top)
        aim(v, at->width, at->height, left, top);
    return true;
}

/* Where a pixel of the new view was in the old one, along one axis. -1 when it was not there. */
static int was(int at, int to, int32_t from, int32_t size, int old_to, int32_t old_from, int32_t old_size,
               int old_count)
{
    int32_t place = 2 * (at - to + from) + 1;
    if (place < 0)
        return -1;
    int32_t there = (int32_t)((int64_t)place * old_size / (2 * size)) - old_from;
    return there < 0 || there >= old_count ? -1 : there + old_to;
}

/* Shows the new view at once from what the last one left on the screen, coarse or with black
 * edges, until the picture comes. What lies over the last one stays behind. Rows are taken in an
 * order that never reads one already made. */
static void carry_over(show_t *v, gfx_surface_t *s)
{
    const picture_view_t *a = &v->drawn, *b = &v->view;
    uint16_t line[GFX_W];
    int16_t columns[GFX_W], rows[GFX_H];
    for (int x = 0; x < GFX_W; x++)
        columns[x] = (int16_t)(x < b->x || x >= b->x + b->w
                                   ? -1
                                   : was(x, b->x, b->left, b->width, a->x, a->left, a->width, a->w));
    for (int y = 0; y < GFX_H; y++)
        rows[y] = (int16_t)(y < b->y || y >= b->y + b->h
                                ? -1
                                : was(y, b->y, b->top, b->height, a->y, a->top, a->height, a->h));
    for (int y = 0; y < GFX_H; y++)
        if (rows[y] >= v->clean)
            rows[y] = -1;
    v->clean = GFX_H;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < GFX_H; i++) {
            int y = pass ? GFX_H - 1 - i : i;
            uint16_t *to = (uint16_t *)(void *)((uint8_t *)s->pixels + y * s->stride);
            if (rows[y] < 0 || pass != (rows[y] < y))
                continue;
            const uint16_t *from = (const uint16_t *)(const void *)((uint8_t *)s->pixels + rows[y] * s->stride);
            for (int x = 0; x < GFX_W; x++)
                line[x] = columns[x] < 0 ? 0 : from[columns[x]];
            memcpy(to, line, sizeof line);
        }
    for (int y = 0; y < GFX_H; y++)
        if (rows[y] < 0)
            memset((uint8_t *)s->pixels + y * s->stride, 0, sizeof line);
}

static bool same(const picture_view_t *a, const picture_view_t *b)
{
    return a->width == b->width && a->height == b->height && a->left == b->left && a->top == b->top;
}

show_state_t show_draw(show_t *v, gfx_surface_t *s, int64_t now)
{
    if (!v->opened)
        return SHOW_FAILED;
    if (v->seen && !same(&v->drawn, &v->view)) {
        carry_over(v, s);
        v->drawn = v->view;
    }
    if (v->result == PICTURE_MORE) {
        /* A little more in each frame until frames take longer than they should, then less. */
        if (v->last) {
            v->work += now - v->last > FRAME_SLOW ? -v->work / 4 : v->work / 16;
            v->work = v->work < WORK_LEAST ? WORK_LEAST : v->work > WORK_MOST ? WORK_MOST : v->work;
        }
        v->last = now;
        v->result = picture_step(picture(v), s->pixels, v->work);
        if (picture_painted(picture(v)) && !v->seen) {
            v->seen = true;
            v->drawn = v->view;
        }
        gfx_surface_dirty(s, 0, GFX_W);
    }
    if (v->result == PICTURE_MORE)
        return !v->seen && now - v->since >= SILENT ? SHOW_WAITS : SHOW_BUSY;
    v->last = 0;
    return v->result == PICTURE_DONE ? SHOW_WHOLE : v->seen ? SHOW_BROKEN : SHOW_FAILED;
}
