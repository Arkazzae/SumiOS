#include "internal.h"

/* Microseconds for a read, and for each sector that it takes from the card. The card code gets every
 * sector with a command of its own and keeps the last one, so many short reads in a row cost little.
 *
 * It finds a place in a file along the table of clusters, from the last cluster it had, or from the
 * first one when the place lies before that. A sector of the table leads through LINKS clusters. They
 * are taken as 4 KB, the smallest usual ones, in one piece. */
enum { CALL = 10, SECTOR = 700, SPAN = 8, LINKS = 128, REACH = LINKS * SPAN * 512 };

/* The last sector of the file and the last one of the table. Between two calls others may read. */
enum { DATA_HELD = 1, TABLE_HELD = 2 };

/* No call reads for longer, unless it was given more work than that. A file made to be slow is
 * damaged then and does not hold up the system. Real ones open with a small part of it, see the
 * README. */
enum { READS = 1000000 };

/* The tests put bytes that nobody may touch behind every piece of the memory. */
#ifdef PICTURES_GUARD
#include <sanitizer/asan_interface.h>
enum { GAP = 32 };
#define OPEN(at, size) ASAN_UNPOISON_MEMORY_REGION(at, size)
#define SHUT(at, size) ASAN_POISON_MEMORY_REGION(at, size)
#else
enum { GAP = 0 };
#define OPEN(at, size) ((void)0)
#define SHUT(at, size) ((void)0)
#endif

void *picture_take(picture_t *p, size_t size)
{
    size = (size + 7) & ~(size_t)7;
    if (size + GAP > p->room - p->used)
        return NULL;
    void *at = (uint8_t *)(p + 1) + p->used;
    p->used += (uint32_t)size + GAP;
    OPEN(at, size + GAP);
    SHUT((uint8_t *)at + size, GAP);
    return at;
}

bool picture_read_at(picture_t *p, uint32_t at, void *data, size_t size)
{
    if (p->lost || at > p->source.size || size > p->source.size - at)
        return false;
    uint32_t first = at / 512, last = size ? (at + (uint32_t)size - 1) / 512 : first, sectors = 0;
    uint32_t from = p->sector / SPAN, to = last / SPAN;
    uint8_t held = p->held;
    if (size) {
        sectors = last - first + !(held & DATA_HELD && first == p->sector);
        uint32_t table = from ? (from - 1) / LINKS : 0; /* The one that led to `from`. */
        if (first / SPAN < from)
            from = 0;
        if (to > from) {
            sectors += (to - 1) / LINKS - from / LINKS + !(held & TABLE_HELD && from / LINKS == table);
            held |= TABLE_HELD;
        }
        held |= DATA_HELD;
    }
    int32_t cost = CALL + (int32_t)sectors * SECTOR;
    if (cost > p->reads)
        return false;
    if (size)
        p->sector = last;
    p->held = held;
    p->work -= cost;
    p->reads -= cost;
    p->lost = p->source.read(p->source.user, at, data, size) != size;
    return !p->lost;
}

bool picture_near(picture_t *p, uint32_t at)
{
    enum { HOP = 4 * REACH };
    for (;;) {
        uint32_t here = p->sector * 512, from = at / (SPAN * 512) < p->sector / SPAN ? 0 : here;
        uint8_t byte;
        if (at < from || at - from <= HOP)
            return true;
        if (p->work <= 0)
            return false;
        if (!picture_read_at(p, from + HOP, &byte, 1))
            return true;
    }
}

/* Reads end where a sector ends, because the card gives whole ones. */
bool picture_pieces_more(picture_t *p, pieces_t *b)
{
    uint32_t size = b->size - b->at % b->size, end = b->end < p->source.size ? b->end : p->source.size;
    b->next = b->count = 0;
    if (b->at >= end)
        return false;
    if (size > end - b->at)
        size = end - b->at;
    if (!picture_read_at(p, b->at, b->data, size))
        return false;
    b->at += size;
    b->count = (uint16_t)size;
    return true;
}

bool picture_pieces_room(picture_t *p, pieces_t *b, uint32_t most, uint32_t end)
{
    uint8_t *data = NULL;
    for (; most >= 512 && !(data = picture_take(p, most)); most /= 2)
        ;
    *b = (pieces_t){.data = data, .size = (uint16_t)most, .end = end};
    return data;
}

static picture_format_t format_of(const uint8_t *head)
{
    if (head[0] == 0xFF && head[1] == 0xD8 && head[2] == 0xFF)
        return PICTURE_JPEG;
    if (!memcmp(head, "\x89PNG\r\n\x1a\n", 8))
        return PICTURE_PNG;
    if (!memcmp(head, "GIF87a", 6) || !memcmp(head, "GIF89a", 6))
        return PICTURE_GIF;
    if (!memcmp(head, "BM", 2))
        return PICTURE_BMP;
    if (!memcmp(head, "RIFF", 4) && !memcmp(head + 8, "WEBP", 4))
        return PICTURE_WEBP;
    if (!memcmp(head + 4, "ftyp", 4))
        return PICTURE_HEIC;
    return PICTURE_UNKNOWN;
}

picture_result_t picture_open(void *memory, size_t size, const picture_source_t *source)
{
    picture_t *p = memory;
    uint8_t head[12];
    if (size < PICTURE_LEAST)
        return PICTURE_LARGE;
    memset(p, 0, sizeof *p);
    p->source = *source;
    p->room = (uint32_t)(size - sizeof *p);
    p->turn = 1;
    p->reads = READS;
    if (!picture_read_at(p, 0, head, sizeof head))
        return p->lost ? PICTURE_LOST : PICTURE_DAMAGED;
    p->format = (uint8_t)format_of(head);
    picture_result_t r = p->format == PICTURE_JPEG  ? picture_jpeg_open(p)
                         : p->format == PICTURE_PNG ? picture_png_open(p)
                         : p->format == PICTURE_GIF ? picture_gif_open(p)
                         : p->format == PICTURE_BMP ? picture_bmp_open(p)
                         : p->format                ? PICTURE_FOREIGN
                                                    : PICTURE_DAMAGED;
    return p->lost ? PICTURE_LOST : r;
}

picture_format_t picture_format(const picture_t *p)
{
    return (picture_format_t)p->format;
}

void picture_size(const picture_t *p, uint32_t *width, uint32_t *height)
{
    *width = p->turn >= 5 ? p->height : p->width;
    *height = p->turn >= 5 ? p->width : p->height;
}

void picture_view(picture_t *p, const picture_view_t *view)
{
    p->view = *view;
    p->reads = READS;
    p->held = 0;
    p->lost = false;
    picture_sink_start(&p->sink, view, p->width, p->height, p->turn);
    if (p->format == PICTURE_JPEG)
        picture_jpeg_view(p);
    else if (p->format == PICTURE_PNG)
        picture_png_view(p);
    else if (p->format == PICTURE_GIF)
        picture_gif_view(p);
    else
        picture_bmp_view(p);
}

picture_result_t picture_step(picture_t *p, uint16_t *pixels, int32_t work)
{
    p->work = work;
    p->reads = READS + (work > 0 ? work : 0);
    p->held = 0;
    p->sink.pixels = pixels;
    picture_result_t r = p->format == PICTURE_JPEG  ? picture_jpeg_step(p)
                         : p->format == PICTURE_PNG ? picture_png_step(p)
                         : p->format == PICTURE_GIF ? picture_gif_step(p)
                                                    : picture_bmp_step(p);
    return p->lost ? PICTURE_LOST : r;
}

bool picture_painted(const picture_t *p)
{
    return p->sink.painted;
}
