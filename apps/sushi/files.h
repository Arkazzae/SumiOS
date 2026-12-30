/* Data from the card: its folders, files too large for the plate, and what a computer sends. */
#pragma once
#include "belt.h"

#define INBOX "/sushi/inbox.txt"

enum {
    READ_STEP = 48, /* Entries of a folder for each picture. */
    FILE_ROWS = 3,
    LOOK_EVERY = 500000,
};

static void close_all(app_t *a)
{
    if (a->file)
        os_close(a->file);
    if (a->folder)
        os_folder_close(a->folder);
    a->file = NULL;
    a->folder = NULL;
    a->reading = false;
}

/* A screen that says why something cannot be read. Any key goes on to `from`. */
static void note(app_t *a, int from, int scene, int title, int hint)
{
    close_all(a);
    a->from = (uint8_t)from;
    a->note_scene = (uint8_t)scene;
    a->note = title;
    a->note_hint = hint;
    go(a, AT_NOTE);
}

static void note_error(app_t *a, int from)
{
    if (os_error() == OS_NO_CARD)
        note(a, from, NOTE_CARD, TEXT_NO_CARD, TEXT_CARD_GONE);
    else if (os_error() == OS_NOT_FOUND)
        note(a, from, NOTE_PLATE, TEXT_FILE_GONE, TEXT_FILE_GONE_HINT);
    else
        note(a, from, NOTE_CRACKED, TEXT_CANNOT_READ, TEXT_CANNOT_READ_HINT);
}

/* --- The folder on the screen --- */

/* `work` holds the entries from the front, and their places from the back in the order shown. */
typedef struct {
    uint32_t size;
    bool folder;
    char name[];
} item_t;

static uint16_t *places(app_t *a)
{
    return (uint16_t *)(void *)(a->work + DATA_MAX);
}

static item_t *item(app_t *a, int i)
{
    return (item_t *)(void *)(a->work + places(a)[-1 - i]);
}

/* Names without case and marks, and file2 before file10. */
static int by_name(const char *p, const char *q)
{
    const char *a = p, *b = q, *p_end = p + strlen(p), *q_end = q + strlen(q);
    while (p < p_end && q < q_end) {
        if (*p >= '0' && *p <= '9' && *q >= '0' && *q <= '9') {
            while (*p == '0')
                p++;
            while (*q == '0')
                q++;
            size_t m = strspn(p, "0123456789"), n = strspn(q, "0123456789");
            int order = m != n ? (m < n ? -1 : 1) : memcmp(p, q, m);
            if (order)
                return order;
            p += m;
            q += n;
            continue;
        }
        uint32_t x = plain_letter(gfx_utf8(&p, p_end)), y = plain_letter(gfx_utf8(&q, q_end));
        if (x != y)
            return x < y ? -1 : 1;
    }
    return p < p_end ? 1 : q < q_end ? -1 : strcmp(a, b);
}

static void put_entry(app_t *a, const os_entry_t *e)
{
    size_t need = (sizeof(item_t) + strlen(e->name) + 1 + 3) & ~(size_t)3;
    if ((size_t)a->used + need + 2 * (size_t)(a->count + 1) > DATA_MAX) {
        a->hidden++;
        return;
    }
    item_t *to = (item_t *)(void *)(a->work + a->used);
    to->size = e->size;
    to->folder = e->folder;
    strcpy(to->name, e->name);
    int low = 0, high = a->count;
    while (low < high) {
        int middle = (low + high) / 2;
        const item_t *m = item(a, middle);
        bool before = m->folder != e->folder ? m->folder : by_name(m->name, e->name) < 0;
        if (before)
            low = middle + 1;
        else
            high = middle;
    }
    uint16_t *p = places(a);
    memmove(p - a->count - 1, p - a->count, (size_t)(a->count - low) * sizeof *p);
    p[-1 - low] = (uint16_t)a->used;
    a->used += (int)need;
    a->count++;
}

static void open_folder(app_t *a)
{
    close_all(a);
    a->count = a->used = a->hidden = a->menu = a->first = 0;
    a->folder = os_folder_open(a->path);
    while (!a->folder && os_error() == OS_NOT_FOUND && a->path[1]) { /* It is gone. */
        char *slash = strrchr(a->path, '/');
        slash[slash == a->path] = 0;
        a->back_to[0] = 0;
        a->folder = os_folder_open(a->path);
    }
    if (!a->folder) {
        if (os_error() == OS_NO_CARD)
            note(a, AT_START, NOTE_CARD, TEXT_NO_CARD, TEXT_FILES_NEED_CARD);
        else
            note_error(a, AT_START);
        return;
    }
    a->reading = true;
    a->since = a->now;
    go(a, AT_FILES);
}

static void read_folder(app_t *a)
{
    os_entry_t e;
    for (int i = 0; i < READ_STEP; i++) {
        if (os_folder_next(a->folder, &e)) {
            if (e.name[0] != '.')
                put_entry(a, &e);
            continue;
        }
        if (os_error() == OS_NO_CARD) {
            note(a, AT_START, NOTE_CARD, TEXT_NO_CARD, TEXT_CARD_GONE);
            return;
        }
        close_all(a);
        for (int k = 0; k < a->count && *a->back_to; k++) {
            char name[NAME_MAX_];
            copy_text(name, sizeof name, item(a, k)->name);
            if (!strcmp(name, a->back_to))
                a->menu = k;
        }
        return;
    }
}

/* False at the root. */
static bool folder_up(app_t *a)
{
    if (!a->path[1])
        return false;
    char *slash = strrchr(a->path, '/');
    copy_text(a->back_to, sizeof a->back_to, slash + 1);
    slash[slash == a->path] = 0;
    open_folder(a);
    return true;
}

/* --- A file goes to the plate --- */

static const char *last_part(const char *path)
{
    return strrchr(path, '/') + 1;
}

/* A character that was cut at the end of a text does not count. */
static int whole_characters(const uint8_t *p, int n)
{
    int back = 0;
    while (back < 3 && back < n && (p[n - 1 - back] & 0xc0) == 0x80)
        back++;
    if (back == n || !(p[n - 1 - back] & 0x80))
        return n;
    unsigned lead = p[n - 1 - back];
    int need = lead >= 0xf0 ? 3 : lead >= 0xe0 ? 2 : 1;
    return back < need && op_text(p, (size_t)(n - 1 - back)) ? n - 1 - back : n;
}

/* Reads up to DATA_MAX bytes from the front. False after a note. */
static bool load(app_t *a, const char *path, uint32_t size, int from)
{
    close_all(a);
    forget_data(a);
    size_t want = size < DATA_MAX ? size : DATA_MAX;
    os_file_t *f = os_open(path, OS_READ);
    size_t n = f ? os_read(f, a->data, want) : 0;
    bool same = n == want;
    if (f && (same || os_error() == OS_OK)) {
        os_close(f);
        if (!same) {
            note(a, from, NOTE_CRACKED, TEXT_FILE_CHANGED, TEXT_FILE_CHANGED_HINT);
            return false;
        }
    } else {
        note_error(a, from);
        if (f)
            os_close(f);
        return false;
    }
    a->n = size > DATA_MAX ? whole_characters(a->data, (int)n) : (int)n;
    return true;
}

static int hash_step(const app_t *a)
{
    for (int i = 0; i < a->steps; i++)
        if (!a->step[i].off)
            return a->step[i].op >= CRC32 && a->step[i].op <= SHA512 ? i : -1;
    return -1;
}

/* Adds up the whole file, a piece for each picture. */
static void cut_file(app_t *a, int op)
{
    a->file = os_open(a->large, OS_READ);
    if (!a->file) {
        note_error(a, a->from == AT_FILES ? AT_FILES : AT_START);
        return;
    }
    if (!sum_start(&a->adding, op)) {
        close_all(a);
        return;
    }
    a->cut = 0;
    go(a, AT_CUT);
}

/* A file that does not fit on the plate: the belt offers its first bytes and the sums. A recipe
 * that begins with a sum needs no question. */
static void open_large(app_t *a, const char *path, uint32_t size, uint32_t changed)
{
    close_all(a);
    forget_data(a);
    copy_text(a->large, sizeof a->large, path);
    a->large_size = size;
    a->large_changed = changed;
    a->from = a->screen;
    a->sums = true;
    a->guessed = false;
    copy_text(a->name, sizeof a->name, last_part(path));
    int i = a->waiting ? hash_step(a) : -1;
    if (i >= 0) {
        cut_file(a, a->step[i].op);
        return;
    }
    a->ordered = 0;
    a->moved = a->now - 1000000;
    open_belt(a, "");
}

static void open_file(app_t *a, const char *path, uint32_t size, uint32_t changed)
{
    if (!size) {
        note(a, a->screen, NOTE_PLATE, TEXT_EMPTY_FILE, TEXT_EMPTY_FILE_HINT);
        return;
    }
    if (size > DATA_MAX)
        open_large(a, path, size, changed);
    else if (load(a, path, size, a->screen))
        taken(a, last_part(path));
}

/* Leaves the belt or the knife of a large file. */
static void leave_large(app_t *a)
{
    close_all(a);
    forget_data(a);
    if (a->from == AT_FILES)
        open_folder(a);
    else
        go(a, AT_START);
}

static void take_large(app_t *a, int op)
{
    if (op != HEAD_OF_FILE) {
        a->steps = 0;
        a->waiting = false;
        cut_file(a, op);
        return;
    }
    char path[OS_PATH_MAX + 1];
    strcpy(path, a->large);
    if (load(a, path, a->large_size, a->from == AT_FILES ? AT_FILES : AT_START))
        taken(a, last_part(path));
}

/* How much is read and added up for one picture. The app has no finer clock than its pictures, so
 * these are the bytes that take about 12 ms with the card at 1.2 MB/s and the hash at the cycles
 * per byte of plain C on the ESP32-S3. */
static size_t slice(int op)
{
    return op == SHA512 ? 3072 : op == SHA256 ? 5120 : 7168;
}

static void cut_more(app_t *a)
{
    int back = a->from == AT_FILES ? AT_FILES : AT_START;
    size_t want = slice(a->adding.op), left = a->large_size - a->cut;
    size_t ask = left < want ? left : want, n = os_read(a->file, a->work, ask);
    if (n < ask && os_error() != OS_OK) {
        note_error(a, back);
        return;
    }
    sum_add(&a->adding, a->work, n);
    a->cut += (uint32_t)n;
    if (n == ask && a->cut < a->large_size)
        return;
    os_entry_t e;
    bool there = os_look(a->large, &e);
    if (!there && os_error() == OS_NO_CARD) {
        note_error(a, back);
        return;
    }
    if (n < ask || !there || e.size != a->large_size || e.changed != a->large_changed) {
        note(a, back, NOTE_CRACKED, TEXT_FILE_CHANGED, TEXT_FILE_CHANGED_HINT);
        return;
    }
    char hex[129], name[NAME_MAX_];
    int length = sum_end(&a->adding, hex), op = a->adding.op;
    copy_text(name, sizeof name, a->name);
    close_all(a);
    int i = a->waiting ? hash_step(a) : -1; /* The rest of the recipe goes on with the sum. */
    if (i >= 0) {
        a->steps = (uint8_t)(a->steps - i - 1);
        memmove(a->step, a->step + i + 1, a->steps * sizeof *a->step);
    }
    forget_data(a);
    memcpy(a->data, hex, (size_t)length);
    a->n = length;
    a->sum = (uint8_t)op;
    taken(a, name);
    a->moved = a->now;
}

/* --- What a computer sends --- */

static void look_inbox(app_t *a)
{
    os_entry_t e;
    if (!os_look(INBOX, &e) || e.folder) {
        a->unread = os_error() == OS_NO_CARD;
        a->inbox = 0;
        if (!a->unread)
            make_folder("/sushi"); /* `sumi put` makes none, and a new card has none yet. */
        return;
    }
    a->unread = false;
    if (!e.size || e.size != a->inbox) { /* Still being written. */
        a->inbox = e.size;
        return;
    }
    a->inbox = 0;
    if (e.size > DATA_MAX)
        open_large(a, INBOX, e.size, e.changed);
    else if (load(a, INBOX, e.size, AT_START)) {
        taken(a, T(COMPUTER));
        a->made = true; /* This is the only copy, so it is kept without a step too. */
        if (keep_on_card(a)) {
            a->changed = false;
            os_remove(INBOX);
        }
    }
}

/* --- Drawing --- */

static void heading(gfx_surface_t *s, const char *t, const char *right)
{
    int w = right && *right ? width(right, Caption) : 0;
    fit(12, 23, t, Title, INK, 208 - w);
    if (w)
        R(228, 23, right, Caption, BROWN);
}

static int64_t draw_files(app_t *a, gfx_surface_t *s)
{
    if (a->reading)
        read_folder(a);
    if (a->screen != AT_FILES)
        return a->now;
    clear(s, SALMON);
    char right[48] = "";
    if (a->reading && a->now - a->since >= UNSAID)
        copy_text(right, sizeof right, T(READING));
    heading(s, a->path[1] ? last_part(a->path) : T(FILE_ROW), right);
    if (a->reading)
        return a->now;
    if (!a->count) {
        dish(s, 176, 86, 34);
        beside(s, 82, BY_DISH, T(EMPTY_FOLDER), T(EMPTY_FOLDER_HINT), INK, BROWN);
        return OS_NEVER;
    }
    int all = a->count + (a->hidden > 0);
    a->first = first_row(a->menu, all, FILE_ROWS);
    for (int i = a->first; i < all && i < a->first + FILE_ROWS; i++) {
        bool on = i == a->menu;
        int y = 38 + (i - a->first) * 29;
        row_ground(s, y, 27, on);
        if (i == a->count) {
            char t[64];
            text_more_files(os_language(), t, sizeof t, a->hidden);
            fit(16, y + 18, t, Small, on ? STICK : BROWN, 208);
            continue;
        }
        const item_t *e = item(a, i);
        char size[24] = "";
        if (!e->folder)
            amount(size, sizeof size, e->size);
        int w = e->folder ? 12 : width(size, Caption) + 10;
        fit(16, y + 18, e->name, on ? RowB : Row, on ? WHITE : INK, 208 - w);
        if (e->folder) {
            tri(s, 217, y + 9, 217, y + 18, 222, y + 13.5, on ? STICK : BROWN);
        } else
            R(224, y + 18, size, Caption, on ? STICK : BROWN);
    }
    scrollbar(s, 236, 40, 82, a->first, FILE_ROWS, all, NORI);
    return OS_NEVER;
}

/* A long roll: what is read is cut off. */
static int64_t draw_cut(app_t *a, gfx_surface_t *s)
{
    cut_more(a);
    if (a->screen != AT_CUT)
        return a->now;
    double p = (double)a->cut / a->large_size;
    int done = (int)(p * 9);
    double cut = 22 + done * 19;
    clear(s, SALMON);
    fill(s, 0, 88, 240, 47, WOOD);
    fill(s, 0, 88, 240, 3, 0xffe0ae);
    line(s, 0, 104, 240, 101, 1, VEIN);
    line(s, 0, 119, 240, 122, 1, VEIN);
    for (int i = 0; i < done; i++) {
        double x = 22 + i * 19;
        box(s, x - 6, 56, 14, 37, 6, NORI);
        box(s, x - 8, 56, 8, 37, 4, 0x24493e);
    }
    if (done < 9) {
        box(s, cut + 6, 56, 252 - cut, 37, 9, NORI);
        box(s, cut + 14, 60, 240 - cut, 5, 2, 0x2f5a4d);
        box(s, cut + 1, 56, 14, 37, 6, NORI);
        box(s, cut + 2.5, 58.5, 11, 32, 5, RICE);
        box(s, cut + 5, 66, 6, 17, 3, 0xd5203f);
        double f = p * 9 - done, x = cut + 17;
        double y = f < .5 ? 24 + 44 * f * 2 : 68 - 44 * (f - .5) * 2;
        const gfx_point_t blade[] = {{FX(x - 2), FX(y + 24)},
                                     {FX(x - 2), FX(y - 24)},
                                     {FX(x + 14), FX(y - 24)},
                                     {FX(x + 14), FX(y + 14)},
                                     {FX(x + 5), FX(y + 24)}};
        gfx_polygon(s, blade, 5, ink(0xe9edf2));
        fill(s, (int)x - 2, (int)y - 24, 3, 48, WHITE);
        box(s, x - 1, y - 60, 12, 38, 4, INK);
    }
    char t[40];
    snprintf(t, sizeof t, "%s: %d%%", op_name(a->adding.op), (int)(p * 100));
    int w = L(12, 120, t, Medium, INK);
    label(s, 228, 120, a->name, Small, INK, GFX_RIGHT, 210 - w);
    return a->now;
}

static int64_t draw_note(app_t *a, gfx_surface_t *s)
{
    clear(s, SALMON);
    if (a->note_scene == NOTE_PLATE)
        dish(s, 176, 68, 36);
    else
        card_dish(s, 176, 68, 36, a->note_scene == NOTE_CRACKED);
    beside(s, 68, BY_DISH, T0(a->note), T0(a->note_hint), INK, BROWN);
    return OS_NEVER;
}

static int64_t draw_inbox(app_t *a, gfx_surface_t *s)
{
    if (a->now - a->since >= LOOK_EVERY) {
        a->since = a->now;
        look_inbox(a);
        if (a->screen != AT_INBOX)
            return a->now;
    }
    clear(s, SALMON);
    if (a->unread) {
        card_dish(s, 176, 68, 36, false);
        beside(s, 68, BY_DISH, T(NO_CARD), T(INBOX_NEEDS_CARD), INK, BROWN);
        return a->since + LOOK_EVERY;
    }
    computer(s, 160, 17, .82, false);
    circle(s, 187, 88, 20, DEEP);
    circle(s, 187, 85, 20, NORI);
    circle(s, 187, 85, 18, RICE);
    ring(s, 187, 85, 12, 1.4, GRAIN);
    L(12, 26, T(COMPUTER), width(T(COMPUTER), Title) > 146 ? Medium : Title, INK);
    wrapped(s, 12, 50, T(INBOX_PORTAL), Small, INK, 132, 3, 17);
    fill(s, 0, 113, 240, 22, INK);
    fit(12, 128, T(INBOX_COMMAND), Caption, STICK, 216);
    return a->since + LOOK_EVERY;
}

/* --- Keys --- */

static bool files_key(app_t *a, unsigned c)
{
    int all = a->count + (a->hidden > 0);
    if (c == OS_KEY_ESC || c == OS_KEY_BACKSPACE || c == OS_KEY_LEFT) {
        if (!folder_up(a) && c != OS_KEY_LEFT) {
            close_all(a);
            a->menu = 0;
            go(a, AT_START);
        }
    } else if (a->reading) {
        return true;
    } else if (c == OS_KEY_UP || c == OS_KEY_DOWN) {
        a->menu = step(a->menu, arrow(c), all);
    } else if ((c == OS_KEY_ENTER || c == OS_KEY_RIGHT) && a->menu < a->count) {
        const item_t *e = item(a, a->menu);
        size_t n = strlen(a->path), slash = n > 1;
        if (n + slash + strlen(e->name) > OS_PATH_MAX || (c == OS_KEY_RIGHT && !e->folder))
            return true;
        char path[OS_PATH_MAX + 1];
        memcpy(path, a->path, n);
        path[n] = '/';
        strcpy(path + n - !slash + 1, e->name);
        copy_text(a->back_to, sizeof a->back_to, e->name);
        if (e->folder) {
            strcpy(a->path, path);
            a->back_to[0] = 0;
            open_folder(a);
        } else {
            os_entry_t now;
            if (!os_look(path, &now))
                note_error(a, AT_FILES);
            else
                open_file(a, path, now.size, now.changed);
        }
    }
    return true;
}
