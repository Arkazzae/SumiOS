/* Files on the microSD card: browse folders, read text files, rename, move and delete, and see
 * what fills the card.
 *
 * A folder is read a few entries per frame into a pool, sorted as it comes in. Walking the whole
 * card, to count it or to delete a folder, keeps only the path and how far each folder is read,
 * and opens one folder at a time. */
#include <stdio.h>
#include <string.h>

#include "sumios.h"
#include "text.h"

static const text_t months[] = {
    TEXT_MONTH_1, TEXT_MONTH_2, TEXT_MONTH_3, TEXT_MONTH_4,  TEXT_MONTH_5,  TEXT_MONTH_6,
    TEXT_MONTH_7, TEXT_MONTH_8, TEXT_MONTH_9, TEXT_MONTH_10, TEXT_MONTH_11, TEXT_MONTH_12,
};

static const char *say(text_t id)
{
    return text_in(os_language(), id);
}

enum {
    POOL = 24 * 1024, /* Names of the entries in the open folder. */
    ENTRIES_MAX = 2048,
    ROWS = 4,
    READ_STEP = 48,  /* Folder entries read per frame. */
    COUNT_STEP = 64, /* Entries counted per frame in the folders of the list. */
    WALK_STEP = 48,  /* Entries per frame when the whole card is counted. */
    DELETE_STEP = 8, /* Files or folders deleted per frame. */
    DEPTH = 24,      /* Deeper folders are left out of the card's totals. */
    WINDOW = 1024,   /* Bytes of a text file read at a time. */
    VIEW_ROWS = 5,
    NOT_COUNTED = 0xFFFF,
    NOTICE = 2500000,
    RETRY = 2000000,
    TYPE_PAUSE = 1000000, /* Letters typed closer together than this make one word to jump to. */
    PLACE_VERSION = 1,
};

enum { BROWSE, MENU, FIELD, ASK, INFO, VIEW, CARD, DELETING };
enum { FOLDER, TEXT, PDF, SOUND, PICTURE, OTHER };
enum { RENAME, MOVE, DELETE, NEW_FOLDER, PUT_HERE, STOP_MOVING, REPLACE };
enum { MUSIC, PHOTOS, RECORDINGS, REST };

static const uint32_t ground = 0xF7F7F7, ink_text = 0x111114, dim = 0x6B6B73, blue = 0x0B5FE0,
                      pale = 0xDCE8FF, white = 0xFFFFFF, track = 0xE2E2E7, red = 0xC62828;

/* --- Icons, in a square of 256 units --- */

#define MOVE_TO   (GFX_PATH_MOVE << 6 | 1)
#define LINES(n)  (GFX_PATH_LINE << 6 | (n))
#define CURVES(n) (GFX_PATH_QUAD << 6 | (n))

#define SHEET                                                                                      \
    MOVE_TO, 56, 16, LINES(2), 144, 16, 144, 88, CURVES(1), 144, 112, 168, 112, LINES(2), 224,     \
        112, 224, 216, CURVES(1), 224, 240, 200, 240, LINES(1), 56, 240, CURVES(1), 32, 240, 32,   \
        216, LINES(1), 32, 40, CURVES(1), 32, 16, 56, 16, MOVE_TO, 168, 16, LINES(2), 224, 72,     \
        168, 72

static const uint8_t folder_icon[] = {
    MOVE_TO,   40,  40,  LINES(1), 100, 40,           CURVES(1), 112,
    40,        120, 50,  LINES(2), 132, 64,           216,       64,
    CURVES(1), 240, 64,  240,      88,  LINES(1),     240,       192,
    CURVES(1), 240, 216, 216,      216, LINES(1),     40,        216,
    CURVES(1), 16,  216, 16,       192, LINES(1),     16,        64,
    CURVES(1), 16,  40,  40,       40,  GFX_PATH_END,
};
static const uint8_t sheet_icon[] = {SHEET, GFX_PATH_END};
static const uint8_t text_icon[] = {
    SHEET,   MOVE_TO, 72,  144,      LINES(3), 72,  168, 184, 168, 184, 144,
    MOVE_TO, 72,      192, LINES(3), 72,       216, 152, 216, 152, 192, GFX_PATH_END,
};
static const uint8_t note_icon[] = {
    MOVE_TO, 128, 184, CURVES(8), 128, 201, 116,      212, 105,          224, 88,
    224,     71,  224, 60,        212, 48,  201,      48,  184,          48,  167,
    60,      156, 71,  144,       88,  144, 105,      144, 116,          156, 128,
    167,     128, 184, MOVE_TO,   104, 184, LINES(6), 104, 32,           128, 32,
    208,     72,  208, 112,       128, 80,  128,      184, GFX_PATH_END,
};
static const uint8_t picture_icon[] = {
    MOVE_TO,   48,  40,      LINES(1),  208, 40,       CURVES(1),    240, 40,        240, 72,
    LINES(1),  240, 184,     CURVES(1), 240, 216,      208,          216, LINES(1),  48,  216,
    CURVES(1), 16,  216,     16,        184, LINES(1), 16,           72,  CURVES(1), 16,  40,
    48,        40,  MOVE_TO, 40,        192, LINES(4), 216,          192, 168,       136, 144,
    160,       104, 112,     MOVE_TO,   200, 88,       CURVES(8),    200, 80,        194, 74,
    188,       68,  180,     68,        172, 68,       166,          74,  160,       80,  160,
    88,        160, 96,      166,       102, 172,      108,          180, 108,       188, 108,
    194,       102, 200,     96,        200, 88,       GFX_PATH_END,
};

typedef struct {
    uint32_t size;
    uint16_t items; /* In a folder, NOT_COUNTED until it is counted. */
    uint8_t kind;
    char name[];
} entry_t;

/* Goes through every folder below one, one folder open at a time. */
typedef struct {
    char path[OS_PATH_MAX + 1];
    uint32_t read[DEPTH]; /* Entries already taken in each folder on the way. */
    uint32_t skipped;     /* Entries read in the open folder, to find the place again. */
    uint8_t depth;
    os_folder_t *folder;
} walk_t;

typedef struct {
    uint8_t screen;
    char path[OS_PATH_MAX + 1]; /* The folder on the screen, "/" for the card. */
    bool listed, carrying, full;
    bool view_again; /* The file that was open when the app closed opens once the folder is read. */
    os_error_t error; /* Why the folder could not be read. */

    uint16_t order[ENTRIES_MAX]; /* Offsets in the pool, in the order shown. */
    uint8_t pool[POOL];
    uint16_t count, used;
    uint32_t hidden;
    int16_t selected, first;
    os_folder_t *folder;
    char select[OS_NAME_MAX + 1]; /* Selected when the folder is read. */

    os_folder_t *counting; /* A folder of the list whose items are being counted. */
    int16_t counting_entry;
    uint16_t counted;

    char typed[24];
    uint8_t typed_length;
    int64_t typed_at;

    uint8_t menu[4], menu_size, menu_selected, action;
    bool yes; /* The second answer is chosen in the question. */
    char field[OS_NAME_MAX + 1];
    uint16_t field_cursor;
    const char *field_problem;
    char carry[OS_PATH_MAX + 1];
    char notice[48];
    int64_t notice_until, retry_at;

    os_file_t *file;
    uint32_t view_top, file_size, file_changed;
    char window[WINDOW];
    uint16_t window_size;

    walk_t walk;
    bool walk_done;
    uint32_t deleted;
    uint64_t kinds[4];
    uint32_t free_kb, total_kb;

    uint32_t shown[ROWS]; /* What each row showed. */
} files_t;

typedef struct {
    uint8_t version, screen;
    uint32_t view_top;
    char path[OS_PATH_MAX + 1];
    char name[OS_NAME_MAX + 1];
} place_t;

static gfx_ink_t ink(uint32_t rgb)
{
    return (gfx_ink_t){gfx_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb), 255};
}

static void text(gfx_surface_t *s, int x, int y, const char *line, os_font_t font,
                 gfx_align_t align, uint32_t colour)
{
    gfx_style_t style = {os_font(font), align, 0, ink(colour)};
    gfx_text_ellipsis(s, x, y, line, strlen(line), GFX_W - 24, &style);
}

/* A long name keeps its ending: "holiday-2026-…-final.jpg". */
static void middle(gfx_surface_t *s, int x, int y, const char *name, int width,
                   const gfx_style_t *style)
{
    static const char dots[] = "\xe2\x80\xa6";
    const gfx_font_t *f = style->font;
    size_t n = strlen(name), head, tail = n;
    char line[OS_PATH_MAX + 4];
    if (gfx_text_width(f, name, n, 0) <= width) {
        gfx_text(s, x, y, name, n, style);
        return;
    }
    int room = width - gfx_text_width(f, dots, 3, 0);
    head = gfx_text_fit(f, name, n, 0, room / 2);
    room -= gfx_text_width(f, name, head, 0);
    while (tail > head) {
        size_t back = tail - 1;
        while (back > head && (name[back] & 0xC0) == 0x80)
            back--;
        if (gfx_text_width(f, name + back, n - back, 0) > room)
            break;
        tail = back;
    }
    memcpy(line, name, head);
    memcpy(line + head, dots, 3);
    memcpy(line + head + 3, name + tail, n - tail + 1);
    gfx_text(s, x, y, line, strlen(line), style);
}

/* --- Names --- */

static const char *extension(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot && dot != name ? dot + 1 : "";
}

static bool one_of(const char *ending, const char *list)
{
    char lower[8];
    size_t n = strlen(ending);
    if (!n || n >= sizeof lower)
        return false;
    for (size_t i = 0; i <= n; i++)
        lower[i] = ending[i] >= 'A' && ending[i] <= 'Z' ? (char)(ending[i] | 32) : ending[i];
    for (const char *p = list; (p = strstr(p, lower)); p += n)
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || !p[n]))
            return true;
    return false;
}

static int kind_of(const char *name, bool folder)
{
    const char *e = extension(name);
    if (folder)
        return FOLDER;
    if (one_of(e, "txt md csv json log ini cfg conf xml html htm yml yaml toml c h py js sh"))
        return TEXT;
    if (one_of(e, "pdf"))
        return PDF;
    if (one_of(e, "mp3 wav flac ogg m4a aac"))
        return SOUND;
    if (one_of(e, "jpg jpeg png gif bmp webp heic"))
        return PICTURE;
    return OTHER;
}

/* Letters of Latin-1 and Latin Extended-A without their accents, from U+00C0. */
static const char base_letters[] =
    "aaaaaaaceeeeiiiidnooooo ouuuuytsaaaaaaaceeeeiiiidnooooo ouuuuyty"
    "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllll"
    "lllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";

static uint32_t fold(uint32_t c)
{
    if (c >= 'A' && c <= 'Z')
        return c | 32;
    if (c >= 0xC0 && c < 0x180 && base_letters[c - 0xC0] != ' ')
        return (uint32_t)base_letters[c - 0xC0];
    return c;
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

/* Names as a person sorts them: without case and accents, and file2 before file10. */
static int natural(const char *a, const char *b)
{
    const char *p = a, *q = b, *p_end = a + strlen(a), *q_end = b + strlen(b);
    while (p < p_end && q < q_end) {
        if (digit(*p) && digit(*q)) {
            while (*p == '0' && digit(p[1]))
                p++;
            while (*q == '0' && digit(q[1]))
                q++;
            size_t m = 0, n = 0;
            while (digit(p[m]))
                m++;
            while (digit(q[n]))
                n++;
            int order = m != n ? (m < n ? -1 : 1) : memcmp(p, q, m);
            if (order)
                return order;
            p += m;
            q += n;
            continue;
        }
        uint32_t x = fold(gfx_utf8(&p, p_end)), y = fold(gfx_utf8(&q, q_end));
        if (x != y)
            return x < y ? -1 : 1;
    }
    return p < p_end ? 1 : q < q_end ? -1 : strcmp(a, b);
}

/* `folder` + "/" + `name`. False when it does not fit. */
static bool join(char out[OS_PATH_MAX + 1], const char *folder, const char *name)
{
    size_t f = strlen(folder), n = strlen(name), slash = f > 1;
    if (f + slash + n > OS_PATH_MAX)
        return false;
    memmove(out + f + slash, name, n + 1);
    if (out != folder)
        memcpy(out, folder, f);
    if (slash)
        out[f] = '/';
    return true;
}

/* Cuts the last part off a path. */
static void parent(char *path)
{
    char *slash = strrchr(path, '/');
    slash[slash == path] = 0;
}

static const char *last_part(const char *path)
{
    return path[1] ? strrchr(path, '/') + 1 : say(TEXT_CARD);
}

/* "2.1 MB", "340 KB", "64 GB". */
static void bytes(uint64_t size, char *out, size_t room)
{
    static const text_t units[] = {TEXT_KB, TEXT_MB, TEXT_GB, TEXT_TB};
    uint64_t amount = (size + 1023) / 1024;
    int unit = 0;
    if (!size) {
        snprintf(out, room, "%s", say(TEXT_EMPTY));
        return;
    }
    while (amount >= 1000 * 1024 && unit < 2) {
        amount /= 1024;
        unit++;
    }
    unsigned tenths = (unsigned)((amount * 10 + 512) / 1024);
    if (amount < 1000)
        snprintf(out, room, "%u %s", (unsigned)amount, say(units[unit]));
    else if (tenths < 100)
        snprintf(out, room, "%u%s%u %s", tenths / 10, say(TEXT_DECIMAL), tenths % 10,
                 say(units[unit + 1]));
    else
        snprintf(out, room, "%u %s", (unsigned)((amount + 512) / 1024), say(units[unit + 1]));
}

/* --- The folder on the screen --- */

static const entry_t *entry(const files_t *f, int i)
{
    return (const entry_t *)(const void *)(f->pool + f->order[i]);
}

static entry_t *entry_to_change(files_t *f, int i)
{
    return (entry_t *)(void *)(f->pool + f->order[i]);
}

static bool before(const entry_t *a, int kind, const char *name)
{
    if ((a->kind == FOLDER) != (kind == FOLDER))
        return a->kind == FOLDER;
    return natural(a->name, name) < 0;
}

static size_t record_size(size_t name)
{
    return (sizeof(entry_t) + name + 1 + 3) & ~(size_t)3;
}

static void drop_last(files_t *f)
{
    uint16_t at = f->order[--f->count];
    size_t size = record_size(strlen(entry(f, f->count)->name));
    memmove(f->pool + at, f->pool + at + size, f->used - at - size);
    f->used -= (uint16_t)size;
    for (int i = 0; i < f->count; i++)
        if (f->order[i] > at)
            f->order[i] -= (uint16_t)size;
}

/* Keeps the entry in order. When memory runs out the ones that sort last are not kept. */
static void keep(files_t *f, const os_entry_t *found)
{
    int kind = kind_of(found->name, found->folder), low = 0, high = f->count;
    size_t size = record_size(strlen(found->name));
    while (low < high) {
        int middle_entry = (low + high) / 2;
        if (before(entry(f, middle_entry), kind, found->name))
            low = middle_entry + 1;
        else
            high = middle_entry;
    }
    while (f->count == ENTRIES_MAX || f->used + size > POOL) {
        f->hidden++;
        if (low == f->count)
            return;
        drop_last(f);
    }
    entry_t *e = (entry_t *)(void *)(f->pool + f->used);
    e->size = found->size;
    e->items = NOT_COUNTED;
    e->kind = (uint8_t)kind;
    strcpy(e->name, found->name);
    memmove(f->order + low + 1, f->order + low, (size_t)(f->count - low) * sizeof *f->order);
    f->order[low] = f->used;
    f->used += (uint16_t)size;
    f->count++;
}

static void stop_counting(files_t *f)
{
    if (f->counting)
        os_folder_close(f->counting);
    f->counting = NULL;
}

/* Reads the folder again, and selects `select` when it is there. */
static void relist(files_t *f, const char *select)
{
    stop_counting(f);
    if (f->folder)
        os_folder_close(f->folder);
    f->folder = NULL;
    snprintf(f->select, sizeof f->select, "%s", select);
    f->count = f->used = 0;
    f->hidden = 0;
    f->selected = f->first = 0;
    f->listed = false;
    f->error = OS_OK;
    f->screen = BROWSE;
    f->full = true;
}

static bool strip_shown(const files_t *f)
{
    return f->carrying || *f->notice;
}

static int visible_rows(const files_t *f)
{
    return strip_shown(f) ? ROWS - 1 : ROWS;
}

static void show_selected(files_t *f)
{
    if (f->selected < f->first)
        f->first = f->selected;
    if (f->selected >= f->first + visible_rows(f))
        f->first = (int16_t)(f->selected - visible_rows(f) + 1);
}

static void list_step(files_t *f)
{
    os_entry_t found;
    if (!f->folder && !(f->folder = os_folder_open(f->path))) {
        f->error = os_error();
        f->listed = true;
        return;
    }
    for (int i = 0; i < READ_STEP; i++) {
        if (!os_folder_next(f->folder, &found)) {
            f->error = os_error();
            if (f->error)
                f->count = f->used = f->hidden = 0;
            os_folder_close(f->folder);
            f->folder = NULL;
            f->listed = true;
            break;
        }
        keep(f, &found);
    }
    if (!f->listed)
        return;
    for (int i = 0; i < f->count; i++)
        if (!strcmp(entry(f, i)->name, f->select))
            f->selected = (int16_t)i;
    f->first = f->selected > 0 ? f->selected - 1 : 0;
    show_selected(f);
    f->full = true;
}

/* Counts the items of the folders on the screen, a few at a time. */
static void count_step(files_t *f)
{
    char path[OS_PATH_MAX + 1];
    os_entry_t found;
    if (!f->counting) {
        int i = f->first, end = f->first + visible_rows(f);
        while (i < end && i < f->count &&
               (entry(f, i)->kind != FOLDER || entry(f, i)->items != NOT_COUNTED))
            i++;
        if (i == end || i >= f->count || !join(path, f->path, entry(f, i)->name))
            return;
        f->counting = os_folder_open(path);
        f->counting_entry = (int16_t)i;
        f->counted = 0;
        if (!f->counting) {
            entry_to_change(f, i)->items = 0;
            return;
        }
    }
    for (int i = 0; i < COUNT_STEP; i++) {
        if (!os_folder_next(f->counting, &found)) {
            entry_to_change(f, f->counting_entry)->items = f->counted;
            stop_counting(f);
            return;
        }
        f->counted += f->counted < NOT_COUNTED - 1;
    }
}

static bool counting_needed(const files_t *f)
{
    for (int i = f->first; i < f->first + visible_rows(f) && i < f->count; i++)
        if (entry(f, i)->kind == FOLDER && entry(f, i)->items == NOT_COUNTED)
            return true;
    return false;
}

static void notice(files_t *f, const char *line, int64_t now)
{
    snprintf(f->notice, sizeof f->notice, "%s", line);
    f->notice_until = now + NOTICE;
    f->full = true;
}

static void go_into(files_t *f, const char *name, int64_t now)
{
    char path[OS_PATH_MAX + 1];
    if (!join(path, f->path, name))
        return notice(f, say(TEXT_PATH_OPEN), now);
    strcpy(f->path, path);
    relist(f, "");
}

static void go_up(files_t *f)
{
    char from[OS_NAME_MAX + 1];
    snprintf(from, sizeof from, "%s", last_part(f->path));
    parent(f->path);
    relist(f, from);
}

/* Selects the first name that starts with the letters typed so far. */
static void jump(files_t *f, const char *typed, size_t size, int64_t now)
{
    if (now - f->typed_at > TYPE_PAUSE)
        f->typed_length = 0;
    f->typed_at = now;
    if (f->typed_length + size >= sizeof f->typed)
        return;
    memcpy(f->typed + f->typed_length, typed, size);
    f->typed_length = (uint8_t)(f->typed_length + size);
    f->typed[f->typed_length] = 0;
    for (int i = 0; i < f->count; i++) {
        const char *p = entry(f, i)->name, *q = f->typed, *q_end = q + f->typed_length;
        const char *p_end = p + strlen(p);
        bool same = true;
        while (same && q < q_end)
            same = p < p_end && fold(gfx_utf8(&p, p_end)) == fold(gfx_utf8(&q, q_end));
        if (same) {
            f->selected = (int16_t)i;
            show_selected(f);
            return;
        }
    }
}

/* --- Walking the card --- */

static void walk_start(walk_t *w, const char *path)
{
    if (w->folder)
        os_folder_close(w->folder);
    memset(w, 0, sizeof *w);
    snprintf(w->path, sizeof w->path, "%s", path);
}

static void walk_stop(walk_t *w)
{
    if (w->folder)
        os_folder_close(w->folder);
    w->folder = NULL;
}

static int share_of(const char *name)
{
    const char *e = extension(name);
    if (one_of(e, "mp3 flac ogg m4a aac"))
        return MUSIC;
    if (one_of(e, "jpg jpeg png gif bmp webp heic"))
        return PHOTOS;
    if (one_of(e, "wav"))
        return RECORDINGS;
    return REST;
}

/* Adds up a few entries of the card. Entries read again to find the place in a folder that was
 * closed on the way down count too, so a frame never reads more than WALK_STEP. */
static void card_step(files_t *f)
{
    walk_t *w = &f->walk;
    os_entry_t found;
    for (int i = 0; i < WALK_STEP && !f->walk_done; i++) {
        if (!w->folder) {
            w->folder = os_folder_open(w->path);
            w->skipped = 0;
        }
        if (!w->folder || !os_folder_next(w->folder, &found)) {
            walk_stop(w);
            if (os_error() == OS_NO_CARD) {
                f->total_kb = 0;
                f->full = true;
            }
            f->walk_done = !w->depth || os_error() == OS_NO_CARD;
            if (!f->walk_done) {
                parent(w->path);
                w->depth--;
            }
        } else if (w->skipped++ >= w->read[w->depth]) {
            w->read[w->depth]++;
            if (!found.folder) {
                f->kinds[share_of(found.name)] += found.size;
            } else if (w->depth + 1 < DEPTH && join(w->path, w->path, found.name)) {
                walk_stop(w);
                w->read[++w->depth] = 0;
            }
        }
    }
}

static void stop_deleting(files_t *f, const char *why, int64_t now)
{
    char line[sizeof f->notice], removed[11];
    snprintf(removed, sizeof removed, "%u", (unsigned)f->deleted);
    text_interrupted(os_language(), line, sizeof line, why, removed);
    relist(f, "");
    notice(f, line, now);
}

/* Deletes what is in a folder from the bottom up, then the folder. Every step opens the folder
 * again and takes its first entry, so nothing is read twice. */
static void delete_step(files_t *f, int64_t now)
{
    walk_t *w = &f->walk;
    os_entry_t found;
    char path[OS_PATH_MAX + 1];
    for (int i = 0; i < DELETE_STEP; i++) {
        os_folder_t *folder = os_folder_open(w->path);
        bool more = folder && os_folder_next(folder, &found);
        bool failed = !folder || (!more && os_error() != OS_OK);
        if (folder)
            os_folder_close(folder);
        failed |= more && !join(path, w->path, found.name);
        if (!failed && more && found.folder && w->depth + 1 < DEPTH) {
            strcpy(w->path, path);
            w->depth++;
            continue;
        }
        if (failed || !os_remove(more ? path : w->path))
            return stop_deleting(
                f, os_error() == OS_NO_CARD ? say(TEXT_CARD_OUT) : say(TEXT_CANNOT_CONTINUE), now);
        f->deleted++;
        if (more)
            continue;
        if (!w->depth)
            return relist(f, "");
        parent(w->path);
        w->depth--;
    }
}

/* --- Changes --- */

static const char *failure(void)
{
    os_error_t e = os_error();
    return e == OS_NO_CARD ? say(TEXT_CARD_OUT)
           : e == OS_FULL  ? say(TEXT_CARD_FULL)
                           : say(TEXT_FAILED);
}

static const entry_t *selected(const files_t *f)
{
    return f->listed && f->count ? entry(f, f->selected) : NULL;
}

static void open_menu(files_t *f)
{
    static const uint8_t usual[] = {RENAME, MOVE, DELETE, NEW_FOLDER};
    static const uint8_t moving[] = {PUT_HERE, STOP_MOVING, NEW_FOLDER};
    if (!f->listed || f->error)
        return;
    f->menu_size = 0;
    if (f->carrying)
        memcpy(f->menu, moving, f->menu_size = sizeof moving);
    else if (selected(f))
        memcpy(f->menu, usual, f->menu_size = sizeof usual);
    else
        f->menu[f->menu_size++] = NEW_FOLDER;
    f->menu_selected = 0;
    f->screen = MENU;
    f->full = true;
}

static void start_field(files_t *f, int action, const char *name)
{
    snprintf(f->field, sizeof f->field, "%s", name);
    f->field_cursor = (uint16_t)strlen(f->field);
    f->field_problem = NULL;
    f->action = (uint8_t)action;
    f->screen = FIELD;
    os_typing(true);
}

static void back(files_t *f)
{
    f->screen = BROWSE;
    f->full = true;
}

static void ask(files_t *f, int action)
{
    f->action = (uint8_t)action;
    f->screen = ASK;
    f->yes = false;
}

static void put_down(files_t *f, int64_t now)
{
    const char *name = last_part(f->carry);
    char to[OS_PATH_MAX + 1];
    os_entry_t there, moving;
    size_t n = strlen(f->carry);
    back(f);
    if (!join(to, f->path, name))
        return notice(f, say(TEXT_PATH_LONG), now);
    if (!strcmp(to, f->carry)) {
        f->carrying = false;
        return;
    }
    if (!strncmp(to, f->carry, n) && to[n] == '/')
        return notice(f, say(TEXT_RECURSIVE), now);
    if (os_look(to, &there)) {
        if (there.folder || !os_look(f->carry, &moving) || moving.folder)
            return notice(f, say(TEXT_EXISTS), now);
        return ask(f, REPLACE);
    }
    if (!os_rename(f->carry, to))
        return notice(f, failure(), now);
    f->carrying = false;
    relist(f, name);
}

static void choose(files_t *f, int action, int64_t now)
{
    const entry_t *e = selected(f);
    back(f);
    if (action == RENAME && e)
        start_field(f, RENAME, e->name);
    else if (action == NEW_FOLDER)
        start_field(f, NEW_FOLDER, "");
    else if (action == MOVE && e && join(f->carry, f->path, e->name))
        f->carrying = true;
    else if (action == DELETE && e)
        ask(f, DELETE);
    else if (action == PUT_HERE)
        put_down(f, now);
    else if (action == STOP_MOVING)
        f->carrying = false;
    show_selected(f);
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c | 32) : c;
}

/* The card does not tell names apart by case, so "Notes" can become "notes". */
static bool same_letters(const char *a, const char *b)
{
    for (; *a && lower(*a) == lower(*b); a++)
        b++;
    return lower(*a) == lower(*b);
}

static const char *name_problem(const char *name)
{
    size_t n = strlen(name);
    if (!n)
        return say(TEXT_NAME);
    if (name[strcspn(name, "\\/:*?\"<>|")])
        return say(TEXT_INVALID);
    if (name[n - 1] == '.' || name[n - 1] == ' ' || name[0] == ' ')
        return say(TEXT_ENDS);
    return NULL;
}

static void finish_field(files_t *f)
{
    char to[OS_PATH_MAX + 1], from[OS_PATH_MAX + 1];
    const entry_t *e = selected(f);
    os_entry_t there;
    f->field_problem = name_problem(f->field);
    if (!f->field_problem && !join(to, f->path, f->field))
        f->field_problem = say(TEXT_NAME_LONG);
    if (f->field_problem)
        return;
    if (f->action == RENAME && e && !strcmp(e->name, f->field)) {
        f->screen = BROWSE;
    } else if (os_look(to, &there) &&
               !(f->action == RENAME && e && same_letters(e->name, f->field))) {
        f->field_problem = say(TEXT_TAKEN);
    } else if (f->action == NEW_FOLDER ? os_make_folder(to)
                                       : e && join(from, f->path, e->name) && os_rename(from, to)) {
        relist(f, f->field);
    } else {
        f->field_problem = failure();
    }
    if (f->screen != FIELD)
        os_typing(false);
}

static void field_key(files_t *f, int code, const char *typed, size_t size)
{
    char *t = f->field;
    size_t n = strlen(t);
    uint16_t c = f->field_cursor;
    if (code == OS_KEY_ESC) {
        f->screen = BROWSE;
        os_typing(false);
    } else if (code == OS_KEY_ENTER) {
        finish_field(f);
    } else if (code == OS_KEY_BACKSPACE && c) {
        uint16_t from = c - 1;
        while (from && (t[from] & 0xC0) == 0x80)
            from--;
        memmove(t + from, t + c, n - c + 1);
        f->field_cursor = from;
    } else if (code == OS_KEY_LEFT && c) {
        for (c--; c && (t[c] & 0xC0) == 0x80; c--)
            ;
        f->field_cursor = c;
    } else if (code == OS_KEY_RIGHT && c < n) {
        for (c++; c < n && (t[c] & 0xC0) == 0x80; c++)
            ;
        f->field_cursor = c;
    } else if (size && n + size <= OS_NAME_MAX) {
        memmove(t + c + size, t + c, n - c + 1);
        memcpy(t + c, typed, size);
        f->field_cursor = (uint16_t)(c + size);
    }
    f->full = true;
}

static void answer(files_t *f, int64_t now)
{
    char path[OS_PATH_MAX + 1], to[OS_PATH_MAX + 1];
    const entry_t *e = selected(f);
    back(f);
    if (f->action == REPLACE) {
        if (join(to, f->path, last_part(f->carry)) && os_remove(to) && os_rename(f->carry, to)) {
            f->carrying = false;
            return relist(f, last_part(to));
        }
        return notice(f, failure(), now);
    }
    if (!e || !join(path, f->path, e->name))
        return;
    if (os_remove(path))
        return relist(f, "");
    if (e->kind != FOLDER || os_error() == OS_NO_CARD)
        return notice(f, failure(), now);
    walk_start(&f->walk, path);
    snprintf(f->select, sizeof f->select, "%s", e->name);
    f->deleted = 0;
    f->screen = DELETING;
}

/* --- Reading a text file --- */

static void load_window(files_t *f, uint32_t at)
{
    f->window_size = 0;
    if (os_seek(f->file, at))
        f->window_size = (uint16_t)os_read(f->file, f->window, WINDOW);
}

static bool line_end(char c)
{
    return c == '\n' || c == '\r';
}

/* Where a row of the window that starts at `from` ends. */
static uint16_t view_wrap(const files_t *f, uint16_t from)
{
    const gfx_font_t *font = os_font(OS_FONT_14);
    uint16_t p = from, space = 0;
    int x = 0;
    while (p < f->window_size && !line_end(f->window[p])) {
        const char *q = f->window + p;
        gfx_utf8(&q, f->window + f->window_size);
        uint16_t next = (uint16_t)(q - f->window);
        int w = gfx_text_width(font, f->window[p] == '\t' ? " " : f->window + p,
                               f->window[p] == '\t' ? 1 : next - p, 0);
        if (f->window[p] != ' ' && x + w > GFX_W - 24)
            return space ? space : p > from ? p : next;
        x += w;
        p = next;
        if (f->window[p - 1] == ' ')
            space = p;
    }
    return p;
}

static uint16_t view_next(const files_t *f, uint16_t end)
{
    if (end < f->window_size && f->window[end] == '\r')
        end++;
    if (end < f->window_size && f->window[end] == '\n' && (!end || f->window[end - 1] != '\n'))
        end++;
    return end;
}

static int view_rows(const files_t *f, uint16_t starts[VIEW_ROWS + 1])
{
    int n = 0;
    uint16_t p = 0;
    for (; n < VIEW_ROWS && (p < f->window_size || !n); n++) {
        starts[n] = p;
        p = view_next(f, view_wrap(f, p));
    }
    starts[n] = p;
    return n;
}

static void view_down(files_t *f, int rows)
{
    uint16_t starts[VIEW_ROWS + 1];
    int n = view_rows(f, starts), step = rows < n ? rows : n;
    if (f->view_top + starts[n] >= f->file_size || !step)
        return;
    f->view_top += starts[step];
    load_window(f, f->view_top);
}

/* The row before the top. A paragraph longer than the window starts at the window's edge. */
static void view_up(files_t *f)
{
    uint32_t from = f->view_top > WINDOW ? f->view_top - WINDOW : 0;
    if (!f->view_top)
        return;
    load_window(f, from);
    uint16_t end = (uint16_t)(f->view_top - from), p = end, row;
    p -= p && f->window[p - 1] == '\n';
    p -= p && f->window[p - 1] == '\r';
    while (p && !line_end(f->window[p - 1]))
        p--;
    for (row = p;;) {
        uint16_t next = view_next(f, view_wrap(f, row));
        if (next >= end || next == row)
            break;
        row = next;
    }
    f->view_top = from + row;
    load_window(f, f->view_top);
}

static void open_file(files_t *f, const entry_t *e, uint32_t top)
{
    char path[OS_PATH_MAX + 1];
    os_entry_t found;
    if (!join(path, f->path, e->name) || !os_look(path, &found))
        return;
    f->file_size = found.size;
    f->file_changed = found.changed;
    f->screen = INFO;
    f->full = true;
    if (e->kind != TEXT || !(f->file = os_open(path, OS_READ)))
        return;
    f->screen = VIEW;
    f->view_top = top < found.size ? top : 0;
    load_window(f, f->view_top);
}

static void open_card(files_t *f)
{
    walk_start(&f->walk, "/");
    f->walk_done = false;
    memset(f->kinds, 0, sizeof f->kinds);
    if (!os_space(&f->free_kb, &f->total_kb))
        f->total_kb = 0;
    stop_counting(f);
    f->screen = CARD;
    f->full = true;
}

/* --- Keys --- */

static bool browse_key(files_t *f, int code, const char *typed, size_t size, int64_t now)
{
    const entry_t *e = selected(f);
    bool root = !f->path[1];
    if (code == OS_KEY_ESC && root)
        return false;
    if (code == OS_KEY_ESC || (code == OS_KEY_LEFT && !root))
        go_up(f);
    else if (code == OS_KEY_LEFT)
        open_card(f);
    else if (code == OS_KEY_UP && f->selected > 0)
        f->selected--;
    else if (code == OS_KEY_DOWN && f->selected + 1 < f->count)
        f->selected++;
    else if ((code == OS_KEY_ENTER || code == OS_KEY_RIGHT) && e && e->kind == FOLDER)
        go_into(f, e->name, now);
    else if ((code == OS_KEY_ENTER || code == OS_KEY_RIGHT) && e)
        open_file(f, e, 0);
    else if (code == OS_KEY_TAB)
        open_menu(f);
    else if (code == OS_KEY_BACKSPACE && e && !f->carrying)
        choose(f, DELETE, now);
    else if (size && code != OS_KEY_ENTER && f->listed)
        jump(f, typed, size, now);
    show_selected(f);
    return true;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    files_t *f = app;
    char typed[3];
    size_t size = os_key_text(key, typed);
    int code = key->code;
    if (key->kind == OS_RELEASE)
        return true;
    f->view_again = false;
    if (*f->notice) {
        *f->notice = 0;
        f->full = true;
    }
    switch (f->screen) {
    case BROWSE:
        return browse_key(f, code, typed, size, now);
    case MENU:
        if (code == OS_KEY_UP && f->menu_selected > 0)
            f->menu_selected--;
        else if (code == OS_KEY_DOWN && f->menu_selected + 1 < f->menu_size)
            f->menu_selected++;
        else if (code == OS_KEY_ENTER)
            choose(f, f->menu[f->menu_selected], now);
        else if (code == OS_KEY_ESC || code == OS_KEY_TAB)
            back(f);
        return true;
    case FIELD:
        field_key(f, code, typed, size);
        return true;
    case ASK:
        if (code == OS_KEY_LEFT || code == OS_KEY_RIGHT)
            f->yes = code == OS_KEY_RIGHT;
        else if (code == OS_KEY_ENTER && f->yes)
            answer(f, now);
        else if (code == OS_KEY_ENTER || code == OS_KEY_ESC)
            back(f);
        return true;
    case VIEW:
        if (code == OS_KEY_DOWN || code == OS_KEY_RIGHT)
            view_down(f, code == OS_KEY_DOWN ? 1 : VIEW_ROWS);
        for (int i = 0; i < (code == OS_KEY_UP ? 1 : code == OS_KEY_LEFT ? VIEW_ROWS : 0); i++)
            view_up(f);
        if (code == OS_KEY_ESC) {
            os_close(f->file);
            f->file = NULL;
            f->screen = BROWSE;
        }
        f->full = true;
        return true;
    case INFO:
        if (code == OS_KEY_ESC || code == OS_KEY_LEFT || code == OS_KEY_ENTER)
            back(f);
        return true;
    case CARD:
        if (code == OS_KEY_ESC || code == OS_KEY_RIGHT) {
            walk_stop(&f->walk);
            back(f);
        }
        return true;
    default:
        if (code == OS_KEY_ESC) {
            walk_stop(&f->walk);
            stop_deleting(f, say(TEXT_STOPPED), now);
        }
        return true;
    }
}

/* --- Opening and closing --- */

static void open(void *app, int64_t now)
{
    files_t *f = app;
    place_t place = {0};
    os_entry_t found;
    (void)now;
    if (os_load("place", &place, sizeof place) != sizeof place || place.version != PLACE_VERSION ||
        !memchr(place.path, 0, sizeof place.path) || !memchr(place.name, 0, sizeof place.name) ||
        place.path[0] != '/')
        memset(&place, 0, sizeof place);
    else if (place.path[1] &&
             (os_look(place.path, &found) ? !found.folder : os_error() == OS_NOT_FOUND))
        memset(&place, 0, sizeof place);
    snprintf(f->path, sizeof f->path, "%s", place.path[0] ? place.path : "/");
    relist(f, place.name);
    f->view_again = place.screen == VIEW;
    f->view_top = place.view_top;
}

static void close(void *app)
{
    files_t *f = app;
    place_t place = {PLACE_VERSION, f->screen == VIEW ? VIEW : BROWSE, f->view_top, "", ""};
    snprintf(place.path, sizeof place.path, "%s", f->path);
    if (selected(f))
        snprintf(place.name, sizeof place.name, "%s", selected(f)->name);
    else
        snprintf(place.name, sizeof place.name, "%s", f->select);
    if (f->folder)
        os_folder_close(f->folder);
    if (f->file)
        os_close(f->file);
    stop_counting(f);
    walk_stop(&f->walk);
    os_save("place", &place, sizeof place);
}

/* --- Drawing --- */

static void strip(const files_t *f, gfx_surface_t *s)
{
    gfx_style_t style = {os_font(OS_FONT_12_BOLD), GFX_LEFT, 0, ink(white)};
    char line[OS_NAME_MAX + 48];
    gfx_rect(s, 0, 114, GFX_W, GFX_ROWS - 114, ink(*f->notice ? ink_text : blue));
    if (*f->notice)
        snprintf(line, sizeof line, "%s", f->notice);
    else
        text_moving_name(os_language(), line, sizeof line, last_part(f->carry));
    middle(s, 12, 129, line, GFX_W - 24, &style);
}

static void icon(gfx_surface_t *s, int kind, int cx, int cy, bool on)
{
    static const uint8_t *const shapes[] = {folder_icon, text_icon,    sheet_icon,
                                            note_icon,   picture_icon, sheet_icon};
    static const uint32_t colours[] = {0xF2A531, 0x5B6B86, 0xE5483B, 0xE8436F, 0xF59E0B, 0x8A8A96};
    gfx_icon(s, &(gfx_icon_t){shapes[kind]}, GFX_FX(cx), GFX_FX(cy), GFX_FX(20),
             ink(on ? white : colours[kind]));
}

static void items(unsigned n, char *out, size_t room)
{
    if (n == NOT_COUNTED)
        *out = 0;
    else if (!n)
        snprintf(out, room, "%s", say(TEXT_EMPTY));
    else
        text_items(os_language(), out, room, n);
}

static uint32_t row_sign(const files_t *f, int row)
{
    int i = f->first + row;
    bool on = f->screen == MENU ? row == f->menu_selected : i == f->selected;
    if (f->screen == MENU)
        return row < f->menu_size ? 0x80000000u | (uint32_t)f->menu[row] << 8 | on : 0;
    if (row >= visible_rows(f) || i >= f->count)
        return 0;
    return ((uint32_t)i + 1) | (uint32_t)on << 12 | (uint32_t)entry(f, i)->items << 13;
}

static void draw_row(const files_t *f, gfx_surface_t *s, int row)
{
    static const text_t labels[] = {TEXT_RENAME,   TEXT_MOVE,        TEXT_DELETE, TEXT_NEW_FOLDER,
                                    TEXT_PUT_HERE, TEXT_STOP_MOVING, TEXT_REPLACE};
    int y = 34 + row * 25, i = f->first + row;
    if (row >= visible_rows(f) && strip_shown(f))
        return;
    int bottom = row + 1 == visible_rows(f) ? (strip_shown(f) ? 114 : GFX_ROWS) : y + 25;
    bool on = f->screen == MENU ? row == f->menu_selected : i == f->selected;
    gfx_style_t name = {os_font(OS_FONT_15), GFX_LEFT, 0, ink(on ? white : ink_text)};
    char size[24] = "";
    gfx_surface_clip(s, &(gfx_rect_t){0, (int16_t)y, GFX_W, (int16_t)(bottom - y)});
    gfx_clear(s, ink(ground).value);
    if (row_sign(f, row)) {
        if (on)
            gfx_round(s, &(gfx_round_t){GFX_FX(4), GFX_FX(y), GFX_FX(232), GFX_FX(24), GFX_FX(9)},
                      ink(blue));
        if (f->screen == MENU) {
            const char *label = say(labels[f->menu[row]]);
            gfx_text(s, 12, y + 17, label, strlen(label), &name);
        } else {
            const entry_t *e = entry(f, i);
            if (e->kind == FOLDER)
                items(e->items, size, sizeof size);
            else
                bytes(e->size, size, sizeof size);
            int room = GFX_W - 12 - 40 - 8 -
                       gfx_text_width(os_font(OS_FONT_12_BOLD), size, strlen(size), 0);
            icon(s, e->kind, 22, y + 12, on);
            middle(s, 40, y + 17, e->name, room, &name);
            text(s, GFX_W - 12, y + 17, size, OS_FONT_12_BOLD, GFX_RIGHT, on ? pale : dim);
        }
    }
    gfx_surface_clip(s, NULL);
}

static void heading(gfx_surface_t *s, const char *title, const char *right)
{
    gfx_style_t style = {os_font(OS_FONT_19_BOLD), GFX_LEFT, 0, ink(ink_text)};
    int room = GFX_W - 24 - gfx_text_width(os_font(OS_FONT_12_BOLD), right, strlen(right), 0) - 10;
    gfx_rect(s, 0, 0, GFX_W, 34, ink(ground));
    middle(s, 12, 25, title, room, &style);
    text(s, GFX_W - 12, 25, right, OS_FONT_12_BOLD, GFX_RIGHT, dim);
}

static void draw_browse(files_t *f, gfx_surface_t *s)
{
    char right[40] = "", up[OS_PATH_MAX + 1];
    const entry_t *e = selected(f);
    if (f->full) {
        gfx_clear(s, ink(ground).value);
        memset(f->shown, 0xFF, sizeof f->shown);
        if (strip_shown(f))
            strip(f, s);
    }
    if (f->screen == MENU) {
        snprintf(right, sizeof right, "%s", f->carrying ? say(TEXT_MOVING) : "");
        if (f->full)
            heading(s, f->carrying ? last_part(f->carry) : e ? e->name : last_part(f->path), right);
    } else if (f->full) {
        snprintf(up, sizeof up, "%s", f->path);
        parent(up);
        if (f->hidden)
            text_shown(os_language(), right, sizeof right, f->count, f->count + f->hidden);
        else if (!f->listed)
            snprintf(right, sizeof right, "%s", say(TEXT_READING));
        else if (!f->path[1] && !f->error)
            items(f->count, right, sizeof right);
        else if (f->path[1])
            snprintf(right, sizeof right, "%s", last_part(up));
        heading(s, last_part(f->path), right);
    }
    for (int row = 0; row < ROWS && (f->listed || f->screen == MENU); row++) {
        if (row_sign(f, row) != f->shown[row])
            draw_row(f, s, row);
        f->shown[row] = row_sign(f, row);
    }
    if (f->full && f->screen == BROWSE && f->listed && !f->count) {
        const char *line = f->error == OS_NO_CARD ? say(TEXT_NO_CARD)
                           : f->error             ? say(TEXT_UNREADABLE)
                           : f->path[1]           ? say(TEXT_FOLDER_EMPTY)
                                                  : say(TEXT_CARD_EMPTY);
        text(s, 12, 57, line, OS_FONT_15, GFX_LEFT, ink_text);
    }
}

static void draw_field(const files_t *f, gfx_surface_t *s)
{
    const gfx_font_t *font = os_font(OS_FONT_15);
    gfx_style_t style = {font, GFX_LEFT, 0, ink(ink_text)};
    size_t start = 0, n = strlen(f->field);
    while (gfx_text_width(font, f->field + start, f->field_cursor - start, 0) > GFX_W - 28) {
        start++;
        while ((f->field[start] & 0xC0) == 0x80)
            start++;
    }
    gfx_clear(s, ink(ground).value);
    heading(s, f->action == RENAME ? say(TEXT_RENAME) : say(TEXT_NEW_FOLDER), "");
    gfx_text_ellipsis(s, 12, 60, f->field + start, n - start, GFX_W - 24, &style);
    int x = 12 + gfx_text_width(font, f->field + start, f->field_cursor - start, 0);
    gfx_rect(s, x, 47, 2, 17, ink(blue));
    gfx_rect(s, 12, 68, GFX_W - 24, 1, ink(dim));
    if (f->field_problem)
        text(s, 12, 88, f->field_problem, OS_FONT_12_BOLD, GFX_LEFT, red);
}

static void draw_ask(const files_t *f, gfx_surface_t *s)
{
    const entry_t *e = selected(f);
    gfx_style_t style = {os_font(OS_FONT_15), GFX_LEFT, 0, ink(ink_text)};
    char detail[64] = "";
    const char *name = f->action == REPLACE ? last_part(f->carry) : e ? e->name : "";
    gfx_clear(s, ink(ground).value);
    heading(s, f->action == REPLACE ? say(TEXT_REPLACE) : say(TEXT_DELETE), "");
    middle(s, 12, 57, name, GFX_W - 24, &style);
    if (f->action == REPLACE)
        snprintf(detail, sizeof detail, "%s", say(TEXT_FILE_EXISTS));
    else if (e && e->kind == FOLDER && e->items != NOT_COUNTED && e->items)
        text_contents(os_language(), detail, sizeof detail, e->items);
    text(s, 12, 79, detail, OS_FONT_14, GFX_LEFT, dim);

    /* Keep and the action, the chosen one on a blue pill. */
    const char *two[] = {say(TEXT_KEEP), say(f->action == REPLACE ? TEXT_REPLACE : TEXT_DELETE)};
    for (int i = 0, x = 12; i < 2; i++) {
        int w = gfx_text_width(os_font(OS_FONT_14_BOLD), two[i], strlen(two[i]), 0);
        if (i == f->yes)
            gfx_round(s,
                      &(gfx_round_t){GFX_FX(x), GFX_FX(110), GFX_FX(w + 16), GFX_FX(22), GFX_FX(8)},
                      ink(blue));
        text(s, x + 8, 126, two[i], OS_FONT_14_BOLD, GFX_LEFT, i == f->yes ? white : dim);
        x += w + 24;
    }
}

static void draw_info(const files_t *f, gfx_surface_t *s)
{
    static const text_t kinds[] = {TEXT_FOLDER, TEXT_TEXT,    TEXT_PDF,
                                   TEXT_SOUND,  TEXT_PICTURE, TEXT_FILE};
    const entry_t *e = selected(f);
    const gfx_font_t *font = os_font(OS_FONT_17_BOLD);
    gfx_style_t style = {font, GFX_LEFT, 0, ink(ink_text)};
    char line[48], size[24];
    int y = 28;
    gfx_clear(s, ink(ground).value);
    if (!e)
        return;
    for (const char *p = e->name, *end = p + strlen(p); p < end; y += 22) {
        size_t n = gfx_text_fit(font, p, (size_t)(end - p), 0, GFX_W - 24);
        if (y == 28 + 2 * 22) {
            middle(s, 12, y, p, GFX_W - 24, &style);
            p = end;
        } else {
            gfx_text(s, 12, y, p, n, &style);
            p += n;
        }
    }
    bytes(f->file_size, size, sizeof size);
    text_info(os_language(), line, sizeof line, say(kinds[e->kind]), size);
    text(s, 12, y + 6, line, OS_FONT_14, GFX_LEFT, ink_text);
    if (f->file_changed) {
        uint32_t days = f->file_changed / 86400, minutes = f->file_changed / 60 % 1440;
        int year = 1970, month = 0;
        for (;;) {
            unsigned length = year % 4 == 0 && (year % 100 || year % 400 == 0) ? 366 : 365;
            if (days < length)
                break;
            days -= length;
            year++;
        }
        static const uint8_t lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        bool leap = year % 4 == 0 && (year % 100 || year % 400 == 0);
        for (; days >= (unsigned)(lengths[month] + (month == 1 && leap)); month++)
            days -= lengths[month] + (month == 1 && leap);
        char time[6];
        snprintf(time, sizeof time, "%02u:%02u", (unsigned)(minutes / 60),
                 (unsigned)(minutes % 60));
        text_changed(os_language(), line, sizeof line, days + 1, say(months[month]), year,
                     time);
        text(s, 12, y + 26, line, OS_FONT_14, GFX_LEFT, dim);
    }
}

static void draw_view(const files_t *f, gfx_surface_t *s)
{
    gfx_style_t style = {os_font(OS_FONT_14), GFX_LEFT, 0, ink(ink_text)};
    uint16_t starts[VIEW_ROWS + 1];
    char right[16] = "", row[WINDOW];
    int n = view_rows(f, starts);
    gfx_clear(s, ink(ground).value);
    if (f->file_size > f->view_top + starts[n] || f->view_top)
        snprintf(right, sizeof right, "%u%%",
                 (unsigned)((uint64_t)(f->view_top + starts[n]) * 100 / f->file_size));
    heading(s, selected(f) ? selected(f)->name : "", right);
    if (!f->window_size && f->file_size)
        text(s, 12, 52, failure(), OS_FONT_14, GFX_LEFT, red);
    for (int i = 0; i < n; i++) {
        uint16_t end = view_wrap(f, starts[i]), size = end - starts[i];
        memcpy(row, f->window + starts[i], size);
        for (uint16_t k = 0; k < size; k++)
            row[k] = row[k] == '\t' ? ' ' : row[k];
        gfx_text(s, 12, 52 + i * 18, row, size, &style);
    }
}

/* Kilobytes as "21.4" GB. */
static void amount(uint64_t kb, char *out, size_t room)
{
    unsigned tenths = (unsigned)((kb * 10 + (1 << 19)) >> 20);
    if (!tenths)
        snprintf(out, room, "%s", kb ? say(TEXT_SMALL) : "0");
    else
        snprintf(out, room, "%u%s%u", tenths / 10, say(TEXT_DECIMAL), tenths % 10);
}

/* The shares as parts of one rounded bar, a thin gap after each, the free space in grey. */
static void bar(const files_t *f, gfx_surface_t *s, const uint32_t colours[4])
{
    const gfx_round_t shape = {GFX_FX(12), GFX_FX(85), GFX_FX(216), GFX_FX(16), GFX_FX(5)};
    gfx_fx_t x = GFX_FX(12), ends[4] = {0};
    for (int k = 0; k < 4; k++) {
        gfx_fx_t w = (gfx_fx_t)((f->kinds[k] / 1024 * GFX_FX(216)) / f->total_kb);
        if (!f->kinds[k] || x >= GFX_FX(228))
            continue;
        w = w < GFX_FX(3) ? GFX_FX(3) : w > GFX_FX(228) - x ? GFX_FX(228) - x : w;
        int left = x >> 8, right = (x + w + 255) >> 8;
        gfx_surface_clip(s, &(gfx_rect_t){(int16_t)left, 85, (int16_t)(right - left), 16});
        gfx_round(s, &shape, ink(colours[k]));
        x += w;
        ends[k] = x;
    }
    gfx_surface_clip(s, &(gfx_rect_t){(int16_t)(x >> 8), 85, (int16_t)(GFX_W - (x >> 8)), 16});
    gfx_round(s, &shape, ink(track));
    gfx_surface_clip(s, NULL);
    for (int k = 0; k < 4; k++)
        if (ends[k])
            gfx_round(s,
                      &(gfx_round_t){ends[k] - GFX_FX(1.5), GFX_FX(85), GFX_FX(1.5), GFX_FX(16), 0},
                      ink(ground));
}

static void draw_card(const files_t *f, gfx_surface_t *s)
{
    static const text_t names[] = {TEXT_MUSIC, TEXT_PHOTOS, TEXT_RECORDINGS, TEXT_REST};
    static const uint32_t colours[] = {0xE8436F, 0xF59E0B, 0x16A36A, 0x8A8A96};
    gfx_style_t name = {os_font(OS_FONT_12_BOLD), GFX_LEFT, 0, ink(ink_text)};
    gfx_style_t value = {os_font(OS_FONT_12), GFX_LEFT, 0, ink(dim)};
    char number[24], line[32];
    if (f->full) {
        gfx_clear(s, ink(ground).value);
        text(s, 12, 17, say(TEXT_CARD), OS_FONT_12_BOLD, GFX_LEFT, dim);
        if (!f->total_kb) {
            text(s, 12, 57, say(TEXT_NO_CARD), OS_FONT_15, GFX_LEFT, ink_text);
            return;
        }
        uint64_t free_kb = f->free_kb;
        const char *unit = free_kb >= 1024 * 1024 ? say(TEXT_GB_FREE)
                           : free_kb >= 1024      ? say(TEXT_MB_FREE)
                                                  : say(TEXT_KB_FREE);
        if (free_kb >= 1024 * 1024)
            amount(free_kb, number, sizeof number);
        else
            snprintf(number, sizeof number, "%u",
                     (unsigned)(free_kb >= 1024 ? free_kb >> 10 : free_kb));
        gfx_number_style_t big = {GFX_FX(44), GFX_LEFT, false, ink(ink_text)};
        int room = GFX_W - 27 - gfx_text_width(os_font(OS_FONT_17_BOLD), unit, strlen(unit), 0);
        while (big.size > GFX_FX(28) && gfx_number_width(number, big.size, false) > GFX_FX(room))
            big.size -= GFX_FX(2);
        gfx_fx_t w = gfx_number(s, GFX_FX(10), GFX_FX(58), number, &big);
        text(s, 10 + w / 256 + 5, 58, unit, OS_FONT_17_BOLD, GFX_LEFT, ink_text);
        bytes((uint64_t)f->total_kb * 1024, number, sizeof number);
        text_capacity(os_language(), line, sizeof line, number);
        text(s, 12, 76, line, OS_FONT_14, GFX_LEFT, dim);
    }
    if (!f->total_kb)
        return;
    gfx_rect(s, 0, 84, GFX_W, GFX_ROWS - 84, ink(ground));
    bar(f, s, colours);
    for (int k = 0; k < 4; k++) {
        int lx = 12 + k % 2 * 120, ly = 116 + k / 2 * 15;
        gfx_round(s, &(gfx_round_t){GFX_FX(lx), GFX_FX(ly - 8), GFX_FX(8), GFX_FX(8), GFX_FX(2.2)},
                  ink(colours[k]));
        const char *label = say(names[k]);
        int nx = lx + 12 + gfx_text(s, lx + 12, ly, label, strlen(label), &name) + 4;
        amount(f->kinds[k] / 1024 + (f->kinds[k] % 1024 != 0), number, sizeof number);
        gfx_text(s, nx, ly, number, strlen(number), &value);
    }
}

static void draw_deleting(const files_t *f, gfx_surface_t *s)
{
    gfx_style_t style = {os_font(OS_FONT_15), GFX_LEFT, 0, ink(ink_text)};
    char line[32];
    gfx_clear(s, ink(ground).value);
    heading(s, say(TEXT_DELETING), "");
    middle(s, 12, 57, f->select, GFX_W - 24, &style);
    /* Long counts can exceed the width of the line and the signed plural argument. */
    if (f->deleted < 10000000) {
        text_deleted(os_language(), line, sizeof line, (int)f->deleted);
    } else {
        char removed[11];
        snprintf(removed, sizeof removed, "%u", (unsigned)f->deleted);
        text_deleted_large(os_language(), line, sizeof line, removed);
    }
    text(s, 12, 79, line, OS_FONT_14, GFX_LEFT, dim);
    text(s, 12, 128, say(TEXT_STOP), OS_FONT_12_BOLD, GFX_LEFT, dim);
}

/* Work that goes on between keys, a little in each frame. Returns when it wants the next one. */
static int64_t step(files_t *f, int64_t now)
{
    switch (f->screen) {
    case CARD:
        card_step(f);
        return f->walk_done ? OS_NEVER : now;
    case DELETING:
        delete_step(f, now);
        return now;
    case BROWSE:
    case MENU:
        break;
    default:
        return OS_NEVER;
    }
    if (f->listed && f->error && !f->count && now >= f->retry_at)
        relist(f, f->select);
    if (!f->listed) {
        list_step(f);
        f->retry_at = now + RETRY;
        if (f->listed && f->view_again && selected(f) && !strcmp(selected(f)->name, f->select))
            open_file(f, selected(f), f->view_top);
        if (f->listed)
            f->view_again = false;
        return now;
    }
    if (counting_needed(f)) {
        count_step(f);
        return now;
    }
    return f->error && !f->count && f->screen == BROWSE ? f->retry_at : OS_NEVER;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    files_t *f = app;
    if (*f->notice && now >= f->notice_until) {
        *f->notice = 0;
        f->full = true;
    }
    int64_t next = step(f, now);
    if (*f->notice && f->notice_until < next)
        next = f->notice_until;
    switch (f->screen) {
    case BROWSE:
    case MENU:
        draw_browse(f, s);
        break;
    case FIELD:
        draw_field(f, s);
        break;
    case ASK:
        draw_ask(f, s);
        break;
    case INFO:
        draw_info(f, s);
        break;
    case VIEW:
        draw_view(f, s);
        break;
    case CARD:
        draw_card(f, s);
        break;
    default:
        draw_deleting(f, s);
    }
    f->full = false;
    return next;
}

const os_app_t app_files = {SUMIOS_API, sizeof(files_t), open, close, key, draw};
