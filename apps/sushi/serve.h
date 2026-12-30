/* What becomes of a result: a QR code, a file, a recipe. Typing it into a computer is typing.h. */
#pragma once
#include "lists.h"

enum { BY_CODE, BY_COMPUTER, BY_CARD, BY_RECIPE, WAYS };
enum {
    QUIET_ZONE = 4, /* Modules around the code in the saved picture, */
    SCREEN_ZONE = 2, /* and on the screen, where larger modules help a phone more. */
    CODE_PIXELS = 8, /* Of a module in the saved picture. */
    /* The largest whose modules are two pixels wide with the quiet zone. A phone does not read
     * smaller ones. */
    VERSION_MAX = 10,
};

/* --- The code --- */

/* The smallest version, with the better correction where the modules stay as large. 0: too long. */
static int code_version(const uint8_t *p, int n, int *level)
{
    int found[2] = {0, 0};
    /* Digits take the least room, more than three bits each. */
    if (n * 3 > (int)qr_room(VERSION_MAX, QR_L) || !op_text(p, (size_t)n))
        return 0;
    for (int l = QR_L; l <= QR_M; l++)
        for (int v = 1; v <= VERSION_MAX && !found[l]; v++)
            if (qr_bits((const char *)p, (size_t)n, v) <= qr_room(v, l))
                found[l] = v;
#define ZOOM(v) (135 / (17 + 4 * (v) + 2 * SCREEN_ZONE))
    bool low = !found[QR_M] || ZOOM(found[QR_L]) > ZOOM(found[QR_M]);
#undef ZOOM
    *level = low ? QR_L : QR_M;
    return found[*level];
}

static qr_t *code_of(app_t *a)
{
    _Static_assert(sizeof(qr_t) <= DATA_MAX, "the code lies in `work`");
    return (qr_t *)(void *)a->work;
}

static bool make_code(app_t *a)
{
    int level, version = code_version(a->result, a->out, &level);
    return version && qr_encode(code_of(a), (const char *)a->result, (size_t)a->out, version, level, -1);
}

static uint32_t crc_of(uint32_t c, const uint8_t *p, size_t n)
{
    static const uint32_t t[] = {0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac,
                                 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
                                 0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
                                 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
    while (n--) {
        c ^= *p++;
        c = c >> 4 ^ t[c & 15];
        c = c >> 4 ^ t[c & 15];
    }
    return c;
}

static void big32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (24 - 8 * i));
}

typedef struct {
    os_file_t *file;
    uint32_t crc;
    bool ok;
} png_t;

static void png_put(png_t *p, const uint8_t *data, size_t n)
{
    p->crc = crc_of(p->crc, data, n);
    p->ok = p->ok && os_write(p->file, data, n);
}

static void png_start(png_t *p, const char *kind, uint32_t size)
{
    uint8_t head[4];
    big32(head, size);
    p->ok = p->ok && os_write(p->file, head, 4);
    p->crc = ~0u;
    png_put(p, (const uint8_t *)kind, 4);
}

static void png_end(png_t *p)
{
    uint8_t tail[4];
    big32(tail, ~p->crc);
    p->ok = p->ok && os_write(p->file, tail, 4);
}

/* A picture of one bit for each pixel. Its data is one stored block: 34 KB at most. */
static bool write_png(const qr_t *q, const char *path)
{
    enum { ROW_MAX = 1 + 17 + 4 * VERSION_MAX + 2 * QUIET_ZONE };
    static const uint8_t sign[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    int side = q->size + 2 * QUIET_ZONE;
    uint32_t bytes = (uint32_t)side + 1, raw = bytes * (uint32_t)side * CODE_PIXELS;
    _Static_assert(CODE_PIXELS == 8, "a module is one byte of a row");
    _Static_assert(ROW_MAX * (ROW_MAX - 1) * 8 < 65536, "one stored block");
    png_t p = {os_open(path, OS_WRITE), 0, true};
    if (!p.file)
        return false;
    uint8_t head[13] = {0}, start[7] = {0x78, 0x01, 1}, end[4], row[ROW_MAX * CODE_PIXELS];
    p.ok = os_write(p.file, sign, sizeof sign);
    big32(head, (uint32_t)side * CODE_PIXELS);
    big32(head + 4, (uint32_t)side * CODE_PIXELS);
    head[8] = 1; /* Bit, grey. */
    png_start(&p, "IHDR", sizeof head);
    png_put(&p, head, sizeof head);
    png_end(&p);
    start[3] = (uint8_t)raw;
    start[4] = (uint8_t)(raw >> 8);
    start[5] = (uint8_t)~raw;
    start[6] = (uint8_t)(~raw >> 8);
    png_start(&p, "IDAT", (uint32_t)sizeof start + raw + 4);
    png_put(&p, start, sizeof start);
    uint32_t low = 1, high = 0; /* Adler-32. */
    for (int y = 0; y < side; y++) {
        for (int i = 0; i < CODE_PIXELS; i++) {
            uint8_t *to = row + (uint32_t)i * bytes;
            to[0] = 0; /* No filter. */
            for (int x = 0; x < side; x++) {
                int u = x - QUIET_ZONE, v = y - QUIET_ZONE;
                bool in = u >= 0 && v >= 0 && u < q->size && v < q->size;
                to[1 + x] = in && qr_dark(q, u, v) ? 0 : 0xff;
            }
        }
        for (uint32_t i = 0; i < bytes * CODE_PIXELS; i++) {
            low = (low + row[i]) % 65521;
            high = (high + low) % 65521;
        }
        png_put(&p, row, bytes * CODE_PIXELS);
    }
    big32(end, high << 16 | low);
    png_put(&p, end, 4);
    png_end(&p);
    png_start(&p, "IEND", 0);
    png_end(&p);
    return os_close(p.file) && p.ok;
}

/* --- Files --- */

/* A name that no file has yet: with the time, or with a number while the time is not known. */
static bool free_path(char out[64], const char *ending)
{
    os_time_t t;
    os_entry_t e;
    char stem[40];
    bool timed = os_time(&t);
    if (timed)
        snprintf(stem, sizeof stem, "%s-%04d%02d%02d-%02d%02d%02d", T(FILE_NAME), t.year, t.month,
                 t.day, t.hour, t.minute, t.second);
    else
        snprintf(stem, sizeof stem, "%s", T(FILE_NAME));
    for (int i = timed ? 0 : 1; i < 1000; i++) {
        if (i)
            snprintf(out, 64, "/sushi/%s-%d.%s", stem, i, ending);
        else
            snprintf(out, 64, "/sushi/%s.%s", stem, ending);
        if (!os_look(out, &e))
            return os_error() == OS_NOT_FOUND;
    }
    return false;
}

static int says_why(os_error_t why)
{
    return why == OS_NO_CARD ? TEXT_SAYS_NO_CARD : why == OS_FULL ? TEXT_SAYS_FULL : TEXT_SAYS_NOT_SAVED;
}

/* The result, or the code when `picture`. */
static void save_file(app_t *a, bool picture)
{
    char path[64];
    int row = picture ? BY_CODE : BY_CARD;
    const char *ending = picture ? "png" : op_text(a->result, (size_t)a->out) ? "txt" : "bin";
    bool ok = make_folder("/sushi") && free_path(path, ending);
    if (ok && !(picture ? write_png(code_of(a), path)
                        : write_whole(path, NULL, 0, a->result, (size_t)a->out))) {
        a->says[row] = says_why(os_error());
        os_remove(path); /* What is left is an empty file. */
        return;
    }
    if (!ok) {
        a->says[row] = says_why(os_error());
        return;
    }
    a->says[row] = TEXT_SAVED;
    copy_text(a->wrote[!picture], sizeof a->wrote[0], last_part(path));
}

/* --- The menu --- */

/* Why a row cannot be used, or 0. */
static int closed_row(app_t *a, int row)
{
    int level;
    bool text = op_text(a->result, (size_t)a->out);
    if (row == BY_RECIPE)
        return a->steps ? 0 : TEXT_SAYS_NO_STEPS;
    if (!a->out) /* Packed nothing, unpacked. */
        return TEXT_SAYS_EMPTY;
    if (row == BY_CARD)
        return 0;
    if (!text) /* Beside the longer name there is room for one word. */
        return row == BY_CODE ? TEXT_SAYS_NO_TEXT : TEXT_FACT_BYTES;
    return row == BY_CODE && !code_version(a->result, a->out, &level) ? TEXT_SAYS_TOO_LONG : 0;
}

static void open_serve(app_t *a)
{
    a->menu = 0;
    go(a, AT_SERVE);
}

/* A name that is too wide keeps its last part: "…-140508.txt", or "140508.txt" alone. */
static const char *tail_of(char *t, size_t cap, const char *name, int room)
{
    const char *dash = strrchr(name, '-');
    if (width(name, Caption) <= room || !dash)
        return name;
    snprintf(t, cap, "…%s", dash);
    return width(t, Caption) <= room ? t : dash + 1;
}

static int64_t draw_serve(app_t *a, gfx_surface_t *s)
{
    static const uint16_t names[WAYS] = {TEXT_BY_CODE, TEXT_BY_COMPUTER, TEXT_BY_CARD,
                                         TEXT_BY_RECIPE};
    /* Afterwards each row still says what it is. */
    static const uint16_t done[WAYS] = {TEXT_BY_CODE, TEXT_TYPED_THERE, TEXT_SAVED_THERE,
                                        TEXT_RECIPE_KEPT};
    static const uint16_t subs[WAYS] = {TEXT_BY_CODE_SUB, TEXT_BY_COMPUTER_SUB, 0, 0};
    clear(s, SALMON);
    if (pieces(a))
        board(a, s, false);
    else
        wood(s);
    for (int i = 0; i < WAYS; i++) {
        bool on = i == a->menu;
        int y = 37 + i * 24, why = closed_row(a, i);
        const char *name = T0(names[i]), *right = subs[i] ? T0(subs[i]) : "";
        if (i == BY_CARD)
            right = "/sushi";
        if (why)
            right = T0(why);
        else if (a->says[i] == TEXT_SAVED) {
            name = T0(done[i]);
            right = i == BY_RECIPE ? a->field : a->wrote[i == BY_CARD];
        } else if (a->says[i] == TEXT_TYPED) {
            name = T0(done[i]);
            right = "";
        } else if (a->says[i])
            right = T0(a->says[i]);
        if (on)
            box(s, 5, y - 1, 230, 24, 9, INK);
        unsigned c = on ? (why ? 0x8d8696 : WHITE) : why ? 0xb4573a : INK;
        int w = fit(16, y + 16, name, on ? RowB : Row, c, 208);
        char tail[NAME_MAX_ + 4];
        if (a->says[i] == TEXT_SAVED && i != BY_RECIPE) /* The end tells one file from another. */
            right = tail_of(tail, sizeof tail, right, 203 - w);
        label(s, 224, y + 16, right, Caption, on ? STICK : why ? FADED : BROWN, GFX_RIGHT,
              203 - w);
    }
    return OS_NEVER;
}

/* The text of the result in short lines, for the narrow place beside the code. */
static int64_t draw_code(app_t *a, gfx_surface_t *s)
{
    const qr_t *q = code_of(a);
    int m = q->size, z = 135 / (m + 2 * SCREEN_ZONE), side = z * m;
    int x = 240 - SCREEN_ZONE * z - side, y = (135 - side) / 2, edge = x - SCREEN_ZONE * z;
    clear(s, WHITE);
    for (int j = 0; j < m; j++)
        for (int i = 0; i < m;) {
            int run = 0;
            while (i + run < m && qr_dark(q, i + run, j))
                run++;
            if (run)
                fill(s, x + i * z, y + j * z, run * z, z, 0);
            i += run + !run;
        }
    fill(s, 0, 0, edge, 135, SALMON);
    int all = pieces(a), shown = (edge - 8) / 30;
    for (int i = 0; i < all && i < shown; i++) {
        int k = i - (a->sum != NO_OP);
        if (i == shown - 1 && all > shown) {
            char more[16];
            snprintf(more, sizeof more, "+%d", all - i);
            maki(s, 20 + i * 30, 22, 13, 0xe9e2d3, INK, more, false);
        } else
            piece(s, 20 + i * 30, 22, 13, k < 0 ? a->sum : a->step[k].op, k >= 0 && a->step[k].off);
    }
    const char *p = (const char *)a->result, *end = p + a->out;
    int wide = (edge - 16) / 8, line_y = all ? 58 : 26;
    while (p < end && line_y < 118) {
        const char *from = p;
        for (int k = 0; p < end && k < wide && *p != '\n'; k++)
            gfx_utf8(&p, end);
        gfx_text(s, 10, line_y, from, (size_t)(p - from),
                 &(gfx_style_t){os_font(Mono), GFX_LEFT, 0, ink(INK)});
        if (p < end && *p == '\n')
            p++;
        line_y += 16;
    }
    int said = a->says[BY_CODE];
    const char *foot = said == TEXT_SAVED ? T(SAVED) : said ? T0(said) : T(ENTER_SAVES);
    fit(10, 128, foot, said ? CaptionB : Caption, INK, edge - 14);
    return OS_NEVER;
}

/* --- A name for the recipe --- */

static void open_name(app_t *a)
{
    a->field[0] = 0;
    a->unread = !read_recipes(a);
    if (a->examples) /* They give way to the owner's first recipe. */
        a->used = 0;
    find_recipes(a);
    go(a, AT_NAME);
}

/* The place of the recipe with the typed name, or -1. */
static int same_name(const app_t *a)
{
    step_t step[STEPS_MAX];
    size_t n = strlen(a->field);
    for (int at = 0, name, next; at < a->used; at = next)
        if (recipe_line(a, at, step, &name, &next) > 0 && (size_t)name == n &&
            !memcmp(a->work + at, a->field, n))
            return at;
    return -1;
}

static void save_recipe(app_t *a)
{
    char line[HEAD_MAX + NAME_MAX_];
    int n = snprintf(line, sizeof line, "%s\t", a->field), at;
    n += (int)recipe_write(a->step, a->steps, line + n, sizeof line - (size_t)n - 1);
    line[n++] = '\n';
    while ((at = same_name(a)) >= 0)
        cut_line(a, at);
    bool gap = a->used && a->work[a->used - 1] != '\n';
    if (a->unread || a->used + gap + n > TEXT_ROOM)
        a->says[BY_RECIPE] = os_error() == OS_NO_CARD ? TEXT_SAYS_NO_CARD : TEXT_SAYS_FULL_FILE;
    else {
        if (gap)
            a->work[a->used++] = '\n';
        memcpy(a->work + a->used, line, (size_t)n);
        a->used += n;
        os_error_t why = write_recipes(a);
        a->says[BY_RECIPE] = why == OS_OK ? TEXT_SAVED : says_why(why);
    }
    go(a, AT_SERVE);
}

static int64_t draw_name(app_t *a, gfx_surface_t *s)
{
    clear(s, SALMON);
    fill(s, 0, 0, 240, 44, INK);
    const char *t = a->field;
    if (*t) {
        while (*t && width(t, Medium) > 204)
            t = next_char(t);
        fill(s, 14 + fit(12, 27, t, Medium, WHITE, 208), 12, 2, 19, STICK);
    } else {
        fill(s, 12, 12, 2, 19, STICK);
        L(18, 27, T(NAME_FIELD), Medium, 0x8d8696);
    }
    int x = 120 - (a->steps - 1) * 16;
    for (int i = 0; i < a->steps; i++)
        piece(s, x + i * 32, 74, 14, a->step[i].op, a->step[i].off);
    if (a->asking)
        draw_question(a, s, 100, T(REPLACE_ASK), T(REPLACE));
    else
        C(120, 118, T(NAME_HINT), Small, INK);
    return OS_NEVER;
}

static void name_key(app_t *a, const os_key_t *k)
{
    if (a->asking) {
        if (answered(a, k->code)) {
            if (a->yes)
                save_recipe(a);
            else
                go(a, AT_NAME);
        }
    } else if (k->code == OS_KEY_ESC) {
        go(a, AT_SERVE);
    } else if (k->code == OS_KEY_ENTER) {
        size_t n = strlen(a->field);
        while (n && a->field[n - 1] == ' ')
            a->field[--n] = 0;
        if (!n)
            return;
        if (same_name(a) >= 0) {
            ask(a);
            os_typing(false); /* Left and Right without Fn. */
        } else
            save_recipe(a);
    } else
        edit(a->field, 32, k, false);
}
