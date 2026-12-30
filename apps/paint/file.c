/* Drawings on the card: 4-bit BMP files in /drawings, read and written a part at a time. */
#include <stdio.h>
#include <string.h>

#include "paint.h"
#include "text.h"

enum {
    CHUNK = 4096,   /* Bytes read per frame. */
    SAVE_ROWS = 34, /* Rows written per frame. */
    RETRY = 2000000,
};

const uint32_t palette[COLOURS] = {
    0x111111, 0xFFFFFF, 0xE5342B, 0xFF8A1F, 0xFFD21F, 0x37B34A, 0x1E88E5, 0x7B3FE4,
    0xFF6FAE, 0x8A5A34, 0xBFE6FF, 0x2E8A3C, 0x0B4F94, 0xFFC9A0, 0x9A9AA2, 0x4A4A52,
};

static uint32_t u32(const uint8_t *b)
{
    return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
}

static unsigned u16(const uint8_t *b)
{
    return b[0] | b[1] << 8;
}

static void put32(uint8_t *b, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        b[i] = (uint8_t)(v >> 8 * i);
}

static uint8_t nearest(uint32_t rgb)
{
    uint8_t best = 0;
    int32_t best_distance = INT32_MAX;
    for (int i = 0; i < COLOURS; i++) {
        int32_t d = 0;
        for (int shift = 0; shift < 24; shift += 8) {
            int32_t c = (int32_t)(rgb >> shift & 255) - (int32_t)(palette[i] >> shift & 255);
            d += c * c;
        }
        if (d < best_distance) {
            best_distance = d;
            best = (uint8_t)i;
        }
    }
    return best;
}

/* Accepts 4 bits per pixel, 240 x 135, without compression, from any program. */
bool bmp_parse(const uint8_t *head, size_t size, uint32_t file_size, bmp_t *out)
{
    if (size < 54 || head[0] != 'B' || head[1] != 'M')
        return false;
    uint32_t offset = u32(head + 10), info = u32(head + 14), used = u32(head + 46);
    int32_t height = (int32_t)u32(head + 22);
    if (info < 40 || info > 124 || u32(head + 18) != GFX_W || (height != GFX_H && height != -GFX_H))
        return false;
    if (u16(head + 26) != 1 || u16(head + 28) != 4 || u32(head + 30) != 0 || used > COLOURS)
        return false;
    used = used ? used : COLOURS;
    uint32_t colours = 14 + info;
    if (colours + used * 4 > size || offset < colours || file_size < PIXELS ||
        offset > file_size - PIXELS)
        return false;
    memset(out, 0, sizeof *out);
    out->offset = offset;
    out->top_down = height < 0;
    for (uint32_t i = 0; i < used; i++) {
        const uint8_t *bgr = head + colours + i * 4;
        out->map[i] = nearest((uint32_t)bgr[2] << 16 | bgr[1] << 8 | bgr[0]);
    }
    return true;
}

void bmp_header(uint8_t out[BMP_HEADER])
{
    memset(out, 0, BMP_HEADER);
    out[0] = 'B';
    out[1] = 'M';
    put32(out + 2, BMP_SIZE);
    put32(out + 10, BMP_HEADER);
    put32(out + 14, 40);
    put32(out + 18, GFX_W);
    put32(out + 22, GFX_H);
    out[26] = 1;
    out[28] = 4;
    put32(out + 34, PIXELS);
    put32(out + 38, 2835); /* 72 dots per inch. */
    put32(out + 42, 2835);
    put32(out + 46, COLOURS);
    for (int i = 0; i < COLOURS; i++) {
        uint8_t *bgr = out + 54 + i * 4;
        bgr[0] = (uint8_t)palette[i];
        bgr[1] = (uint8_t)(palette[i] >> 8);
        bgr[2] = (uint8_t)(palette[i] >> 16);
    }
}

/* "/drawings/" and the file, with another ending of four bytes unless `ending` is NULL. */
void drawing_path(char out[PATH], const char *file, const char *ending)
{
    size_t n = strlen(file);
    snprintf(out, PATH, "/drawings/%.*s%s", (int)(ending ? n - 4 : n), file, ending ? ending : "");
}

/* Whether a file starts like the ones this app writes, as far as it goes. */
static bool ours(const char *path, uint32_t size)
{
    uint8_t head[BMP_HEADER], want[BMP_HEADER];
    os_file_t *file = os_open(path, OS_READ);
    if (!file)
        return false;
    size_t got = os_read(file, head, sizeof head);
    os_close(file);
    bmp_header(want);
    return got == (size < BMP_HEADER ? size : BMP_HEADER) && !memcmp(head, want, got);
}

/* A .new file next to its drawing is a save that was cut short, and the drawing is whole. Without
 * the drawing only the swap is missing, if the new file is whole. A .new file of another program
 * is left alone. */
bool repair(const char *file)
{
    char path[PATH], drawing[PATH];
    os_entry_t entry, other;
    drawing_path(path, file, ".new");
    drawing_path(drawing, file, NULL);
    if (!os_look(path, &entry) || !ours(path, entry.size))
        return false;
    if (entry.size == BMP_SIZE && !os_look(drawing, &other) && os_error() == OS_NOT_FOUND)
        return os_rename(path, drawing);
    return os_remove(path);
}

/* --- Reading --- */

bool load_start(paint_t *p, const char *file, uint8_t purpose)
{
    char path[PATH];
    drawing_path(path, file, NULL);
    return load_path(p, path, purpose);
}

bool load_path(paint_t *p, const char *path, uint8_t purpose)
{
    load_t *l = &p->load;
    uint8_t head[HEAD_MAX];
    os_entry_t entry;
    load_stop(p);
    l->refused = false;
    if (!os_look(path, &entry) || !(l->file = os_open(path, OS_READ)))
        return false;
    size_t got = os_read(l->file, head, sizeof head);
    l->refused = os_error() == OS_OK && !bmp_parse(head, got, entry.size, &l->bmp);
    if (l->refused || os_error() != OS_OK || !os_seek(l->file, l->bmp.offset)) {
        load_stop(p);
        return false;
    }
    l->done = 0;
    l->purpose = purpose;
    return true;
}

void load_stop(paint_t *p)
{
    if (p->load.file)
        os_close(p->load.file);
    p->load.file = NULL;
    p->load.purpose = LOAD_NONE;
}

/* Turns the rows of the file into rows of the canvas, with our colours. */
static void settle_rows(uint8_t *c, const bmp_t *bmp)
{
    uint8_t row[ROW];
    for (int y = 0; !bmp->top_down && y < GFX_H / 2; y++) {
        memcpy(row, c + y * ROW, ROW);
        memcpy(c + y * ROW, c + (GFX_H - 1 - y) * ROW, ROW);
        memcpy(c + (GFX_H - 1 - y) * ROW, row, ROW);
    }
    for (int i = 0; i < PIXELS; i++)
        c[i] = (uint8_t)(bmp->map[c[i] >> 4] << 4 | bmp->map[c[i] & 15]);
}

bool load_step(paint_t *p, bool *ok)
{
    load_t *l = &p->load;
    uint8_t *into = p->canvas[!p->now_on];
    size_t want = PIXELS - l->done < CHUNK ? PIXELS - l->done : CHUNK;
    *ok = false;
    if (!l->file)
        return true;
    size_t got = os_read(l->file, into + l->done, want);
    l->done = (uint16_t)(l->done + got);
    if (got == want && l->done < PIXELS)
        return false;
    *ok = l->done == PIXELS;
    os_close(l->file);
    l->file = NULL;
    if (*ok)
        settle_rows(into, &l->bmp);
    return true;
}

/* --- Writing --- */

uint32_t clock_seconds(void)
{
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    os_time_t t;
    if (!os_time(&t) || t.year < 1970)
        return 0;
    uint32_t day = t.day - 1u;
    for (int y = 1970; y < t.year; y++)
        day += 365u + (y % 4 == 0 && (y % 100 || y % 400 == 0));
    for (int m = 1; m < t.month; m++)
        day += days[m - 1] + (m == 2 && t.year % 4 == 0 && (t.year % 100 || t.year % 400 == 0));
    return day * 86400 + t.hour * 3600u + t.minute * 60u + t.second;
}

/* "Drawing 1.bmp", or the first number that is free. */
static bool free_name(char out[OS_NAME_MAX + 1])
{
    char path[PATH], name[OS_NAME_MAX + 1];
    os_entry_t entry;
    for (int n = 1; n < 1000; n++) {
        text_new_name(os_language(), name, NAME_MAX + 1, n);
        strcat(name, ".bmp");
        drawing_path(path, name, NULL);
        if (os_look(path, &entry))
            continue;
        if (os_error() != OS_NOT_FOUND)
            return false;
        /* There may already be a whole drawing waiting for a rename. */
        drawing_path(path, name, ".new");
        if (os_look(path, &entry))
            continue;
        if (os_error() != OS_NOT_FOUND)
            return false;
        strcpy(out, name);
        return true;
    }
    return false;
}

void save_stop(paint_t *p)
{
    char path[PATH];
    if (!p->save.file)
        return;
    os_close(p->save.file);
    p->save.file = NULL;
    drawing_path(path, p->name, ".new");
    os_remove(path);
}

static void save_failed(paint_t *p, int64_t now)
{
    p->problem = os_error() == OS_OK ? OS_FAILED : os_error();
    p->retry_at = now + RETRY;
    save_stop(p);
}

static bool save_begin(paint_t *p)
{
    char path[PATH];
    uint8_t head[BMP_HEADER];
    if (!os_make_folder("/drawings") && os_error() != OS_EXISTS)
        return false;
    if (!*p->name && !free_name(p->name))
        return false;
    /* After a swap that failed half way the new file is the only copy on the card. */
    repair(p->name);
    drawing_path(path, p->name, ".new");
    os_entry_t entry;
    if (os_look(path, &entry) || os_error() != OS_NOT_FOUND)
        return false;
    p->save.file = os_open(path, OS_WRITE);
    p->save.row = GFX_H - 1;
    bmp_header(head);
    return p->save.file && os_write(p->save.file, head, sizeof head);
}

/* Writes the next rows. The drawing goes to name.new, which takes the place of name.bmp only when
 * all of it is on the card, so there is always one whole version. */
void save_step(paint_t *p, int64_t now)
{
    char path[PATH], new_path[PATH];
    if (!p->save.file && !save_begin(p))
        return save_failed(p, now);
    const uint8_t *c = p->canvas[p->now_on];
    for (int i = 0; i < SAVE_ROWS && p->save.row >= 0; i++, p->save.row--)
        if (!os_write(p->save.file, c + p->save.row * ROW, ROW))
            return save_failed(p, now);
    if (p->save.row >= 0)
        return;
    bool written = os_close(p->save.file);
    p->save.file = NULL;
    drawing_path(path, p->name, NULL);
    drawing_path(new_path, p->name, ".new");
    if (!written || (!os_remove(path) && os_error() != OS_NOT_FOUND) || !os_rename(new_path, path))
        return save_failed(p, now);
    p->dirty = false;
    p->problem = OS_OK;
}

bool save_now(paint_t *p, int64_t now)
{
    for (int i = 0; p->dirty && i < GFX_H / SAVE_ROWS + 3; i++) {
        p->problem = OS_OK;
        save_step(p, now);
        if (p->problem)
            break;
    }
    return !p->dirty;
}
