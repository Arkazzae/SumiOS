/* Files on the microSD card: browse folders, read and write text files, rename, move and delete,
 * and see what fills the card.
 *
 * A folder is read a few entries per frame into a pool, sorted as it comes in. Walking the whole
 * card, to count it or to delete a folder, keeps only the path and how far each folder is read,
 * and opens one folder at a time.
 *
 * A text file of up to 32 KB opens in an editor. Its text lies in one gap buffer, in the memory of
 * the list, which is read again afterwards. Rows are wrapped from the first row on the screen
 * down, so a key never wraps the whole text. Longer files, and files that are not UTF-8 text, open
 * in a viewer that changes nothing.
 *
 * A picture is decoded from the card straight to the screen, a little in each frame, see show.c. Its
 * memory is that of the list too. The pictures before and after it are looked up in the folder
 * meanwhile. */
#include <stdio.h>
#include <string.h>

#include "../common/russian.h"
#include "scene.h"
#include "show.h"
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
    SILENT = 400000,      /* A folder read in less than this is not announced. */
    TYPE_PAUSE = 1000000, /* Letters typed closer together than this make one word to jump to. */
    PLACE_VERSION = 2,

    TEXT_MAX = 32 * 1024, /* The longest file that can be edited, in bytes. */
    CHUNK = 4096,         /* Bytes read or written per frame. */
    UNDO = 2048,          /* What Ctrl Z can take back, records included. */
    UNDO_JOIN = 512,      /* Erased in a row, more starts another step. */
    QUERY = 48,           /* Bytes to search for. */
    ROW_BYTES = 200,
    SLOTS = 8, /* Rows on the screen, the last one cut off. */
    ROWS_TOP = 23,
    TAB = 32,         /* Pixels between tab stops. */
    MARKS = 8,        /* Files whose cursor is remembered. */
    PANEL = 77,       /* Top of a question or a failure in the editor, */
    FIND = 105,       /* and of the search. */
    SAVED = 1200000,  /* How long the heading says so. */
    STEADY = 1000000, /* The cursor blinks only when no key came for this long, */
    BLINK = 530000,   /* in this rhythm, */
    BLINK_FOR = 10000000, /* and then it stays. */
};

/* SHOW is a picture. The last four are the editor's: reading the file, writing, the question about
 * changes that are not saved, and why a save failed. */
enum { BROWSE, MENU, FIELD, ASK, INFO, VIEW, CARD, DELETING, SHOW, LOAD, EDIT, UNSAVED, PROBLEM };
enum { NO_NOTE, NOTE_SAVED, NOTE_LONG };
enum { MONO, PROSE, PROSE_BOLD, EDIT_FONTS };
enum { FOLDER, TEXT, PDF, SOUND, PICTURE, OTHER };
enum { RENAME, MOVE, DELETE, NEW_FOLDER, PUT_HERE, STOP_MOVING, REPLACE, OPEN_WITH };
enum { MUSIC, PHOTOS, RECORDINGS, REST };

static const uint32_t ground = 0xF7F7F7, ink_text = 0x111114, dim = 0x6B6B73, blue = 0x0B5FE0,
                      pale = 0xDCE8FF, white = 0xFFFFFF, track = 0xE2E2E7, red = 0xC62828;
static const uint32_t paper = 0xF6F6F7, black = 0x000000, quiet = 0x6B7080, unsaved = 0xC2410C,
                      alarm = 0xB3261E, code_ink = 0x14305F, comment = 0xA05A00, line_on = 0xE2EBFC,
                      gutter_on = 0xD3E0FA, gutter_off = 0xEBECEF, number_off = 0x8B8F99,
                      match_on = 0xFFB700, match_off = 0xFFE59A;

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
    uint16_t start, end; /* The row shows start .. end, the end of the line is not in it. */
    uint16_t line;       /* Where the line that the row belongs to starts. */
    uint16_t number;     /* Of that line, from 0. */
} row_t;

/* A step that Ctrl Z takes back. The bytes it erased lie in front of it. */
typedef struct {
    uint16_t at, erased, typed;
    uint8_t forward; /* Erased with Delete, so the cursor goes back in front of the bytes. */
} undo_t;

typedef struct {
    char text[TEXT_MAX];
    uint16_t gap, after; /* The gap is text[gap .. after]. The cursor is at the gap. */
    uint16_t head;       /* Where the text begins, behind a byte order mark. */
    uint16_t top, top_line, top_number; /* The first row, its line, and the number of the line. */
    int16_t want_x; /* Up and down keep this column, -1 when it follows the cursor. */
    uint16_t done;  /* Bytes read or written so far. */
    uint8_t rest, low, high; /* UTF-8 while reading: bytes to come, and the range of the next. */
    bool code, windows;      /* Not prose. The first line ends in \r\n. */
    bool saving, leaving, discard, finding;
    uint8_t note;
    os_error_t problem;
    int64_t key_at, note_until;

    /* The text is as saved when `depth`, the number of steps so far, is `saved_at`. */
    uint32_t depth, saved_at;
    uint16_t undo_used;
    bool join; /* The next key may belong to the last step. */
    uint8_t undo[UNDO];

    char query[QUERY + 1];
    uint8_t query_size;
    uint16_t matches, match; /* The cursor is at this one, from 1. */

    uint32_t shown[SLOTS], shown_head, shown_find;
} editor_t;

typedef struct {
    uint32_t file; /* A hash of the path, 0 for none. */
    uint32_t at;
} mark_t;

typedef struct {
    uint8_t screen;
    char path[OS_PATH_MAX + 1]; /* The folder on the screen, "/" for the card. */
    bool listed, carrying, full;
    bool slow; /* The folder takes long to read, and the heading says so. */
    int64_t read_from;
    bool view_again; /* The file that was open when the app closed opens once the folder is read. */
    os_error_t error; /* Why the folder could not be read. */

    /* The list, the text and a picture are never needed together. */
    union {
        struct {
            uint16_t order[ENTRIES_MAX]; /* Offsets in the pool, in the order shown. */
            uint8_t pool[POOL];
            /* For screens that go back to the list. */
            walk_t walk;
            char window[WINDOW];
            char field[OS_NAME_MAX + 1];
        };
        editor_t edit;
        struct {
            show_t show;
            char previous[OS_NAME_MAX + 1], next[OS_NAME_MAX + 1]; /* Empty when there is none. */
        };
    };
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

    uint8_t menu[5], menu_size, menu_selected, action;
    os_opener_t opener; /* Chosen once when opening a menu or a file. */
    bool offer_store;
    bool yes; /* The second answer is chosen in the question. */
    uint16_t field_cursor;
    const char *field_problem;
    char carry[OS_PATH_MAX + 1];
    char notice[72];
    int64_t notice_until, retry_at;

    os_file_t *file;
    uint32_t view_top, file_size, file_changed;
    uint16_t window_size;
    bool neighbours; /* The pictures before and after this one are known. */
    int8_t turning;  /* The one to open as soon as they are. */
    bool again;      /* The picture was opened a second time by itself, because the card was out. */
    uint8_t info_kind;
    bool info_shown;         /* INFO was opened from the picture. */
    uint32_t info_w, info_h; /* Of the picture, 0 when not known. */

    bool walk_done;
    uint32_t deleted;
    uint64_t kinds[4];
    uint32_t free_kb, total_kb;

    uint32_t shown[ROWS]; /* What each row showed. */

    bool stale;            /* The key that is down belongs to the last screen: no repeats. */
    mark_t marks[MARKS];   /* The newest first. */
    uint8_t ascii[EDIT_FONTS][95]; /* Widths of the printable ASCII characters. */
} files_t;

_Static_assert(sizeof(files_t) <= OS_MEMORY_MAX, "the picture gets what an app can have at most");

typedef struct {
    uint8_t version, screen;
    uint32_t view_top;
    char path[OS_PATH_MAX + 1];
    char name[OS_NAME_MAX + 1];
    mark_t marks[MARKS];
} place_t;

_Static_assert(sizeof(place_t) <= 1024, "a saved value has at most 1024 bytes");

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
    if (one_of(e, "txt tsv md m3u m3u8 csv json log ini cfg conf xml html htm yml yaml toml c h py "
                  "js sh"))
        return TEXT;
    if (one_of(e, "pdf"))
        return PDF;
    if (one_of(e, "mp3 wav flac ogg m4a aac"))
        return SOUND;
    if (one_of(e, "jpg jpeg png gif bmp webp heic"))
        return PICTURE;
    return OTHER;
}

/* Letters of Latin-1 and Latin Extended-A without their accents, from U+00C0. In Cyrillic only ё
 * sorts with another letter, which is е. */
static const char base_letters[] =
    "aaaaaaaceeeeiiiidnooooo ouuuuytsaaaaaaaceeeeiiiidnooooo ouuuuyty"
    "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllll"
    "lllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";

static uint32_t fold(uint32_t c)
{
    if (c >= 'A' && c <= 'Z')
        return c | 32;
    if (c == 0x401 || c == 0x451) /* ё */
        return 0x435;
    if (c >= 0x400 && c < 0x430)
        return c + (c < 0x410 ? 80 : 32);
    if (c >= 0xC0 && c < 0x180 && base_letters[c - 0xC0] != ' ')
        return (uint32_t)base_letters[c - 0xC0];
    return c;
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

/* Names as a person sorts them: without case and accents, and file2 before file10. Cyrillic comes
 * after Latin. */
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
    if (select != f->select) /* A retry already has the name to find. */
        snprintf(f->select, sizeof f->select, "%s", select);
    f->count = f->used = 0;
    f->hidden = 0;
    f->selected = f->first = 0;
    f->listed = f->slow = false;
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

/* The first name that starts with `start`, or -1. */
static int name_with(const files_t *f, const char *start)
{
    for (int i = 0; i < f->count; i++) {
        const char *p = entry(f, i)->name, *q = start, *q_end = q + strlen(q);
        const char *p_end = p + strlen(p);
        bool same = true;
        while (same && q < q_end)
            same = p < p_end && fold(gfx_utf8(&p, p_end)) == fold(gfx_utf8(&q, q_end));
        if (same)
            return i;
    }
    return -1;
}

/* The letters ж, б and ю are on arrows. Right after others they are letters when a name goes on
 * with them. */
static bool goes_on(const files_t *f, const os_key_t *key, int64_t now)
{
    char typed[3], start[sizeof f->typed];
    size_t size = os_key_text(key, typed);
    if (key->code < 0x400 || !size || !f->typed_length || now - f->typed_at > TYPE_PAUSE ||
        !f->listed || f->typed_length + size >= sizeof start)
        return false;
    memcpy(start, f->typed, f->typed_length);
    memcpy(start + f->typed_length, typed, size);
    start[f->typed_length + size] = 0;
    return name_with(f, start) >= 0;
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
    int i = name_with(f, f->typed);
    if (i >= 0) {
        f->selected = (int16_t)i;
        show_selected(f);
    }
}

/* --- Walking the card --- */

/* The last one was stopped. A text or a picture may have been in its memory since. */
static void walk_start(walk_t *w, const char *path)
{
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

static const char *reason(os_error_t e)
{
    return e == OS_NO_CARD ? say(TEXT_CARD_OUT)
           : e == OS_FULL  ? say(TEXT_CARD_FULL)
                           : say(TEXT_FAILED);
}

static const char *failure(void)
{
    return reason(os_error());
}

static const entry_t *selected(const files_t *f)
{
    return f->listed && f->count ? entry(f, f->selected) : NULL;
}

/* Text and pictures have a built-in viewer. For everything else Enter already
 * offers the first app, so the menu offers the second one. */
static bool viewer(const entry_t *e)
{
    return e->kind == TEXT || e->kind == PICTURE;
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
    else if (selected(f)) {
        const entry_t *e = selected(f);
        if (e->kind != FOLDER && os_opener(extension(e->name), viewer(e) ? 0 : 1, &f->opener))
            f->menu[f->menu_size++] = OPEN_WITH;
        memcpy(f->menu + f->menu_size, usual, sizeof usual);
        f->menu_size += sizeof usual;
    } else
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

static bool same_letters(const char *a, const char *b);

static void put_down(files_t *f, int64_t now)
{
    const char *name = last_part(f->carry);
    char to[OS_PATH_MAX + 1];
    os_entry_t there, moving;
    size_t n = strlen(f->carry);
    back(f);
    if (!join(to, f->path, name))
        return notice(f, say(TEXT_PATH_LONG), now);
    if (same_letters(to, f->carry)) {
        f->carrying = false;
        return;
    }
    if (!strncmp(to, f->carry, n) && to[n] == '/')
        return notice(f, say(TEXT_RECURSIVE), now);
    if (os_look(to, &there)) {
        if (there.folder || !os_look(f->carry, &moving) || moving.folder)
            return notice(f, say(TEXT_EXISTS), now);
        f->file_size = there.size;
        f->file_changed = there.changed;
        return ask(f, REPLACE);
    }
    if (os_error() != OS_NOT_FOUND)
        return notice(f, failure(), now);
    if (!os_rename(f->carry, to))
        return notice(f, failure(), now);
    f->carrying = false;
    relist(f, name);
}

static void hand_over(files_t *f, const char *name, int64_t now)
{
    char path[OS_PATH_MAX + 1];
    back(f);
    if (!join(path, f->path, name))
        return notice(f, say(TEXT_PATH_LONG), now);
    if (f->opener.state != OS_OPENER_READY && !f->offer_store) {
        snprintf(f->select, sizeof f->select, "%s", name);
        f->info_shown = false;
        f->offer_store = true;
        f->screen = INFO;
        return;
    }
    f->offer_store = false;
    if (!os_open_with(path, f->opener.id)) {
        /* The card may have left since listing. Let the usual empty-folder
         * screen wait for it and find this name again when it comes back. */
        os_entry_t found;
        if (!os_look(path, &found) && os_error() == OS_NO_CARD)
            return relist(f, name);
        notice(f, say(TEXT_FAILED), now);
    }
}

static void choose(files_t *f, int action, int64_t now)
{
    const entry_t *e = selected(f);
    back(f);
    if (action == OPEN_WITH && e)
        hand_over(f, e->name, now);
    else if (action == RENAME && e)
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

/* A small letter for a capital one, in ASCII and Cyrillic. */
static uint32_t small(uint32_t c)
{
    if (c >= 0x400 && c < 0x430)
        return c + (c < 0x410 ? 80 : 32);
    return c < 128 ? (uint32_t)lower((char)c) : c;
}

/* The card does not tell names apart by case, so "Notes" can become "notes". */
static bool same_letters(const char *a, const char *b)
{
    const char *a_end = a + strlen(a), *b_end = b + strlen(b);
    while (a < a_end && b < b_end) {
        uint32_t x = gfx_utf8(&a, a_end), y = gfx_utf8(&b, b_end);
        if (small(x) != small(y))
            return false;
    }
    return a == a_end && b == b_end;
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
}

static void field_key(files_t *f, int code, const char *typed, size_t size)
{
    char *t = f->field;
    size_t n = strlen(t);
    uint16_t c = f->field_cursor;
    if (code == OS_KEY_ESC) {
        f->screen = BROWSE;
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

/* A busy or read-only source can still refuse the move. Keep the old file under a
 * free name in its own folder until the new one has actually taken its place. */
static void replace_file(files_t *f, int64_t now)
{
    char to[OS_PATH_MAX + 1], backup[OS_PATH_MAX + 1];
    os_entry_t item;
    if (!join(to, f->path, last_part(f->carry)))
        return notice(f, say(TEXT_PATH_LONG), now);
    if (!os_look(f->carry, &item) || item.folder || !os_look(to, &item) || item.folder ||
        item.size != f->file_size || item.changed != f->file_changed)
        return notice(f, failure(), now);
    for (unsigned i = 0; i < 10; i++) {
        char name[] = "SUMI0.BAK";
        name[4] += i;
        if (!join(backup, f->path, name))
            return notice(f, say(TEXT_PATH_LONG), now);
        if (os_look(backup, &item))
            continue;
        if (os_error() != OS_NOT_FOUND || !os_rename(to, backup))
            return notice(f, failure(), now);
        if (!os_rename(f->carry, to)) {
            const char *why = failure();
            /* A card failure may interrupt the rollback too. Leave the backup intact. */
            os_rename(backup, to);
            relist(f, last_part(to));
            return notice(f, why, now);
        }
        f->carrying = false;
        if (!os_remove(backup))
            notice(f, failure(), now);
        return relist(f, last_part(to));
    }
    notice(f, say(TEXT_EXISTS), now);
}

static void answer(files_t *f, int64_t now)
{
    char path[OS_PATH_MAX + 1];
    const entry_t *e = selected(f);
    back(f);
    if (f->action == REPLACE)
        return replace_file(f, now);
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

/* --- The text in the editor --- */

static uint16_t length(const editor_t *e)
{
    return (uint16_t)(TEXT_MAX - (e->after - e->gap));
}

static char at(const editor_t *e, uint16_t i)
{
    return e->text[i < e->gap ? i : i + e->after - e->gap];
}

static void move_gap(editor_t *e, uint16_t to)
{
    if (to < e->gap) {
        uint16_t n = e->gap - to;
        memmove(e->text + e->after - n, e->text + to, n);
        e->after -= n;
    } else {
        uint16_t n = to - e->gap;
        memmove(e->text + e->gap, e->text + e->after, n);
        e->after += n;
    }
    e->gap = to;
}

/* How many bytes end a line at `p`: 1 for \n, 2 for \r\n, 0 when the line goes on. */
static uint16_t newline_at(const editor_t *e, uint16_t p)
{
    uint16_t end = length(e);
    if (p < end && at(e, p) == '\n')
        return 1;
    return p + 1 < end && at(e, p) == '\r' && at(e, p + 1) == '\n' ? 2 : 0;
}

/* The character at `p` and where the next one starts. */
static uint32_t character(const editor_t *e, uint16_t p, uint16_t *next)
{
    char c[4];
    uint16_t n = 0, end = length(e);
    unsigned first = (uint8_t)at(e, p);
    *next = p + 1;
    if (first < 0x80)
        return first;
    for (; n < 4 && p + n < end; n++)
        c[n] = at(e, p + n);
    const char *q = c;
    uint32_t code = gfx_utf8(&q, c + n);
    *next = (uint16_t)(p + (q - c));
    return code;
}

static uint16_t place_after(const editor_t *e, uint16_t p)
{
    uint16_t next = p, line_end_size;
    if (p == length(e))
        return p;
    if ((line_end_size = newline_at(e, p)))
        return p + line_end_size;
    character(e, p, &next);
    return next;
}

/* The nearest place for the cursor at `p` or before it: not inside a character or \r\n. */
static uint16_t place_at(const editor_t *e, uint32_t p)
{
    uint16_t end = length(e), q = (uint16_t)(p < end ? p : end);
    if (q <= e->head)
        return e->head;
    while (q > e->head && q < end && (at(e, q) & 0xC0) == 0x80)
        q--;
    return q > e->head && newline_at(e, q - 1) == 2 ? q - 1 : q;
}

static uint16_t place_before(const editor_t *e, uint16_t p)
{
    return p > e->head ? place_at(e, p - 1u) : p;
}

static uint16_t line_start(const editor_t *e, uint16_t p)
{
    while (p > e->head && at(e, p - 1) != '\n')
        p--;
    return p;
}

static bool unsaved_text(const editor_t *e)
{
    return e->depth != e->saved_at;
}

/* --- Its rows --- */

static const gfx_font_t *edit_font(int font)
{
    static const os_font_t fonts[] = {OS_FONT_MONO_13, OS_FONT_14, OS_FONT_14_BOLD};
    return os_font(fonts[font]);
}

static void measure(files_t *f)
{
    for (int font = 0; font < EDIT_FONTS; font++) {
        for (int c = 32; c < 127; c++) {
            char one = (char)c;
            f->ascii[font][c - 32] = (uint8_t)gfx_text_width(edit_font(font), &one, 1, 0);
        }
    }
}

static int line_font(const editor_t *e, uint16_t line)
{
    return e->code ? MONO : line < length(e) && at(e, line) == '#' ? PROSE_BOLD : PROSE;
}

/* Width of the character at `p`, which stands `x` pixels from the start of its row. */
static int advance(const files_t *f, int font, uint16_t p, int x, uint16_t *next)
{
    const editor_t *e = &f->edit;
    unsigned b = (uint8_t)at(e, p);
    char c[4];
    if (b >= 32 && b < 127) {
        *next = p + 1;
        return f->ascii[font][b - 32];
    }
    if (b == '\t') {
        *next = p + 1;
        return TAB - x % TAB;
    }
    character(e, p, next);
    for (uint16_t i = p; i < *next; i++)
        c[i - p] = at(e, i);
    return gfx_text_width(edit_font(font), c, (size_t)(*next - p), 0);
}

/* Pixels from the start of the row to `p`. */
static int x_in_row(const files_t *f, const row_t *r, uint16_t p)
{
    int x = 0, font = line_font(&f->edit, r->line);
    for (uint16_t q = r->start; q < p && q < r->end;)
        x += advance(f, font, q, x, &q);
    return x;
}

/* Where a row that starts at `from` ends. Prose breaks after the last blank that fits, and blanks
 * may run past the edge. Code, and a word longer than the row, break at the character. */
static uint16_t wrap(const files_t *f, uint16_t from, int font)
{
    const editor_t *e = &f->edit;
    uint16_t p = from, end = length(e), blank_end = 0;
    int x = 0, width = font == MONO ? 206 : GFX_W - 24;
    while (p < end && !newline_at(e, p)) {
        uint16_t next;
        int w = advance(f, font, p, x, &next);
        bool blank = font != MONO && (at(e, p) == ' ' || at(e, p) == '\t');
        if (next - from > ROW_BYTES || (!blank && x + w > width))
            return blank_end ? blank_end : p > from ? p : next;
        x += w;
        p = next;
        if (blank)
            blank_end = p;
    }
    return p;
}

static row_t row_at(const files_t *f, uint16_t start, uint16_t line, uint16_t number)
{
    return (row_t){start, wrap(f, start, line_font(&f->edit, line)), line, number};
}

/* False at the end of the text. */
static bool next_row(const files_t *f, const row_t *r, row_t *out)
{
    uint16_t line_end_size = newline_at(&f->edit, r->end), start = r->end + line_end_size;
    if (!line_end_size && r->end == length(&f->edit))
        return false;
    *out = row_at(f, start, line_end_size ? start : r->line, r->number + (line_end_size > 0));
    return true;
}

static bool holds(const editor_t *e, const row_t *r, uint16_t p)
{
    uint16_t line_end_size = newline_at(e, r->end);
    return p >= r->start && (p < r->end + line_end_size || (p == r->end && p == length(e)));
}

/* Rows that fit whole. */
static int rows_whole(const editor_t *e)
{
    return e->code ? (e->finding ? 5 : 7) : e->finding ? 4 : 6;
}

/* The rows on the screen from the top down, and one more. */
static int layout(const files_t *f, row_t rows[SLOTS])
{
    const editor_t *e = &f->edit;
    int count = 1, most = rows_whole(e) + 1;
    rows[0] = row_at(f, e->top, e->top_line, e->top_number);
    while (count < most && next_row(f, &rows[count - 1], &rows[count]))
        count++;
    return count;
}

static int find_row(const editor_t *e, const row_t *rows, int count, uint16_t p)
{
    for (int i = 0; i < count; i++)
        if (holds(e, &rows[i], p))
            return i;
    return -1;
}

/* Only the lines between the old top and the new one are counted. */
static void set_top(editor_t *e, uint16_t start, uint16_t line)
{
    for (uint16_t p = start; p < e->top; p++)
        e->top_number -= at(e, p) == '\n';
    for (uint16_t p = e->top; p < start; p++)
        e->top_number += at(e, p) == '\n';
    e->top = start;
    e->top_line = line;
}

/* Scrolls so that the row with `p` is the `nth` on the screen, or higher near the start. */
static void top_above(files_t *f, uint16_t p, int nth)
{
    editor_t *e = &f->edit;
    uint16_t line = line_start(e, p), starts[SLOTS];
    for (bool last = true;; last = false) {
        int n = 0;
        row_t r = row_at(f, line, line, 0);
        for (;;) {
            starts[n++ % SLOTS] = r.start;
            if (last ? holds(e, &r, p) : newline_at(e, r.end) > 0)
                break;
            if (!next_row(f, &r, &r))
                break;
        }
        if (n >= nth)
            return set_top(e, starts[(n - nth) % SLOTS], line);
        if (line == e->head)
            return set_top(e, line, line);
        nth -= n;
        line = line_start(e, line - 1);
    }
}

/* Scrolls as little as shows the cursor, and leaves no empty rows below a text that fills them. */
static void settle(files_t *f)
{
    editor_t *e = &f->edit;
    row_t rows[SLOTS];
    int whole = rows_whole(e);
    if (e->gap < e->top)
        top_above(f, e->gap, 1);
    int count = layout(f, rows), k = find_row(e, rows, count, e->gap);
    if (k < 0)
        top_above(f, e->gap, whole);
    else if (k == whole)
        set_top(e, rows[1].start, rows[1].line);
    if (e->top > e->head && (k < 0 || k == whole || count < whole)) {
        count = layout(f, rows);
        if (count < whole)
            top_above(f, length(e), whole);
    }
}

/* The place in a row nearest to column `x`. */
static uint16_t column(const files_t *f, const row_t *r, int x)
{
    const editor_t *e = &f->edit;
    uint16_t p = r->start, stop = r->end;
    int font = line_font(e, r->line);
    if (stop > p && stop < length(e) && !newline_at(e, stop))
        stop = place_before(e, stop); /* The end itself is in the next row. */
    for (int at_x = 0; p < stop;) {
        uint16_t next;
        int w = advance(f, font, p, at_x, &next);
        if (at_x + w / 2 >= x)
            break;
        at_x += w;
        p = next;
    }
    return p;
}

static void up_down(files_t *f, int way)
{
    editor_t *e = &f->edit;
    row_t rows[SLOTS], target;
    int count = layout(f, rows), k = find_row(e, rows, count, e->gap);
    if (way < 0 && !k) {
        top_above(f, e->gap, 2);
        count = layout(f, rows);
        k = find_row(e, rows, count, e->gap);
    }
    if (k < 0 || (way < 0 && !k))
        return;
    if (e->want_x < 0)
        e->want_x = (int16_t)x_in_row(f, &rows[k], e->gap);
    if (way < 0)
        target = rows[k - 1];
    else if (!next_row(f, &rows[k], &target))
        return;
    move_gap(e, column(f, &target, e->want_x));
}

/* --- Changing it --- */

/* Makes room for `need` bytes. The oldest steps are forgotten. */
static void undo_room(editor_t *e, size_t need)
{
    size_t kept = 0, from = e->undo_used;
    undo_t step;
    if (e->undo_used + need <= UNDO)
        return;
    while (from) {
        memcpy(&step, e->undo + from - sizeof step, sizeof step);
        size_t size = sizeof step + step.erased;
        if (kept + size + need > UNDO * 3 / 4)
            break;
        kept += size;
        from -= size;
    }
    memmove(e->undo, e->undo + from, kept);
    e->undo_used = (uint16_t)kept;
}

/* Notes what is about to change at the gap. Keys in a row make one step, which ends with a line. */
static void remember(editor_t *e, uint16_t erased, uint16_t typed, bool forward)
{
    const char *old = e->text + e->after;
    undo_t step = {0};
    size_t front = 0;
    bool joins = false;
    if (e->join && e->undo_used) {
        undo_room(e, erased);
        memcpy(&step, e->undo + e->undo_used - sizeof step, sizeof step);
        if (typed)
            joins = !erased && !step.erased && e->gap == step.at + step.typed;
        else if (!step.typed && step.erased + erased <= UNDO_JOIN && step.forward == forward)
            joins = e->gap + (forward ? 0 : erased) == step.at;
    }
    if (!joins) {
        undo_room(e, erased + sizeof step);
        step = (undo_t){e->gap, 0, 0, forward};
        if (e->saved_at > e->depth)
            e->saved_at = UINT32_MAX; /* No step leads there any more. */
        e->depth++;
        e->undo_used += (uint16_t)sizeof step;
    }
    /* What Backspace erases stood in front of the bytes before, what Delete erases behind them. */
    uint8_t *bytes_at = e->undo + e->undo_used - sizeof step - step.erased;
    front = forward ? step.erased : 0;
    memmove(bytes_at + front + erased, bytes_at + front, step.erased - front);
    memcpy(bytes_at + front, old, erased);
    step.at = e->gap < step.at ? e->gap : step.at;
    step.erased += erased;
    step.typed += typed;
    e->undo_used += erased;
    memcpy(e->undo + e->undo_used - sizeof step, &step, sizeof step);
    e->join = true;
}

/* Puts `size` bytes in the place of `erased` ones at `from`, and the cursor behind them. */
static void swap(files_t *f, uint16_t from, uint16_t erased, const char *in, uint16_t size)
{
    editor_t *e = &f->edit;
    if (from < e->top)
        top_above(f, from, 1);
    move_gap(e, from);
    e->after += erased;
    memcpy(e->text + e->gap, in, size);
    e->gap += size;
    /* A change in the first row can move a word into the row above it. */
    if (e->top != e->top_line) {
        row_t r = row_at(f, e->top_line, e->top_line, 0), next;
        while (next_row(f, &r, &next) && next.start <= e->top)
            r = next;
        set_top(e, r.start, e->top_line);
    }
}

static void changed(files_t *f)
{
    editor_t *e = &f->edit;
    move_gap(e, place_at(e, e->gap));
    e->note = NO_NOTE;
}

static void insert(files_t *f, const char *in, uint16_t size, int64_t now)
{
    editor_t *e = &f->edit;
    if (length(e) + size > TEXT_MAX) {
        e->note = NOTE_LONG;
        e->note_until = now + NOTICE;
        return;
    }
    remember(e, 0, size, false);
    swap(f, e->gap, 0, in, size);
    changed(f);
}

static void erase(files_t *f, uint16_t from, uint16_t to, bool forward)
{
    if (from == to)
        return;
    move_gap(&f->edit, to); /* The rows above the top are counted before anything is gone. */
    if (from < f->edit.top)
        top_above(f, from, 1);
    move_gap(&f->edit, from);
    remember(&f->edit, to - from, 0, forward);
    swap(f, from, to - from, "", 0);
    changed(f);
}

static void take_back(files_t *f)
{
    editor_t *e = &f->edit;
    undo_t step;
    if (!e->undo_used)
        return;
    memcpy(&step, e->undo + e->undo_used - sizeof step, sizeof step);
    e->undo_used -= (uint16_t)(sizeof step + step.erased);
    swap(f, step.at, step.typed, (const char *)e->undo + e->undo_used, step.erased);
    if (step.forward)
        move_gap(e, step.at);
    e->depth--;
    e->join = false;
    changed(f);
}

/* --- Searching --- */

/* Goes over the text once, without regard to case and accents. Matches may overlap. */
typedef struct {
    uint32_t want[QUERY];
    uint8_t back[QUERY]; /* How much of the query still fits after a character that does not. */
    uint8_t size, fits;
    uint16_t starts[QUERY]; /* Of the last characters. */
    uint16_t at, end;
    uint32_t seen;
} finder_t;

static finder_t finder(const editor_t *e, uint16_t from, uint16_t end)
{
    finder_t s = {.at = from, .end = end};
    const char *p = e->query, *q_end = p + e->query_size;
    while (p < q_end)
        s.want[s.size++] = fold(gfx_utf8(&p, q_end));
    for (uint8_t i = 1, k = 0; i < s.size; i++) {
        while (k && s.want[i] != s.want[k])
            k = s.back[k - 1];
        k += s.want[i] == s.want[k];
        s.back[i] = k;
    }
    return s;
}

static bool find_next(const editor_t *e, finder_t *s, uint16_t *from, uint16_t *to)
{
    while (s->size && s->at < s->end) {
        uint16_t next;
        uint32_t c = fold(character(e, s->at, &next));
        s->starts[s->seen++ % QUERY] = s->at;
        s->at = next;
        while (s->fits && s->want[s->fits] != c)
            s->fits = s->back[s->fits - 1];
        s->fits += s->want[s->fits] == c;
        if (s->fits == s->size) {
            s->fits = s->back[s->size - 1];
            *from = s->starts[(s->seen - s->size) % QUERY];
            *to = next;
            return true;
        }
    }
    return false;
}

/* Counts the matches and moves the cursor to the first one, or with `way` to the next or the one
 * before, around the ends. */
static void search(files_t *f, int way)
{
    editor_t *e = &f->edit;
    finder_t s = finder(e, e->head, length(e));
    uint16_t from, to, first = 0, last = 0, before_it = 0, after_it = 0, n_before = 0, n_after = 0;
    e->matches = e->match = 0;
    while (find_next(e, &s, &from, &to)) {
        e->matches++;
        if (e->matches == 1)
            first = from;
        last = from;
        if (from < e->gap) {
            before_it = from;
            n_before = e->matches;
        } else if (from > e->gap && !n_after) {
            after_it = from;
            n_after = e->matches;
        }
    }
    if (!e->matches)
        return;
    if (way > 0 && n_after) {
        first = after_it;
        e->match = n_after;
    } else if (way < 0) {
        first = n_before ? before_it : last;
        e->match = n_before ? n_before : e->matches;
    } else {
        e->match = 1;
    }
    move_gap(e, first);
}

/* --- Reading and saving it --- */

static uint32_t path_sign(const files_t *f)
{
    char path[OS_PATH_MAX + 1];
    uint32_t h = 2166136261u;
    if (!join(path, f->path, f->select))
        return 1;
    for (const char *p = path; *p; p++)
        h = (h ^ (uint8_t)*p) * 16777619u;
    return h ? h : 1;
}

static void keep_mark(files_t *f)
{
    uint32_t file = path_sign(f);
    int i = 0;
    while (i < MARKS - 1 && f->marks[i].file && f->marks[i].file != file)
        i++;
    memmove(f->marks + 1, f->marks, (size_t)i * sizeof *f->marks);
    f->marks[0] = (mark_t){file, f->edit.gap};
}

/* The next screen of the editor. A key that is still down does nothing there. */
static void go(files_t *f, int screen)
{
    f->screen = (uint8_t)screen;
    f->full = f->stale = true;
}

/* Back from the text to the folder, which is read again. */
static void show_folder(files_t *f)
{
    char name[OS_NAME_MAX + 1];
    if (f->file)
        os_close(f->file);
    f->file = NULL;
    strcpy(name, f->select);
    go(f, BROWSE);
    relist(f, name);
}

static void leave(files_t *f)
{
    keep_mark(f);
    show_folder(f);
}

/* The next bytes of the file as they are read. False when this cannot be text in UTF-8. */
static bool text_so_far(editor_t *e, const char *p, size_t size)
{
    for (; size; size--, p++) {
        uint8_t b = (uint8_t)*p;
        if (e->rest) {
            if (b < e->low || b > e->high)
                return false;
            e->low = 0x80;
            e->high = 0xBF;
            e->rest--;
        } else if (b >= 0x80) {
            if (b < 0xC2 || b > 0xF4)
                return false;
            e->rest = b < 0xE0 ? 1 : b < 0xF0 ? 2 : 3;
            /* No longer forms than needed, no surrogates, nothing above U+10FFFF. */
            e->low = b == 0xE0 ? 0xA0 : b == 0xF0 ? 0x90 : 0x80;
            e->high = b == 0xED ? 0x9F : b == 0xF4 ? 0x8F : 0xBF;
        } else if (!b) {
            return false;
        }
    }
    return true;
}

static void open_text(files_t *f)
{
    editor_t *e = &f->edit;
    stop_counting(f);
    if (f->folder)
        os_folder_close(f->folder);
    f->folder = NULL;
    f->listed = false;
    f->count = f->used = 0;
    memset(e, 0, sizeof *e);
    e->after = TEXT_MAX;
    e->want_x = -1;
    e->code = !one_of(extension(f->select), "txt md");
    go(f, LOAD);
}

static void load_step(files_t *f, int64_t now)
{
    editor_t *e = &f->edit;
    char more;
    uint16_t room = TEXT_MAX - e->done, want = room < CHUNK ? room : CHUNK;
    size_t got = os_read(f->file, e->text + e->done, want);
    bool is_text = text_so_far(e, e->text + e->done, got);
    e->done += (uint16_t)got;
    if (is_text && got == want && e->done < TEXT_MAX)
        return;
    /* Half a file must never be saved over the whole one. */
    if (got < want && (os_error() != OS_OK || e->done != f->file_size)) {
        char line[sizeof f->notice];
        snprintf(line, sizeof line, "%s", failure());
        show_folder(f);
        return notice(f, line, now);
    }
    if (!is_text || e->rest || (e->done == TEXT_MAX && os_read(f->file, &more, 1))) {
        go(f, VIEW);
        return load_window(f, f->view_top);
    }
    os_close(f->file);
    f->file = NULL;
    e->gap = e->done;
    e->head = e->done >= 3 && !memcmp(e->text, "\xEF\xBB\xBF", 3) ? 3 : 0;
    const char *first = memchr(e->text, '\n', e->done);
    e->windows = first && first > e->text && first[-1] == '\r';
    e->top = e->top_line = e->head;
    uint32_t sign = path_sign(f), cursor = 0;
    for (int i = 0; i < MARKS; i++)
        if (f->marks[i].file == sign)
            cursor = f->marks[i].at;
    move_gap(e, place_at(e, cursor));
    e->key_at = now;
    go(f, EDIT);
    settle(f);
}

/* Ends a save that failed. What was written so far is no whole text, and closing the file must not
 * put it on the card: after a failed os_write the system drops it and keeps the old file. */
static void stop_saving(files_t *f)
{
    editor_t *e = &f->edit;
    e->problem = os_error() == OS_OK ? OS_FAILED : os_error();
    if (f->file)
        os_close(f->file);
    f->file = NULL;
    e->saving = e->leaving = false;
    go(f, PROBLEM);
}

static bool write_part(files_t *f, uint16_t from, uint16_t to)
{
    const editor_t *e = &f->edit;
    uint16_t split = e->gap, shift = e->after - e->gap;
    if (from < split && !os_write(f->file, e->text + from, (to < split ? to : split) - from))
        return false;
    from = from > split ? from : split;
    return to <= from || os_write(f->file, e->text + from + shift, to - from);
}

/* Writes the next part. The card keeps the old file until os_close has all of the text. */
static void save_step(files_t *f, int64_t now)
{
    editor_t *e = &f->edit;
    char path[OS_PATH_MAX + 1];
    if (!f->file) {
        e->done = 0;
        if (!join(path, f->path, f->select) || !(f->file = os_open(path, OS_WRITE)))
            return stop_saving(f);
    }
    uint16_t end = length(e), to = end - e->done > CHUNK ? e->done + CHUNK : end;
    if (!write_part(f, e->done, to))
        return stop_saving(f);
    e->done = to;
    if (to < end)
        return;
    bool written = os_close(f->file);
    f->file = NULL;
    if (!written)
        return stop_saving(f);
    e->saving = false;
    e->saved_at = e->depth;
    e->note = NOTE_SAVED;
    e->note_until = now + SAVED;
    if (e->leaving)
        leave(f);
}

static void start_saving(files_t *f)
{
    f->edit.saving = true;
    f->edit.join = false;
}

/* All that is left of a save at once. */
static void save_now(files_t *f, int64_t now)
{
    if (!f->edit.saving)
        start_saving(f);
    f->screen = EDIT;
    while (f->screen == EDIT && f->edit.saving)
        save_step(f, now);
}

/* --- Its keys --- */

/* Keys that change the text or move the cursor. */
static void write_key(files_t *f, int code, const char *typed, size_t size, int64_t now)
{
    editor_t *e = &f->edit;
    uint16_t p = e->gap;
    if (code != OS_KEY_UP && code != OS_KEY_DOWN)
        e->want_x = -1;
    if (code == OS_KEY_UP || code == OS_KEY_DOWN)
        up_down(f, code == OS_KEY_UP ? -1 : 1);
    else if (code == OS_KEY_LEFT)
        move_gap(e, place_before(e, p));
    else if (code == OS_KEY_RIGHT)
        move_gap(e, place_after(e, p));
    else if (code == OS_KEY_BACKSPACE)
        erase(f, place_before(e, p), p, false);
    else if (code == OS_KEY_DELETE)
        erase(f, p, place_after(e, p), true);
    else if (code == OS_KEY_ENTER)
        insert(f, e->windows ? "\r\n" : "\n", e->windows ? 2 : 1, now);
    else if (code == OS_KEY_TAB)
        insert(f, "\t", 1, now);
    else if (size)
        insert(f, typed, (uint16_t)size, now);
    if (code == OS_KEY_ENTER || code >= OS_KEY_UP)
        e->join = false;
    settle(f);
}

static void find_key(files_t *f, int code, const char *typed, size_t size)
{
    editor_t *e = &f->edit;
    if (code == OS_KEY_ESC) {
        e->finding = false;
        f->full = f->stale = true;
    } else if (code == OS_KEY_UP) {
        search(f, -1);
    } else if (code == OS_KEY_DOWN || code == OS_KEY_ENTER) {
        search(f, 1);
    } else if (code == OS_KEY_BACKSPACE && e->query_size) {
        do
            e->query_size--;
        while (e->query_size && (e->query[e->query_size] & 0xC0) == 0x80);
        search(f, 0);
    } else if (code != OS_KEY_BACKSPACE && size && e->query_size + size <= QUERY) {
        memcpy(e->query + e->query_size, typed, size);
        e->query_size += (uint8_t)size;
        search(f, 0);
    }
    e->query[e->query_size] = 0;
    settle(f);
}

static void ask_key(files_t *f, int code)
{
    editor_t *e = &f->edit;
    f->full = true;
    if (code == OS_KEY_LEFT || code == OS_KEY_RIGHT) {
        e->discard = code == OS_KEY_RIGHT;
    } else if (code == OS_KEY_ESC) {
        go(f, EDIT);
    } else if (code == OS_KEY_ENTER && e->discard) {
        leave(f);
    } else if (code == OS_KEY_ENTER) {
        go(f, EDIT);
        start_saving(f);
        e->leaving = true;
    }
}

static void editor_key(files_t *f, const os_key_t *key, const char *typed, size_t size,
                       int64_t now)
{
    editor_t *e = &f->edit;
    int code = key->code, command = key->held & OS_CTRL && code < 128 ? lower((char)code) : 0;
    if (f->screen == PROBLEM)
        return go(f, EDIT);
    if (f->screen == UNSAVED)
        return ask_key(f, code);
    if (f->screen == LOAD && code == OS_KEY_ESC)
        return show_folder(f);
    while (f->screen == LOAD)
        load_step(f, now);
    if (f->screen != EDIT)
        return;
    e->key_at = now;
    if (e->saving) {
        /* What is written must not change on the way, and no key is lost either. */
        bool leaving = e->leaving;
        save_now(f, now);
        if (f->screen == PROBLEM && !leaving && !e->finding && !command && code != OS_KEY_ESC)
            write_key(f, code, typed, size, now);
        if (f->screen != EDIT)
            return;
    }
    if (command == 's' && key->kind == OS_PRESS) {
        start_saving(f);
    } else if (command == 'f' && key->kind == OS_PRESS) {
        e->finding = true;
        e->join = false;
        e->query_size = 0;
        e->matches = e->match = 0;
        *e->query = 0;
        e->want_x = -1;
        f->full = true;
        settle(f);
    } else if (command == 'z' && !e->finding) {
        e->want_x = -1;
        take_back(f);
        settle(f);
    } else if (command) {
        return;
    } else if (e->finding) {
        find_key(f, code, typed, size);
    } else if (code == OS_KEY_ESC && unsaved_text(e)) {
        e->discard = false;
        go(f, UNSAVED);
    } else if (code == OS_KEY_ESC) {
        leave(f);
    } else {
        write_key(f, code, typed, size, now);
    }
}

/* --- Pictures --- */

/* Opens the picture `select` of the folder. The screen keeps what it shows until there is more. */
static void open_picture(files_t *f, int64_t now)
{
    char path[OS_PATH_MAX + 1];
    os_entry_t found = {.size = 0};
    stop_counting(f);
    if (f->folder)
        os_folder_close(f->folder);
    if (f->file)
        os_close(f->file);
    f->folder = NULL;
    f->file = NULL;
    f->listed = f->neighbours = f->info_shown = f->slow = f->again = false;
    f->count = f->used = 0;
    f->turning = 0;
    *f->previous = *f->next = 0;
    bool there = join(path, f->path, f->select) && os_look(path, &found);
    f->file_size = found.size;
    f->file_changed = found.changed;
    if (there)
        f->file = os_open(path, OS_READ);
    if (f->file)
        show_start(&f->show, f->file, found.size, now);
    else
        f->show.opened = false;
    if (!f->file)
        f->show.result = PICTURE_LOST;
    go(f, SHOW);
}

/* Looks through a part of the folder for the pictures next to this one. The files that macOS puts
 * beside each of its own are none. */
static void neighbour_step(files_t *f)
{
    os_entry_t found;
    if (!f->folder && !(f->folder = os_folder_open(f->path))) {
        f->neighbours = true;
        return;
    }
    for (int i = 0; i < READ_STEP; i++) {
        if (!os_folder_next(f->folder, &found)) {
            os_folder_close(f->folder);
            f->folder = NULL;
            f->neighbours = true;
            return;
        }
        if (kind_of(found.name, found.folder) != PICTURE || !strncmp(found.name, "._", 2))
            continue;
        int order = natural(found.name, f->select);
        if (order < 0 && (!*f->previous || natural(found.name, f->previous) > 0))
            strcpy(f->previous, found.name);
        if (order > 0 && (!*f->next || natural(found.name, f->next) < 0))
            strcpy(f->next, found.name);
    }
}

/* The next picture, or the one before, when it is known and there is one. */
static void turn(files_t *f, int64_t now)
{
    const char *name = f->turning < 0 ? f->previous : f->next;
    if (!f->turning || !f->neighbours)
        return;
    f->turning = 0;
    if (!*name)
        return;
    memmove(f->select, name, strlen(name) + 1);
    open_picture(f, now);
}

static void picture_info(files_t *f)
{
    f->info_kind = PICTURE;
    f->info_w = f->show.opened ? f->show.width : 0;
    f->info_h = f->show.opened ? f->show.height : 0;
    f->info_shown = true;
    go(f, INFO);
}

static void show_key_down(files_t *f, int code, int64_t now)
{
    if (code == OS_KEY_ESC)
        return show_folder(f);
    f->again = false;
    bool turns = code == OS_KEY_LEFT || code == OS_KEY_RIGHT;
    /* The open file stays without a card, also when it is back. */
    bool lost = f->show.result == PICTURE_LOST;
    if (lost && !turns)
        return open_picture(f, now);
    if (code == OS_KEY_ENTER)
        return picture_info(f);
    if (!lost && show_key(&f->show, code))
        return;
    if (!turns)
        return;
    f->turning = code == OS_KEY_LEFT ? -1 : 1;
    turn(f, now);
}

static void open_file(files_t *f, const entry_t *e, uint32_t top, int64_t now)
{
    char path[OS_PATH_MAX + 1];
    os_entry_t found;
    if (!join(path, f->path, e->name) || !os_look(path, &found))
        return;
    if (e->kind == PICTURE) {
        snprintf(f->select, sizeof f->select, "%s", e->name);
        return open_picture(f, now);
    }
    f->info_kind = e->kind;
    f->info_w = f->info_h = 0;
    f->info_shown = false;
    f->file_size = found.size;
    f->file_changed = found.changed;
    f->screen = INFO;
    f->full = true;
    snprintf(f->select, sizeof f->select, "%s", e->name);
    if (e->kind != TEXT || !(f->file = os_open(path, OS_READ)))
        return;
    f->view_top = top < found.size ? top : 0;
    if (found.size <= TEXT_MAX)
        return open_text(f);
    f->screen = VIEW;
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
    else if ((code == OS_KEY_ENTER || code == OS_KEY_RIGHT) && e) {
        if (!viewer(e) && os_opener(extension(e->name), 0, &f->opener))
            hand_over(f, e->name, now);
        else
            open_file(f, e, 0, now);
    } else if (code == OS_KEY_TAB)
        open_menu(f);
    else if (code == OS_KEY_BACKSPACE && e && !f->carrying)
        choose(f, DELETE, now);
    else if (size && code != OS_KEY_ENTER && f->listed)
        jump(f, typed, size, now);
    show_selected(f);
    return true;
}

/* What the screen wants of the keyboard: letters, arrows, or both in the list. */
static void ask_letters(const files_t *f)
{
    if (f->screen == BROWSE)
        list_typing();
    else
        os_typing(f->screen == FIELD || f->screen == LOAD || f->screen == EDIT);
}

static bool take_key(files_t *f, const os_key_t *key, int64_t now)
{
    char typed[3];
    size_t size = os_key_text(key, typed);
    int code = key->code;
    if (key->kind == OS_PRESS)
        f->stale = false;
    if (key->kind == OS_RELEASE || f->stale)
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
            if (!f->listed)
                show_folder(f);
        }
        f->full = true;
        return true;
    case LOAD:
    case EDIT:
    case UNSAVED:
    case PROBLEM:
        editor_key(f, key, typed, size, now);
        return true;
    case INFO:
        if (code != OS_KEY_ESC && code != OS_KEY_LEFT && code != OS_KEY_ENTER)
            return true;
        if (f->offer_store && code == OS_KEY_ENTER) {
            if (key->kind == OS_PRESS)
                hand_over(f, f->select, now);
            return true;
        }
        f->offer_store = false;
        if (f->info_shown)
            open_picture(f, now);
        else
            back(f);
        return true;
    case SHOW:
        show_key_down(f, code, now);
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

static bool key(void *app, const os_key_t *key, int64_t now)
{
    files_t *f = app;
    os_key_t meant = *key;
    if (f->screen == BROWSE && !goes_on(f, key, now))
        meant = list_key_of(key);
    bool used = take_key(f, &meant, now);
    ask_letters(f);
    return used;
}

/* --- Opening and closing --- */

static void open(void *app, int64_t now)
{
    files_t *f = app;
    place_t place = {0};
    os_entry_t found;
    (void)now;
    measure(f);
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
    memcpy(f->marks, place.marks, sizeof f->marks);
    ask_letters(f);
}

static void close(void *app)
{
    files_t *f = app;
    if (f->screen >= EDIT) {
        /* Nobody can be asked now, and losing text is worse than saving too much. */
        if (f->edit.saving || unsaved_text(&f->edit))
            save_now(f, 0);
        if (f->screen >= EDIT)
            keep_mark(f);
    }
    bool reading = f->screen == VIEW || f->screen >= SHOW;
    place_t place = {PLACE_VERSION, reading ? VIEW : BROWSE, f->view_top, "", "", {{0, 0}}};
    memcpy(place.marks, f->marks, sizeof place.marks);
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
    if (f->screen == CARD || f->screen == DELETING)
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

static int menu_row(const files_t *f, int row)
{
    return f->menu_selected < ROWS ? row : row + f->menu_selected - ROWS + 1;
}

static uint32_t row_sign(const files_t *f, int row)
{
    int i = f->first + row;
    if (f->screen == MENU) {
        int at = menu_row(f, row);
        return at < f->menu_size ? 0x80000000u | (uint32_t)f->menu[at] << 8 |
                                      (uint32_t)(at == f->menu_selected) : 0;
    }
    bool on = i == f->selected;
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
    bool on = f->screen == MENU ? menu_row(f, row) == f->menu_selected : i == f->selected;
    gfx_style_t name = {os_font(OS_FONT_15), GFX_LEFT, 0, ink(on ? white : ink_text)};
    char size[24] = "";
    gfx_surface_clip(s, &(gfx_rect_t){0, (int16_t)y, GFX_W, (int16_t)(bottom - y)});
    gfx_clear(s, ink(ground).value);
    if (row_sign(f, row)) {
        if (on)
            gfx_round(s, &(gfx_round_t){GFX_FX(4), GFX_FX(y), GFX_FX(232), GFX_FX(24), GFX_FX(9)},
                      ink(blue));
        if (f->screen == MENU) {
            int action = f->menu[menu_row(f, row)];
            char label[96];
            if (action == OPEN_WITH)
                text_open_with(os_language(), label, sizeof label, f->opener.name);
            const char *title = action == OPEN_WITH ? label : say(labels[action]);
            gfx_text_ellipsis(s, 12, y + 17, title, strlen(title), GFX_W - 24, &name);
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
        if (!f->listed)
            snprintf(right, sizeof right, "%s", f->slow ? say(TEXT_READING) : "");
        else if (f->hidden)
            text_shown(os_language(), right, sizeof right, f->count, f->count + f->hidden);
        else if (!f->path[1] && f->count)
            items(f->count, right, sizeof right);
        else if (f->path[1]) {
            const char *above = last_part(up);
            size_t n = strlen(above) < sizeof right ? strlen(above) : sizeof right - 1;
            while (n && (above[n] & 0xC0) == 0x80) /* No half of a letter at the end. */
                n--;
            snprintf(right, sizeof right, "%.*s", (int)n, above);
        }
        heading(s, last_part(f->path), right);
    }
    for (int row = 0; row < ROWS && (f->listed || f->screen == MENU); row++) {
        if (row_sign(f, row) != f->shown[row])
            draw_row(f, s, row);
        f->shown[row] = row_sign(f, row);
    }
    if (f->full && f->screen == BROWSE && f->listed && !f->count) {
        bool top = !f->path[1];
        files_scene(s, f->error == OS_NO_CARD ? FILES_NO_CARD
                       : f->error             ? top ? FILES_CARD_BAD : FILES_FOLDER_BAD
                       : top                  ? FILES_CARD_EMPTY
                                              : FILES_FOLDER_EMPTY,
                    strip_shown(f));
        if (strip_shown(f))
            strip(f, s);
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
    const gfx_font_t *font = os_font(OS_FONT_17_BOLD);
    gfx_style_t style = {font, GFX_LEFT, 0, ink(ink_text)};
    char line[64], size[24];
    int y = 28;
    gfx_clear(s, ink(ground).value);
    if (f->offer_store) {
        middle(s, 12, y, f->select, GFX_W - 24, &style);
        text_open_with(os_language(), line, sizeof line, f->opener.name);
        gfx_text_ellipsis(s, 12, 59, line, strlen(line), GFX_W - 24, &style);
        text_t hint = f->opener.state == OS_OPENER_OLD ? TEXT_UPDATE_APP : TEXT_GET_APP;
        text(s, 12, 94, say(hint), OS_FONT_14, GFX_LEFT, blue);
        text(s, 12, 119, say(TEXT_BACK), OS_FONT_14, GFX_LEFT, dim);
        return;
    }
    for (const char *p = f->select, *end = p + strlen(p); p < end; y += 22) {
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
    if (f->info_w)
        text_pixels(os_language(), line, sizeof line, (int)f->info_w, (int)f->info_h, size);
    else
        text_info(os_language(), line, sizeof line, say(kinds[f->info_kind]), size);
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

/* A step of the picture, or why there is none. Returns when to go on. */
static int64_t draw_show(files_t *f, gfx_surface_t *s, int64_t now)
{
    enum { STRIP = 114 }; /* Its first row, under a picture with a part missing. */
    static const files_scene_t why[] = {
        [PICTURE_DAMAGED] = FILES_PICTURE_BAD,
        [PICTURE_LARGE] = FILES_PICTURE_LARGE,
        [PICTURE_FOREIGN] = FILES_PICTURE_FOREIGN,
        [PICTURE_LOST] = FILES_CARD_BAD, /* The picture may be fine. */
    };
    show_state_t state = show_draw(&f->show, s, now);
    uint32_t free_kb, total_kb;
    if (state == SHOW_BUSY)
        return now;
    if (state == SHOW_WHOLE)
        return OS_NEVER;
    bool lost = state != SHOW_WAITS && f->show.result == PICTURE_LOST;
    bool here = lost && os_space(&free_kb, &total_kb);
    if (here && !f->again) { /* The card was out only for a while. */
        open_picture(f, now);
        f->again = true;
        return now;
    }
    if (state == SHOW_BROKEN) {
        gfx_style_t style = {os_font(OS_FONT_12_BOLD), GFX_LEFT, 0, ink(white)};
        f->show.clean = STRIP;
        gfx_rect(s, 0, STRIP, GFX_W, GFX_ROWS - STRIP, ink(ink_text));
        middle(s, 12, 129,
               say(here ? TEXT_CARD_BAD : lost ? TEXT_CARD_OUT : TEXT_PICTURE_BAD),
               GFX_W - 24, &style);
        return OS_NEVER;
    }
    if (!f->slow || state == SHOW_FAILED) {
        f->slow = true; /* Said once. */
        gfx_clear(s, ink(ground).value);
        heading(s, f->select, "");
        files_scene(s, state == SHOW_WAITS ? FILES_PICTURE_WAITS
                       : lost && !here     ? FILES_NO_CARD
                                           : why[f->show.result], false);
    }
    return state == SHOW_WAITS ? now : OS_NEVER;
}

static void draw_view(const files_t *f, gfx_surface_t *s)
{
    gfx_style_t style = {os_font(OS_FONT_14), GFX_LEFT, 0, ink(ink_text)};
    uint16_t starts[VIEW_ROWS + 1];
    char right[40], size_text[24], row[WINDOW];
    int n = view_rows(f, starts);
    gfx_clear(s, ink(ground).value);
    bytes(f->file_size, size_text, sizeof size_text);
    text_read_only(os_language(), right, sizeof right, size_text);
    /* Smaller than other headings, as in the editor, so that the name has room beside it. */
    gfx_style_t name = {os_font(OS_FONT_14_BOLD), GFX_LEFT, 0, ink(ink_text)};
    int room = GFX_W - 24 - 10 - gfx_text_width(os_font(OS_FONT_12), right, strlen(right), 0);
    middle(s, 12, 25, f->select, room, &name);
    text(s, GFX_W - 12, 25, right, OS_FONT_12, GFX_RIGHT, quiet);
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
            files_scene(s, FILES_NO_CARD, false);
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
    char line[48];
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

/* --- Drawing the editor --- */

static uint32_t mix(uint32_t h, const void *data, size_t size)
{
    for (const uint8_t *p = data; size; size--, p++)
        h = (h ^ *p) * 16777619u;
    return h;
}

static bool cursor_shown(const files_t *f, int64_t now)
{
    int64_t idle = now - f->edit.key_at - STEADY;
    return f->screen == EDIT && (idle < 0 || idle >= BLINK_FOR || (idle / BLINK) % 2 == 0);
}

/* The name, and at the right the line, or whether the text is saved. */
static void editor_heading(files_t *f, gfx_surface_t *s, int line)
{
    editor_t *e = &f->edit;
    char right[32] = "";
    bool saved = e->note == NOTE_SAVED;
    uint32_t colour = saved ? white : quiet;
    if (saved) {
        snprintf(right, sizeof right, "%s", say(TEXT_SAVED));
    } else if (e->note == NOTE_LONG) {
        snprintf(right, sizeof right, "%s", say(TEXT_TOO_LONG));
        colour = unsaved;
    } else if (f->screen != LOAD && unsaved_text(e)) {
        snprintf(right, sizeof right, "%s", say(TEXT_NOT_SAVED));
        colour = unsaved;
    } else if (f->screen != LOAD) {
        text_line(os_language(), right, sizeof right, line);
    }
    uint32_t sign = mix(mix(2166136261u, &colour, sizeof colour), right, strlen(right));
    if (!f->full && sign == e->shown_head)
        return;
    e->shown_head = sign;
    gfx_style_t name = {os_font(OS_FONT_14_BOLD), GFX_LEFT, 0, ink(saved ? white : black)};
    int room = GFX_W - 24 - 10 - gfx_text_width(os_font(OS_FONT_12), right, strlen(right), 0);
    gfx_surface_clip(s, &(gfx_rect_t){0, 0, GFX_W, 21});
    gfx_clear(s, ink(saved ? blue : paper).value);
    middle(s, 12, 16, f->select, room, &name);
    text(s, GFX_W - 12, 15, right, OS_FONT_12, GFX_RIGHT, colour);
    gfx_surface_clip(s, NULL);
}

/* Text of a row from `left`, tabs as gaps. */
static void row_text(const files_t *f, gfx_surface_t *s, const row_t *r, int left, int baseline,
                     uint32_t colour)
{
    const editor_t *e = &f->edit;
    int font = line_font(e, r->line), x = 0;
    gfx_style_t style = {edit_font(font), GFX_LEFT, 0, ink(colour)};
    char part[ROW_BYTES];
    for (uint16_t p = r->start; p < r->end;) {
        size_t n = 0;
        int from = x;
        while (p < r->end && at(e, p) != '\t') {
            uint16_t next;
            x += advance(f, font, p, x, &next);
            while (p < next)
                part[n++] = at(e, p++);
        }
        gfx_text(s, left + from, baseline, part, n, &style);
        if (p < r->end)
            x += advance(f, font, p, x, &p);
    }
}

/* Matches that begin in the row or reach into it. */
static void row_matches(const files_t *f, gfx_surface_t *s, const row_t *r, int left, int y,
                        int height)
{
    const editor_t *e = &f->edit;
    uint16_t begin = r->start, from, to;
    uint32_t end = r->end + 4u * QUERY;
    for (int i = 1; i < e->query_size && begin > e->head; i++)
        begin = place_before(e, begin);
    finder_t found = finder(e, begin, (uint16_t)(end < length(e) ? end : length(e)));
    while (find_next(e, &found, &from, &to) && from < r->end) {
        if (to <= r->start)
            continue;
        int x0 = x_in_row(f, r, from), x1 = x_in_row(f, r, to);
        gfx_round(s,
                  &(gfx_round_t){GFX_FX(left + x0 - 1), GFX_FX(y + 1), GFX_FX(x1 - x0 + 2),
                                 GFX_FX(height - 2), GFX_FX(3)},
                  ink(from == e->gap ? match_on : match_off));
    }
}

/* Room for the line numbers: three digits, more once a longer number is on the screen. */
static int gutter_width(const row_t *last)
{
    char number[8];
    snprintf(number, sizeof number, "%d", last->number + 1);
    int w = gfx_text_width(os_font(OS_FONT_12), number, strlen(number), 0) + 4;
    return w > 24 ? w : 24;
}

static void draw_text_row(files_t *f, gfx_surface_t *s, const row_t *r, int slot, int gutter,
                          bool on, bool cursor, int bottom)
{
    editor_t *e = &f->edit;
    int height = e->code ? 16 : 18, y = ROWS_TOP + slot * height, cursor_x = -1;
    /* The text column gives way to long numbers, but its 25 characters always fit. */
    int left = !e->code ? 12 : gutter + 6 < 40 ? gutter + 6 : 40;
    char line[ROW_BYTES];
    uint32_t sign = 0;
    if (cursor) {
        cursor_x = left + x_in_row(f, r, e->gap);
        cursor_x = cursor_x < GFX_W - 4 ? cursor_x : GFX_W - 4;
    }
    int font = r ? line_font(e, r->line) : 0;
    bool first = r && r->start == r->line;
    bool note = r && e->code && r->line < length(e) && at(e, r->line) == '#';
    if (r) {
        uint16_t n = r->end - r->start;
        for (uint16_t i = 0; i < n; i++)
            line[i] = at(e, r->start + i);
        int parts[] = {font, first ? r->number : -1, on, note, gutter, cursor_x};
        sign = mix(mix(2166136261u, parts, sizeof parts), line, n);
        if (e->finding) {
            uint16_t places[] = {r->start, e->gap};
            sign = mix(mix(sign, places, sizeof places), e->query, e->query_size);
        }
        sign |= 1;
    }
    if (!f->full && sign == e->shown[slot])
        return;
    e->shown[slot] = sign;
    gfx_surface_clip(s, &(gfx_rect_t){0, (int16_t)y, GFX_W,
                                      (int16_t)((y + height < bottom ? y + height : bottom) - y)});
    gfx_clear(s, ink(r && on && !e->finding ? line_on : paper).value);
    if (r && e->code) {
        gfx_rect(s, 0, y, gutter, height, ink(on ? gutter_on : gutter_off));
        if (first) {
            char number[8];
            snprintf(number, sizeof number, "%d", r->number + 1);
            text(s, gutter - 4, y + 12, number, OS_FONT_12, GFX_RIGHT, on ? blue : number_off);
        }
    }
    if (r) {
        if (e->finding)
            row_matches(f, s, r, left, y, height);
        row_text(f, s, r, left, y + (e->code ? 12 : 14),
                 !e->code ? black : note ? comment : code_ink);
    }
    if (cursor)
        gfx_rect(s, cursor_x, y + 1, 2, height - 2, ink(blue));
    gfx_surface_clip(s, NULL);
}

static void draw_find(files_t *f, gfx_surface_t *s, bool cursor)
{
    editor_t *e = &f->edit;
    const gfx_font_t *font = os_font(OS_FONT_15_BOLD);
    gfx_style_t style = {font, GFX_LEFT, 0, ink(white)};
    char right[24] = "";
    uint16_t counts[] = {e->match, e->matches, cursor};
    uint32_t sign = mix(mix(2166136261u, counts, sizeof counts), e->query, e->query_size);
    if (!f->full && sign == e->shown_find)
        return;
    e->shown_find = sign;
    if (e->matches)
        text_shown(os_language(), right, sizeof right, e->match, e->matches);
    else if (e->query_size)
        snprintf(right, sizeof right, "%s", say(TEXT_NONE));
    gfx_rect(s, 0, FIND, GFX_W, GFX_ROWS - FIND, ink(blue));
    text(s, GFX_W - 12, 125, right, OS_FONT_14, GFX_RIGHT, white);
    if (!e->query_size) {
        style.ink.alpha = 153;
        gfx_text(s, 12, 125, say(TEXT_SEARCH), strlen(say(TEXT_SEARCH)), &style);
        if (cursor)
            gfx_rect(s, 10, 111, 2, 18, ink(white));
        return;
    }
    /* A long query shows its end, where the cursor is. */
    int room = GFX_W - 24 - 14 - gfx_text_width(os_font(OS_FONT_14), right, strlen(right), 0);
    const char *p = e->query, *end = p + e->query_size;
    while (gfx_text_width(font, p, (size_t)(end - p), 0) > room)
        gfx_utf8(&p, end);
    int w = gfx_text(s, 12, 125, p, (size_t)(end - p), &style);
    if (cursor)
        gfx_rect(s, 13 + w, 111, 2, 18, ink(white));
}

static void draw_question(const files_t *f, gfx_surface_t *s)
{
    const char *two[] = {say(TEXT_SAVE), say(TEXT_DISCARD)}, *esc = say(TEXT_ESC_WRITE);
    gfx_style_t hint = {os_font(OS_FONT_12), GFX_RIGHT, 0, ink(white)};
    hint.ink.alpha = 204;
    gfx_rect(s, 0, PANEL, GFX_W, GFX_ROWS - PANEL, ink(blue));
    text(s, 12, 98, say(TEXT_SAVE_CHANGES), OS_FONT_17_BOLD, GFX_LEFT, white);
    for (int i = 0; i < 2; i++) {
        int x = i ? 92 : 8;
        bool on = i == f->edit.discard;
        if (on)
            gfx_round(s, &(gfx_round_t){GFX_FX(x), GFX_FX(106), GFX_FX(76), GFX_FX(23), GFX_FX(8)},
                      ink(white));
        text(s, x + 38, 122, two[i], on ? OS_FONT_14_BOLD : OS_FONT_14, GFX_CENTER,
             on ? blue : white);
    }
    gfx_text(s, 230, 122, esc, strlen(esc), &hint);
}

static void draw_problem(const files_t *f, gfx_surface_t *s)
{
    gfx_rect(s, 0, PANEL, GFX_W, GFX_ROWS - PANEL, ink(alarm));
    text(s, 12, 98, reason(f->edit.problem), OS_FONT_17_BOLD, GFX_LEFT, white);
    text(s, 12, 119, say(TEXT_OLD_KEPT), OS_FONT_14, GFX_LEFT, white);
}

/* Draws the rows that changed, and everything after another screen. */
static void draw_editor(files_t *f, gfx_surface_t *s, int64_t now)
{
    editor_t *e = &f->edit;
    row_t rows[SLOTS];
    if (f->full)
        gfx_clear(s, ink(paper).value);
    if (f->screen == LOAD)
        return editor_heading(f, s, 0);
    int height = e->code ? 16 : 18, count = layout(f, rows), k = find_row(e, rows, count, e->gap);
    int bottom = f->screen != EDIT ? PANEL : e->finding ? FIND : GFX_H;
    bool cursor = cursor_shown(f, now);
    int gutter = e->code ? gutter_width(&rows[count - 1]) : 0;
    editor_heading(f, s, k < 0 ? 0 : rows[k].number + 1);
    for (int i = 0; i < SLOTS && ROWS_TOP + i * height < bottom; i++)
        draw_text_row(f, s, i < count ? &rows[i] : NULL, i, gutter, i == k,
                      i == k && cursor && !e->finding, bottom);
    if (e->finding && f->screen == EDIT)
        draw_find(f, s, cursor);
    if (f->screen == UNSAVED && f->full)
        draw_question(f, s);
    if (f->screen == PROBLEM && f->full)
        draw_problem(f, s);
}

/* Reads or writes the next part. Returns when the heading or the cursor changes next. */
static int64_t editor_step(files_t *f, int64_t now)
{
    editor_t *e = &f->edit;
    if (f->screen == LOAD)
        load_step(f, now);
    else if (e->saving)
        save_step(f, now);
    if (f->screen == VIEW || f->screen == PROBLEM)
        return OS_NEVER;
    if (f->screen != EDIT || e->saving)
        return now;
    if (e->note && now >= e->note_until)
        e->note = NO_NOTE;
    int64_t next = e->note ? e->note_until : OS_NEVER, idle = now - e->key_at - STEADY;
    if (idle < BLINK_FOR) {
        int64_t blink = idle < 0 ? now - idle : now + BLINK - idle % BLINK;
        next = blink < next ? blink : next;
    }
    return next;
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
    case LOAD:
    case EDIT:
        return editor_step(f, now);
    case SHOW:
        if (!f->neighbours)
            neighbour_step(f);
        turn(f, now);
        return f->neighbours ? OS_NEVER : now;
    default:
        return OS_NEVER;
    }
    if (f->listed && f->error && !f->count && now >= f->retry_at)
        relist(f, f->select);
    if (!f->listed) {
        if (!f->folder)
            f->read_from = now;
        list_step(f);
        if (!f->listed && !f->slow && now >= f->read_from + SILENT)
            f->slow = f->full = true;
        f->retry_at = now + RETRY;
        bool again = f->listed && f->view_again;
        if (f->listed)
            f->view_again = false;
        if (again && selected(f) && !strcmp(selected(f)->name, f->select))
            open_file(f, selected(f), f->view_top, now);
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
    ask_letters(f);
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
    case SHOW: {
        int64_t more = draw_show(f, s, now);
        next = more < next ? more : next;
        break;
    }
    case CARD:
        draw_card(f, s);
        break;
    case LOAD:
    case EDIT:
    case UNSAVED:
    case PROBLEM:
        draw_editor(f, s, now);
        break;
    default:
        draw_deleting(f, s);
    }
    f->full = false;
    return next;
}

const os_app_t app_files = {SUMIOS_API, sizeof(files_t), open, close, key, draw};
