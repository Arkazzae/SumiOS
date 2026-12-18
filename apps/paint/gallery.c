/* The gallery: the chosen drawing large, the next four small, its name and time below. Pictures
 * are read from their files one after another, a part per frame, and drawn straight onto the
 * screen, so none of them is kept in memory. */
#include <stdio.h>
#include <string.h>

#include "paint.h"
#include "text.h"

enum {
    SCAN = 32, /* Folder entries read per frame. */
    RETRY = 2000000,
    NOTICE = 3000000,
    CORNER = 6, /* Radius of a picture's corners. */
    BAD = 1,    /* The mark of a file that is not a drawing this app can open. */
};

typedef struct {
    int16_t x, y, w, h;
    uint32_t around; /* The colour the corners blend into. */
} slot_t;

static const slot_t slots[SLOTS] = {
    {11, 37, 110, 62, WHITE_RGB}, {132, 36, 46, 26, NIGHT}, {182, 36, 46, 26, NIGHT},
    {132, 69, 46, 26, NIGHT},     {182, 69, 46, 26, NIGHT},
};

/* --- The list --- */

static const char *file_of(const gallery_t *g, int i)
{
    return (const char *)g->pool + g->order[i] + 5;
}

static uint32_t date_of(const gallery_t *g, int i)
{
    uint32_t date;
    memcpy(&date, g->pool + g->order[i], 4);
    return date;
}

static uint8_t *mark_of(gallery_t *g, int i)
{
    return g->pool + g->order[i] + 4;
}

static bool newer(const gallery_t *g, int i, uint32_t date, const char *file)
{
    uint32_t other = date_of(g, i);
    return other != date ? other > date : strcmp(file_of(g, i), file) < 0;
}

static void drop(gallery_t *g, int i)
{
    uint16_t at = g->order[i], size = (uint16_t)(6 + strlen(file_of(g, i)));
    memmove(g->pool + at, g->pool + at + size, g->used - at - size);
    g->used -= size;
    memmove(g->order + i, g->order + i + 1, (size_t)(g->count - i - 1) * sizeof *g->order);
    g->count--;
    for (int k = 0; k < g->count; k++)
        if (g->order[k] > at)
            g->order[k] -= size;
}

/* Keeps the list in date order. When memory runs out the oldest drawings are left out. */
static void keep(gallery_t *g, const os_entry_t *entry)
{
    uint16_t size = (uint16_t)(6 + strlen(entry->name));
    int low = 0, high = g->count;
    while (low < high) {
        int middle = (low + high) / 2;
        if (newer(g, middle, entry->changed, entry->name))
            low = middle + 1;
        else
            high = middle;
    }
    while (g->count == LIST_MAX || g->used + size > POOL) {
        g->hidden++;
        if (low == g->count)
            return;
        drop(g, g->count - 1);
    }
    memcpy(g->pool + g->used, &entry->changed, 4);
    g->pool[g->used + 4] = 0;
    memcpy(g->pool + g->used + 5, entry->name, size - 5);
    memmove(g->order + low + 1, g->order + low, (size_t)(g->count - low) * sizeof *g->order);
    g->order[low] = g->used;
    g->used += size;
    g->count++;
}

static bool is_drawing(const char *name)
{
    size_t n = strlen(name);
    if (n <= 4 || name[0] == '.')
        return false;
    for (int i = 0; i < 4; i++)
        if ((name[n - 4 + i] | 32) != ".bmp"[i])
            return false;
    return true;
}

static bool is_new(const char *name)
{
    size_t n = strlen(name);
    return n > 4 && !strcmp(name + n - 4, ".new");
}

static void forget_pictures(gallery_t *g)
{
    for (int k = 0; k < SLOTS; k++)
        g->shown[k] = -1;
    g->reading = -1;
    g->full = true;
}

static void start_scan(paint_t *p)
{
    gallery_t *g = &p->gallery;
    load_stop(p);
    if (g->folder)
        os_folder_close(g->folder);
    g->folder = NULL;
    g->count = g->used = g->hidden = 0;
    g->selected = 0;
    g->state = SCANNING;
    forget_pictures(g);
}

void gallery_open(paint_t *p)
{
    gallery_t *g = &p->gallery;
    memset(g, 0, sizeof *g);
    start_scan(p);
    os_typing(false);
}

void gallery_close(paint_t *p)
{
    if (p->gallery.folder)
        os_folder_close(p->gallery.folder);
    p->gallery.folder = NULL;
}

static void scan_end(paint_t *p, os_error_t error)
{
    gallery_t *g = &p->gallery;
    const char *wanted = *g->typed ? g->typed : p->name;
    g->error = error;
    g->state = error ? UNREADABLE : READY;
    for (int i = 0; i < g->count; i++)
        if (!strcmp(file_of(g, i), wanted))
            g->selected = (int16_t)i;
    *g->typed = 0;
    g->full = true;
}

static void scan_step(paint_t *p, int64_t now)
{
    gallery_t *g = &p->gallery;
    os_entry_t entry;
    if (!g->folder) {
        g->folder = os_folder_open("/drawings");
        g->new_seen = 0;
    }
    if (!g->folder) {
        g->retry_at = now + RETRY;
        return scan_end(p, os_error() == OS_NOT_FOUND ? OS_OK : os_error());
    }
    for (int i = 0; i < SCAN; i++) {
        if (!os_folder_next(g->folder, &entry)) {
            os_error_t error = os_error();
            os_folder_close(g->folder);
            g->folder = NULL;
            g->retry_at = now + RETRY;
            return scan_end(p, error);
        }
        if (!entry.folder && is_drawing(entry.name))
            keep(g, &entry);
        else if (!entry.folder && is_new(entry.name) && g->new_seen++ >= g->new_left) {
            /* A save that was cut short. Repairing changes the folder, so the scan starts over.
             * One that cannot be repaired is passed by from then on, so the list still comes. */
            char file[OS_NAME_MAX + 1];
            snprintf(file, sizeof file, "%.*s.bmp", (int)strlen(entry.name) - 4, entry.name);
            os_folder_close(g->folder);
            g->folder = NULL;
            g->count = g->used = g->hidden = 0;
            g->new_left += !repair(file);
            return;
        }
    }
}

/* --- Pictures --- */

/* How much of a corner pixel is inside the rounded edge, in 1/16, from 4 x 4 samples. */
static int corner_cover(int i, int j)
{
    if (i >= CORNER || j >= CORNER)
        return 16;
    int n = 0;
    for (int u = 0; u < 4; u++)
        for (int v = 0; v < 4; v++) {
            int dx = 8 * i + 2 * u + 1 - 8 * CORNER, dy = 8 * j + 2 * v + 1 - 8 * CORNER;
            n += dx * dx + dy * dy <= 64 * CORNER * CORNER;
        }
    return n;
}

static void put(gfx_surface_t *s, int x, int y, uint16_t colour)
{
    uint16_t *line = (uint16_t *)((uint8_t *)s->pixels + y * s->stride);
    line[x] = colour;
    s->dirty_x0 = (int16_t)(x < s->dirty_x0 ? x : s->dirty_x0);
    s->dirty_x1 = (int16_t)(x >= s->dirty_x1 ? x + 1 : s->dirty_x1);
}

/* The canvas made small, each pixel the average of the ones it covers. */
static void draw_picture(const uint8_t *c, gfx_surface_t *s, const slot_t *at)
{
    uint16_t around = ink(at->around).value;
    for (int j = 0; j < at->h; j++) {
        int y0 = j * GFX_H / at->h, y1 = (j + 1) * GFX_H / at->h;
        for (int i = 0; i < at->w; i++) {
            int x0 = i * GFX_W / at->w, x1 = (i + 1) * GFX_W / at->w, n = 0;
            uint32_t sum[3] = {0};
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++, n++)
                    for (int k = 0; k < 3; k++)
                        sum[k] += palette[pixel(c, x, y)] >> (16 - 8 * k) & 255;
            uint16_t colour =
                gfx_rgb((uint8_t)((sum[0] + n / 2) / n), (uint8_t)((sum[1] + n / 2) / n),
                        (uint8_t)((sum[2] + n / 2) / n));
            int ci = i < at->w / 2 ? i : at->w - 1 - i, cj = j < at->h / 2 ? j : at->h - 1 - j;
            int cover = corner_cover(ci, cj);
            if (cover < 16)
                colour = gfx_mix565(around, colour, (uint8_t)(cover * 255 / 16));
            put(s, at->x + i, at->y + j, colour);
        }
    }
}

static void draw_empty_picture(gfx_surface_t *s, const slot_t *at)
{
    gfx_round(
        s,
        &(gfx_round_t){GFX_FX(at->x), GFX_FX(at->y), GFX_FX(at->w), GFX_FX(at->h), GFX_FX(CORNER)},
        ink(TILE));
}

/* Reads the next picture that is missing, a part per call. True while there is more to do. */
static bool picture_step(paint_t *p, gfx_surface_t *s)
{
    gallery_t *g = &p->gallery;
    if (g->reading < 0) {
        for (int k = 0; k < SLOTS && g->reading < 0; k++) {
            int i = g->selected + k;
            if (i >= g->count || g->shown[k] == i)
                continue;
            if (!(*mark_of(g, i) & BAD) && load_start(p, file_of(g, i), LOAD_THUMB)) {
                g->reading = (int8_t)k;
                continue;
            }
            *mark_of(g, i) |= p->load.refused ? BAD : 0;
            g->line |= k == 0;
            draw_empty_picture(s, &slots[k]);
            g->shown[k] = (int16_t)i;
        }
        if (g->reading < 0)
            return false;
    }
    bool ok;
    if (!load_step(p, &ok))
        return true;
    int k = g->reading;
    if (ok)
        draw_picture(p->canvas[!p->now_on], s, &slots[k]);
    else
        draw_empty_picture(s, &slots[k]);
    g->shown[k] = (int16_t)(g->selected + k);
    g->reading = -1;
    return true;
}

/* --- Keys --- */

static void notice(paint_t *p, uint8_t what, int64_t now)
{
    p->gallery.notice = what;
    p->gallery.notice_until = now + NOTICE;
    p->gallery.line = true;
}

static uint8_t problem_text(const paint_t *p)
{
    return p->problem == OS_NO_CARD ? TEXT_NOT_SAVED_CARD
           : p->problem == OS_FULL  ? TEXT_NOT_SAVED_FULL
                                    : TEXT_NOT_SAVED_YET;
}

static void choose(gallery_t *g, int to)
{
    if (to < 0 || to >= g->count || to == g->selected)
        return;
    g->selected = (int16_t)to;
    forget_pictures(g);
}

static void open_selected(paint_t *p, int64_t now)
{
    gallery_t *g = &p->gallery;
    const char *file = file_of(g, g->selected);
    if (p->dirty && !strcmp(file, p->name))
        return start_drawing(p, now);
    if (p->dirty) {
        g->losing = OS_KEY_ENTER;
        g->yes = false;
        return;
    }
    if (!load_start(p, file, LOAD_OPEN)) {
        *mark_of(g, g->selected) |= p->load.refused ? BAD : 0;
        return notice(p, p->load.refused ? TEXT_REFUSED : TEXT_UNREADABLE, now);
    }
    snprintf(p->name, sizeof p->name, "%s", file);
    p->screen = DRAW;
}

static void delete_selected(paint_t *p, int64_t now)
{
    gallery_t *g = &p->gallery;
    char path[PATH];
    g->confirm = false;
    g->line = true;
    drawing_path(path, file_of(g, g->selected), NULL);
    if (!os_remove(path))
        return notice(p, TEXT_NOT_DELETED, now);
    if (!strcmp(file_of(g, g->selected), p->name)) {
        new_drawing(p, now);
        p->screen = GALLERY;
    }
    drop(g, g->selected);
    if (g->selected == g->count && g->selected > 0)
        g->selected--;
    forget_pictures(g);
}

/* Spaces and dots at the ends go, as most cards would drop them. */
static size_t trimmed(char *name)
{
    size_t n = strlen(name), start = 0;
    while (start < n && name[start] == ' ')
        start++;
    while (n > start && (name[n - 1] == ' ' || name[n - 1] == '.'))
        n--;
    memmove(name, name + start, n - start);
    name[n - start] = 0;
    return n - start;
}

static void rename_selected(paint_t *p, int64_t now)
{
    gallery_t *g = &p->gallery;
    char file[OS_NAME_MAX + 1], from[PATH], to[PATH];
    os_entry_t entry;
    const char *old = file_of(g, g->selected);
    g->naming = false;
    os_typing(false);
    g->line = true;
    if (!trimmed(g->typed))
        return;
    snprintf(file, sizeof file, "%.*s.bmp", (int)NAME_MAX, g->typed);
    if (!strcmp(file, old))
        return;
    drawing_path(from, old, NULL);
    drawing_path(to, file, NULL);
    if (os_look(to, &entry))
        return notice(p, TEXT_TAKEN, now);
    if (!os_rename(from, to))
        return notice(p, TEXT_NOT_RENAMED, now);
    if (!strcmp(old, p->name))
        snprintf(p->name, sizeof p->name, "%s", file);
    snprintf(g->typed, sizeof g->typed, "%s", file);
    start_scan(p);
}

static void type(gallery_t *g, const os_key_t *key)
{
    char bytes[3];
    size_t n = os_key_text(key, bytes), length = strlen(g->typed);
    if (key->code == OS_KEY_BACKSPACE) {
        while (length > 0 && (g->typed[length - 1] & 0xC0) == 0x80)
            length--;
        g->typed[length ? length - 1 : 0] = 0;
    } else if (n && length + n <= NAME_MAX && !(n == 1 && strchr("\\/:*?\"<>|", bytes[0]))) {
        memcpy(g->typed + length, bytes, n);
        g->typed[length + n] = 0;
    }
    g->line = true;
}

bool gallery_key(paint_t *p, const os_key_t *key, int64_t now)
{
    gallery_t *g = &p->gallery;
    unsigned code = key->code;
    bool ready = g->state == READY && g->count, ask = g->confirm;
    if (key->kind == OS_RELEASE)
        return true;
    uint16_t losing = g->losing;
    g->notice = 0;
    g->losing = 0;
    g->line = true;
    if (losing) {
        /* The drawing cannot be saved. N again gives it up for a new one. Opening another one
         * asks with Keep chosen. Any other key keeps it. */
        if (losing == OS_KEY_ENTER && (code == OS_KEY_LEFT || code == OS_KEY_RIGHT)) {
            g->losing = losing;
            g->yes = code == OS_KEY_RIGHT;
            return true;
        }
        if (losing == OS_KEY_ENTER ? code == OS_KEY_ENTER && g->yes : code == 'n' || code == 'N') {
            save_stop(p);
            p->dirty = false;
            if (code == OS_KEY_ENTER)
                open_selected(p, now);
            else
                new_drawing(p, now);
        }
        return true;
    }
    if (g->naming) {
        if (code == OS_KEY_ENTER)
            rename_selected(p, now);
        else if (code == OS_KEY_ESC) {
            g->naming = false;
            os_typing(false);
        } else
            type(g, key);
        return true;
    }
    if (ask && (code == OS_KEY_LEFT || code == OS_KEY_RIGHT)) {
        g->yes = code == OS_KEY_RIGHT;
        return true;
    }
    g->confirm = false;
    if (ask) {
        if (code == OS_KEY_ENTER && g->yes)
            delete_selected(p, now);
        return true;
    }
    if (code == OS_KEY_ESC)
        return false;
    if (key->kind != OS_PRESS && code < OS_KEY_UP)
        return true;
    if (code == OS_KEY_LEFT || code == OS_KEY_UP)
        choose(g, g->selected - 1);
    else if (code == OS_KEY_RIGHT || code == OS_KEY_DOWN)
        choose(g, g->selected + 1);
    else if ((code == 'n' || code == 'N') && p->dirty)
        g->losing = 'n';
    else if (code == 'n' || code == 'N')
        new_drawing(p, now);
    else if (ready && code == OS_KEY_ENTER)
        open_selected(p, now);
    else if (ready && code == OS_KEY_BACKSPACE) {
        g->confirm = true;
        g->yes = false;
    } else if (ready && (code == 'r' || code == 'R')) {
        const char *file = file_of(g, g->selected);
        snprintf(g->typed, sizeof g->typed, "%.*s", (int)strlen(file) - 4, file);
        g->naming = true;
        os_typing(true);
    }
    return true;
}

/* --- Drawing --- */

static unsigned leap(int year)
{
    return year % 4 == 0 && (year % 100 || year % 400 == 0);
}

static unsigned month_days(int year, int month)
{
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return days[month - 1] + (month == 2 ? leap(year) : 0);
}

/* "today, 13:40", "yesterday, 9:05", "3 Dec", or with the year when it is another one. */
static void when(uint32_t changed, char *out, size_t size)
{
    const char *language = os_language();
    uint32_t now = clock_seconds(), day = changed / 86400, today = now / 86400;
    char time[8];
    *out = 0;
    if (!changed || !now)
        return;
    snprintf(time, sizeof time, "%u:%02u", (unsigned)(changed / 3600 % 24),
             (unsigned)(changed / 60 % 60));
    if (day == today) {
        text_today(language, out, size, time);
        return;
    }
    if (day + 1 == today) {
        text_yesterday(language, out, size, time);
        return;
    }
    int year = 1970, month = 1, this_year = 0;
    os_time_t t;
    while (day >= 365u + leap(year))
        day -= 365u + leap(year++);
    while (day >= month_days(year, month))
        day -= month_days(year, month++);
    if (os_time(&t))
        this_year = t.year;
    const char *name = say_text(TEXT_MONTH_1 + month - 1);
    if (year == this_year)
        text_date(language, out, size, (int)day + 1, name);
    else
        text_date_year(language, out, size, (int)day + 1, name, year);
}

static void two_lines(gfx_surface_t *s, const char *first, size_t length, const char *second)
{
    gfx_style_t style = {os_font(OS_FONT_15_BOLD), GFX_LEFT, 0, ink(WHITE_RGB)};
    gfx_text_ellipsis(s, 12, 114, first, length, GFX_W - 24, &style);
    text(s, 12, 128, second, OS_FONT_14, GFX_LEFT, PALE);
}

/* Keep and the action under a question, the chosen one on a white pill. */
static void choices(gfx_surface_t *s, int y, bool yes, int action)
{
    const char *two[] = {say_text(TEXT_KEEP), say_text(action)};
    for (int i = 0, x = 12; i < 2; i++) {
        int w = gfx_text_width(os_font(OS_FONT_12_BOLD), two[i], strlen(two[i]), 0);
        if (i == yes)
            gfx_round(
                s, &(gfx_round_t){GFX_FX(x), GFX_FX(y - 11), GFX_FX(w + 12), GFX_FX(14), GFX_FX(5)},
                ink(WHITE_RGB));
        text(s, x + 6, y, two[i], OS_FONT_12_BOLD, GFX_LEFT, i == yes ? NIGHT : PALE);
        x += w + 16;
    }
}

static void draw_line(paint_t *p, gfx_surface_t *s, int64_t now)
{
    gallery_t *g = &p->gallery;
    gfx_style_t name = {os_font(OS_FONT_15_BOLD), GFX_LEFT, 0, ink(WHITE_RGB)};
    gfx_style_t small = {os_font(OS_FONT_14), GFX_LEFT, 0, ink(PALE)};
    gfx_rect(s, 0, 102, GFX_W, GFX_ROWS - 102, ink(NIGHT));
    if (now >= g->notice_until)
        g->notice = 0;
    if (g->notice) {
        text(s, 12, 121, say_text(g->notice), OS_FONT_14, GFX_LEFT, WHITE_RGB);
        return;
    }
    if (g->naming) {
        /* The end of the name stays in sight, with the cursor after it. */
        const char *t = g->typed, *end = t + strlen(t);
        while (gfx_text_width(name.font, t, (size_t)(end - t), 0) > GFX_W - 28)
            gfx_utf8(&t, end);
        int w = gfx_text(s, 12, 121, t, (size_t)(end - t), &name);
        gfx_rect(s, 13 + w, 106, 2, 19, ink(YELLOW));
        return;
    }
    if (g->losing) {
        const char *lost = say_text(TEXT_LOSE);
        if (g->losing == 'n')
            return two_lines(s, lost, strlen(lost), say_text(TEXT_LOSE_NEW));
        text(s, 12, 114, lost, OS_FONT_15_BOLD, GFX_LEFT, WHITE_RGB);
        return choices(s, 129, g->yes, TEXT_OPEN_INSTEAD);
    }
    if (g->state != READY || !g->count)
        return;
    const char *file = file_of(g, g->selected);
    size_t length = strlen(file) - 4;
    if (g->confirm) {
        text(s, 12, 114, say_text(TEXT_DELETE), OS_FONT_15_BOLD, GFX_LEFT, WHITE_RGB);
        return choices(s, 129, g->yes, TEXT_DELETE_IT);
    }
    if (*mark_of(g, g->selected) & BAD)
        return two_lines(s, file, length, say_text(TEXT_REFUSED));
    char date[48];
    when(date_of(g, g->selected), date, sizeof date);
    int date_w = *date ? gfx_text_width(small.font, date, strlen(date), 0) + 8 : 0;
    int w = gfx_text_ellipsis(s, 12, 121, file, length, GFX_W - 24 - date_w, &name);
    gfx_text(s, 20 + w, 121, date, strlen(date), &small);
}

/* Text broken into lines at spaces, three at most. */
static void paragraph(gfx_surface_t *s, int y, const char *says)
{
    gfx_style_t style = {os_font(OS_FONT_15), GFX_LEFT, 0, ink(WHITE_RGB)};
    const char *end = says + strlen(says);
    for (int line = 0; line < 3 && says < end; line++, y += 20) {
        size_t n = gfx_text_fit(style.font, says, (size_t)(end - says), 0, GFX_W - 24);
        if (says + n < end && line < 2) {
            size_t space = n;
            while (space > 0 && says[space] != ' ')
                space--;
            n = space ? space : n;
        }
        if (line == 2)
            n = (size_t)(end - says);
        gfx_text_ellipsis(s, 12, y, says, n, GFX_W - 24, &style);
        says += n;
        while (says < end && *says == ' ')
            says++;
    }
}

static void draw_all(paint_t *p, gfx_surface_t *s)
{
    gallery_t *g = &p->gallery;
    char count[40];
    gfx_clear(s, ink(NIGHT).value);
    text(s, 12, 24, say_text(TEXT_DRAWINGS), OS_FONT_19_BOLD, GFX_LEFT, WHITE_RGB);
    if (g->state == READY && g->count) {
        text_drawings_count(os_language(), count, sizeof count, g->count + g->hidden);
        text(s, GFX_W - 12, 24, count, OS_FONT_12, GFX_RIGHT, PALE);
        gfx_round(s, &(gfx_round_t){GFX_FX(8), GFX_FX(34), GFX_FX(116), GFX_FX(68), GFX_FX(9)},
                  ink(WHITE_RGB));
        for (int k = 0; k < SLOTS; k++)
            if (g->selected + k < g->count)
                draw_empty_picture(s, &slots[k]);
    } else if (g->state != SCANNING) {
        int says = g->state == READY        ? TEXT_EMPTY
                   : g->error == OS_NO_CARD ? TEXT_NO_CARD
                                            : TEXT_UNREADABLE;
        paragraph(s, 60, say_text(says));
    }
}

int64_t gallery_draw(paint_t *p, gfx_surface_t *s, int64_t now)
{
    gallery_t *g = &p->gallery;
    bool busy = false;
    if (p->dirty && now >= p->retry_at) {
        save_step(p, now);
        busy = p->save.file;
        if (!p->save.file && !p->dirty)
            start_scan(p);
        else if (p->problem && (*p->name || p->problem != OS_NO_CARD))
            notice(p, problem_text(p), now);
    }
    if (!busy && g->state == UNREADABLE && now >= g->retry_at)
        start_scan(p);
    if (!busy && g->state == SCANNING)
        scan_step(p, now);
    if (g->full) {
        draw_all(p, s);
        g->line = true;
    }
    g->full = false;
    if (!busy && g->state == READY)
        busy = picture_step(p, s);
    if (g->line || (g->notice && now >= g->notice_until)) {
        draw_line(p, s, now);
        g->line = false;
    }
    if (busy || g->state == SCANNING || g->reading >= 0)
        return now;
    int64_t next = OS_NEVER;
    if (g->notice)
        next = g->notice_until;
    if (g->state == UNREADABLE && g->retry_at < next)
        next = g->retry_at > now ? g->retry_at : now;
    if (p->dirty && p->retry_at < next)
        next = p->retry_at > now ? p->retry_at : now;
    return next;
}
