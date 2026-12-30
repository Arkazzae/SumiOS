/* Sushi takes data apart one bite at a time: it says what a text probably is, unpacks it step by
 * step, and serves the result as a QR code, a file or typed into a computer.
 *
 * state.h   what is remembered, and the shared buffers
 * look.h    maki, chopsticks, board, plate and belt
 * words.h   names and results in the owner's language
 * session.h the data with its steps, and the history on the card
 * belt.h    the operations, Caesar's shifts and what is made out of nothing
 * files.h   the card's folders, large files and what a computer sends
 * lists.h   the history and the recipes
 * serve.h   the QR code, files and saving a recipe
 * typing.h  the keyboard for a computer
 *
 * The operations are in ops.h and know nothing of screens. */
#include "typing.h"

enum { ROW_MAKE = 1, ROW_HISTORY, ROW_FILE, ROW_RECIPES, ROW_COMPUTER, START_ROWS = 5 };
enum { SIGNS = 27 }; /* On a line of the plate. */

/* --- Text of the data --- */

/* Breaks after `SIGNS` characters. Returns the lines there are, and draws `lines` from `first`. The
 * byte at `bad` is marked. */
static int dump(gfx_surface_t *s, const uint8_t *p, int n, bool hex, int y, int lines, int first,
                unsigned col, int bad)
{
    int l = 0;
    if (hex) {
        for (int i = first * 8; s && i < n && i < (first + lines) * 8; i += 8) {
            char t[40];
            int k = 0, line_y = y + (i / 8 - first) * 16;
            for (int j = i; j < i + 8 && j < n; j++)
                k += snprintf(t + k, sizeof t - (size_t)k, "%02x ", p[j]);
            if (bad >= i && bad < i + 8)
                box(s, 13 + 24 * (bad - i) - 2, line_y - 12, 20, 16, 3, BAD);
            L(13, line_y, t, Mono, col);
            if (bad >= i && bad < i + 8) {
                t[3 * (bad - i) + 2] = 0;
                L(13 + 24 * (bad - i), line_y, t + 3 * (bad - i), Mono, WHITE);
            }
        }
        return (n + 7) / 8;
    }
    const gfx_style_t st = {os_font(Mono), GFX_LEFT, 0, ink(col)};
    const char *c = (const char *)p, *end = c + n;
    while (c < end) {
        const char *from = c, *mark = NULL;
        int k = 0, mark_at = 0;
        for (; c < end && k < SIGNS && *c != '\n'; k++) {
            if (c - (const char *)p <= bad) {
                mark = c;
                mark_at = k;
            }
            gfx_utf8(&c, end);
        }
        if (s && l >= first && l < first + lines) {
            int line_y = y + (l - first) * 16;
            size_t size = (size_t)(c - from) - (c > from && c[-1] == '\r');
            bool here = bad >= from - (const char *)p && bad < c - (const char *)p && mark;
            if (here)
                box(s, 13 + 8 * mark_at - 1, line_y - 12, 10, 16, 3, BAD);
            gfx_text(s, 13, line_y, from, size, &st);
            if (here) {
                const char *after = mark;
                gfx_utf8(&after, end);
                if (*mark > ' ')
                    gfx_text(s, 13 + 8 * mark_at, line_y, mark, (size_t)(after - mark),
                             &(gfx_style_t){os_font(Mono), GFX_LEFT, 0, ink(WHITE)});
            }
        }
        if (c < end && *c == '\n')
            c++;
        l++;
    }
    return l;
}

/* The line on which byte `at` is. */
static int line_of(const uint8_t *p, int at)
{
    return at > 0 ? dump(NULL, p, at + 1, false, 0, 0, 0, 0, -1) - 1 : 0;
}

/* The data on a plate from `y`: large when it is short, else with a bar for the rest. */
static void draw_value(app_t *a, gfx_surface_t *s, const uint8_t *p, int n, int op, int y, int h)
{
    char words[320];
    bool hex = a->hex || !op_text(p, (size_t)n);
    size_t k = hex ? 0 : facts(op, p, (size_t)n, words, sizeof words);
    if (k) {
        p = (const uint8_t *)words;
        n = (int)k;
    }
    int lines = (h - 6) / 16;
    a->lines = lines;
    if (!n) {
        C(120, y + h / 2 + 5, T(NOTHING), Small, SOFT);
        return;
    }
    if (!hex && n < 80 && !memchr(p, '\n', (size_t)n)) {
        char t[80];
        memcpy(t, p, (size_t)n);
        t[n] = 0;
        if (width(t, Title) < 212) {
            C(120, y + h / 2 + 7, t, Title, INK);
            return;
        }
    }
    int all = dump(NULL, p, n, hex, 0, 0, 0, 0, -1), most = all > lines ? all - lines : 0;
    if (a->scroll > most)
        a->scroll = most;
    dump(s, p, n, hex, y + 15 + (h - 6 - lines * 16) / 2, lines, a->scroll, hex ? 0x7a2440 : INK, -1);
    scrollbar(s, 230.5, y + 8, h - 16, a->scroll, lines, all, 0xc9c2cc);
}

/* --- Screens --- */

static bool tall_tray(const app_t *a)
{
    return a->guessed || (a->waiting && a->steps);
}

static void draw_plus(gfx_surface_t *s, double x, double y, bool on, bool pale)
{
    maki(s, x, y + (on ? -2 : 0), 13, 0xe9e2d3, INK, "+", pale);
    if (on)
        hold_up(s, x, y - 2, 13);
}

/* The result shows what a token says, and nothing here has checked who wrote it. */
static bool from_token(const app_t *a)
{
    int last = last_op(a);
    if (a->broke >= 0 || (last != JWT && last != JSON && last != JSON_SMALL))
        return false;
    for (int i = 0; i < a->steps; i++)
        if (a->step[i].op == JWT && !a->step[i].off)
            return true;
    return false;
}

/* What to do next: a guess, any operation, and on a plate with a result, serving it. */
static void draw_tray(app_t *a, gfx_surface_t *s, bool field)
{
    int h = tall_tray(a) ? 44 : 34, top = 135 - h, cy = top + h / 2 + 1;
    int plus = field ? 216 : 184, serve = 217;
    bool full = full_board(a);
    char t[80], b[48];
    fill(s, 0, top, 240, h, INK);
    if (tall_tray(a)) {
        const step_t *st = a->guessed ? &a->guess : &a->step[a->broke < 0 ? a->steps - 1 : a->broke];
        bool on = a->act == 0 || a->waiting;
        double bob = on ? -2 : 0;
        named(t, sizeof t, st);
        piece(s, 27, cy + bob, 17, st->op, a->waiting && a->broke >= 0);
        if (on)
            hold_up(s, 27, cy + bob, 17);
        int room = a->waiting ? 170 : plus - 76;
        fit(57, top + 18, t, SmallB, on ? WHITE : PALE, room);
        fit(57, top + 35, a->waiting && a->broke >= 0 ? T(NO_FIT) : a->peek, Caption,
            on ? STICK : PALE, room);
        if (a->waiting)
            return;
    } else if (field) {
        fit(14, top + 22, T(CHOOSE_NEXT), Small, PALE, 180);
    } else {
        amount(b, sizeof b, (uint32_t)a->out);
        if (a->broke >= 0) {
            named(t, sizeof t, &a->step[a->broke]);
            copy_text(b, sizeof b, a->why == OP_TOO_LONG ? T(TOO_LONG_SHORT) : T(NO_FIT_SHORT));
        } else if (a->steps)
            named(t, sizeof t, &a->step[a->steps - 1]);
        else
            copy_text(t, sizeof t, a->sum != NO_OP ? op_name(a->sum) : *a->name ? a->name : T(DATA));
        if (full && a->act == 0)
            copy_text(b, sizeof b, T(SEVEN_STEPS));
        bool token = from_token(a) && !(full && a->act == 0);
        if (token)
            *b = 0;
        int w = width(b, Caption);
        int edge = a->act == 0 ? 154 : 163; /* The sticks take some room. */
        label(s, edge, top + 22, b, Caption,
              a->broke >= 0 || (full && a->act == 0) ? STICK : PALE, GFX_RIGHT, 150);
        if (token)
            fit(12, top + 22, T(SIGNATURE), Caption, STICK, edge - 14);
        else
            fit(12, top + 22, t, SmallB, WHITE, edge - 20 - w);
    }
    int at_plus = a->guessed ? 1 : 0;
    draw_plus(s, plus, cy, a->act == at_plus, full);
    if (field)
        return;
    bool on = a->act == at_plus + 1;
    double y = cy + (on ? -2 : 0);
    unsigned c = on ? INK : WHITE;
    box(s, serve - 13, y - 11, 26, 23, 6, on ? STICK : BELT);
    line(s, serve, y + 6, serve, y - 5, 2.4, c);
    line(s, serve - 5, y - 1, serve, y - 6, 2.4, c);
    line(s, serve + 5, y - 1, serve, y - 6, 2.4, c);
    if (on)
        hold_up(s, serve, y, 13);
}

/* The field, and the other ways to get data, three of the five on the screen. */
static int64_t draw_start(app_t *a, gfx_surface_t *s)
{
    static const uint16_t rows[START_ROWS] = {TEXT_MAKE, TEXT_HISTORY_ROW, TEXT_FILE_ROW,
                                              TEXT_RECIPES_ROW, TEXT_COMPUTER};
    const double x = 212, y = 88;
    bool recipe = a->waiting && a->steps;
    int title = recipe ? 52 : 36, top = recipe ? 61 : 51, high = recipe ? 24 : 27;
    clear(s, SALMON);
    circle(s, x - 6, y + 8, 58, DEEP);
    maki(s, x, y, 56, 0xffb199, INK, "", false);
    circle(s, x, y, 36, 0xffb199);
    box(s, x - 25, y - 24, 27, 26, 7, 0xff6a3d);
    box(s, x + 4, y - 21, 20, 24, 7, 0xffc93c);
    box(s, x - 18, y + 5, 21, 20, 7, 0x5bb450);
    box(s, x + 6, y + 6, 20, 18, 7, 0xd5203f);
    for (int i = 0; i < 3; i++)
        line(s, x - 21, y - 14 + i * 7, x - 3, y - 18 + i * 7, 1.8, 0xffa98c);
    if (recipe) {
        a->moved = a->now - 1000000;
        board(a, s, false);
    }
    if (!a->menu)
        fill(s, 12, title - 18, 2, 23, INK);
    os_font_t big = recipe && width(T(WHAT_IS_IT), Title) > 138 ? Medium : Title;
    fit(18, title, T(WHAT_IS_IT), big, a->menu ? 0x7c3420 : INK, recipe ? 142 : 170);
    int first = a->menu <= VISIBLE ? 0 : a->menu - VISIBLE;
    for (int i = first; i < first + VISIBLE; i++) {
        bool on = a->menu == i + 1;
        const char *t = T0(rows[i]);
        int row_y = top + (i - first) * high;
        if (on)
            box(s, 6, row_y, width(t, RowB) + 26, high - 2, 9, INK);
        L(18, row_y + high / 2 + 4, t, on ? RowB : Row, on ? WHITE : INK);
    }
    scrollbar(s, 1.5, top + 2, high * VISIBLE - 6, first, VISIBLE, START_ROWS, 0xc9532f);
    return OS_NEVER;
}

static int64_t draw_type(app_t *a, gfx_surface_t *s)
{
    bool recipe = a->waiting && a->steps;
    int top = recipe ? 34 : 6, h = (recipe ? 50 : tall_tray(a) ? 80 : 88), lines = recipe ? 2 : 5;
    clear(s, SALMON);
    if (recipe) {
        a->moved = a->now - 1000000;
        board(a, s, false);
    }
    plate(s, top, h);
    int all = dump(NULL, a->data, a->n, false, 0, 0, 0, 0, -1);
    int first = all > lines ? all - lines : 0;
    int y = top + (recipe ? 20 : 18);
    dump(s, a->data, a->n, false, y, lines, first, INK, -1);
    /* The cursor stands behind the last character. */
    const char *c = (const char *)a->data, *end = c + a->n;
    int column = 0, row = 0;
    while (c < end) {
        if (gfx_utf8(&c, end) == '\n') {
            column = 0;
            row++;
            continue;
        }
        if (column == SIGNS) {
            column = 0;
            row++;
        }
        column++;
    }
    fill(s, 13 + column * 8, y - 12 + (row - first) * 16, 2, 15, DEEP);
    draw_tray(a, s, true);
    return OS_NEVER;
}

static int64_t draw_result(app_t *a, gfx_surface_t *s)
{
    int top = 5, h = (tall_tray(a) ? 91 : 101) - 8;
    clear(s, SALMON);
    if (pieces(a)) {
        top = 34;
        h -= 29;
    }
    plate(s, top, h);
    draw_value(a, s, a->result, a->out, last_op(a), top, h);
    draw_tray(a, s, false);
    if (pieces(a))
        board(a, s, false);
    return idle(a) ? OS_NEVER : a->now;
}

static int64_t draw_steps(app_t *a, gfx_surface_t *s)
{
    const step_t *st = &a->step[a->at];
    char t[80], b[48];
    clear(s, SALMON);
    board(a, s, true);
    plate(s, 36, 62);
    draw_value(a, s, a->result, a->out, a->broke >= 0 ? NO_OP : last_op(a), 36, 62);
    fill(s, 0, 105, 240, 30, INK);
    named(t, sizeof t, st);
    text_step_of(os_language(), b, sizeof b, a->at + 1, a->steps);
    const char *how = st->off                   ? T(STEP_OFF)
                      : a->broke < 0            ? b
                      : a->why == OP_TOO_LONG   ? T(TOO_LONG_SHORT)
                                                : T(NO_FIT_SHORT);
    int w = R(228, 125, how, Caption, how == b ? PALE : STICK);
    fit(12, 125, t, SmallB, WHITE, 208 - w);
    return OS_NEVER;
}

/* What the key makes of the data, as it is typed. */
static void try_key(app_t *a)
{
    a->bad = -1;
    a->why = *a->guess.key
                 ? op_run(&a->guess, a->result, (size_t)a->out, a->work, DATA_MAX, &a->bad)
                 : 0;
    a->scroll = 0;
}

static int64_t draw_key(app_t *a, gfx_surface_t *s)
{
    const char *k = a->guess.key;
    clear(s, SALMON);
    fill(s, 0, 0, 240, 44, INK);
    piece(s, 26, 21, 15.5, a->guess.op, false);
    hold_side(s, 26, 21, 15.5);
    if (*k) {
        while (*k && width(k, Medium) > 166)
            k = next_char(k);
        fill(s, 58 + fit(56, 27, k, Medium, WHITE, 172), 12, 2, 19, STICK);
    } else {
        fill(s, 56, 12, 2, 19, STICK);
        L(62, 27, T(KEY_FIELD), Medium, 0x8d8696);
    }
    plate(s, 52, 74);
    if (!*a->guess.key)
        draw_value(a, s, a->result, a->out, last_op(a), 52, 74);
    else if (a->why < 0)
        C(120, 94,
          a->why == OP_TOO_LONG ? T(RESULT_TOO_LONG)
          : a->guess.op == TO_VIGENERE || a->guess.op == FROM_VIGENERE ? T(KEY_LETTERS)
                                                                       : T(NO_FIT),
          Small, BAD);
    else
        draw_value(a, s, a->work, a->why, NO_OP, 52, 74);
    return OS_NEVER;
}

static const char *refusal(int op, char *t, size_t cap)
{
    static const struct {
        uint8_t op;
        const char *name;
    } kinds[] = {{FROM_BASE64, "Base64"}, {FROM_BASE32, "Base32"}, {FROM_HEX, "hex"},
                 {GUNZIP, "gzip"},        {JSON, "JSON"},          {JSON_SMALL, "JSON"},
                 {JWT, "JWT"}};
    static const struct {
        uint8_t op;
        uint16_t text;
    } others[] = {{FROM_BINARY, TEXT_NOT_BINARY}, {FROM_MORSE, TEXT_NOT_MORSE},
                  {TO_MORSE, TEXT_NOT_IN_MORSE},  {FROM_URL, TEXT_CUT_PERCENT},
                  {FROM_ESCAPES, TEXT_CUT_ESCAPE}, {DATE, TEXT_NOT_SECONDS},
                  {SECONDS, TEXT_NOT_DATE},       {BASES, TEXT_NOT_NUMBER},
                  {SUM, TEXT_NO_NUMBERS},         {SUBNET, TEXT_NOT_SUBNET},
                  {CHMOD, TEXT_NOT_CHMOD},        {LUHN, TEXT_NOT_DIGITS},
                  {LINKS, TEXT_NO_LINKS}};
    for (size_t i = 0; i < sizeof kinds / sizeof *kinds; i++)
        if (kinds[i].op == op)
            return text_not_a(os_language(), t, cap, kinds[i].name);
    for (size_t i = 0; i < sizeof others / sizeof *others; i++)
        if (others[i].op == op)
            return T0(others[i].text);
    return T(NO_FIT);
}

/* The piece falls apart, and the byte that did it is marked. */
static int64_t draw_broken(app_t *a, gfx_surface_t *s)
{
    static const int8_t bits[][2] = {{-26, 22}, {-14, 27}, {22, 20}, {28, 9}, {15, 27}, {27, -12}};
    const double x = 34, y = 104;
    bool hex = !op_text(a->result, (size_t)a->out);
    int bad = a->why == OP_REFUSED && a->bad < a->out ? a->bad : -1;
    int all = dump(NULL, a->result, a->out, hex, 0, 0, 0, 0, -1);
    int first = (bad < 0 ? 0 : hex ? bad / 8 : line_of(a->result, bad)) - 1;
    first = first > all - 3 ? all - 3 : first;
    clear(s, SALMON);
    plate(s, 6, 58);
    dump(s, a->result, a->out, hex, 25, 3, first < 0 ? 0 : first, hex ? 0x7a2440 : INK, bad);
    fill(s, 0, 73, 240, 62, INK);
    maki(s, x, y, 21, fillings[op_info[a->guess.op].kind], INK, "", false);
    line(s, x + 6, y - 24, x - 3, y - 6, 5, INK);
    line(s, x - 3, y - 6, x + 5, y + 3, 5, INK);
    line(s, x + 5, y + 3, x - 4, y + 25, 5, INK);
    for (int i = 0; i < 6; i++)
        line(s, x + bits[i][0], y + bits[i][1], x + bits[i][0] + 3, y + bits[i][1] - 1, 2.6, RICE);
    char t[80], sign[32];
    if (a->why == OP_TOO_LONG) {
        fit(72, 99, T(RESULT_TOO_LONG), Row, WHITE, 162);
        fit(72, 119, T(RESULT_LIMIT), Small, STICK, 162);
        return OS_NEVER;
    }
    const char *why = refusal(a->guess.op, t, sizeof t);
    fit(72, bad < 0 ? 109 : 99, why, Row, WHITE, 162);
    if (bad < 0)
        return OS_NEVER;
    if (hex)
        snprintf(sign, sizeof sign, "0x%02x", a->result[bad]);
    else
        sign_text(sign, sizeof sign, a->result, a->out, bad);
    text_at_place(os_language(), t, sizeof t, sign, sign_place(a->result, a->out, bad));
    fit(72, 119, t, Small, STICK, 162);
    return OS_NEVER;
}

static int64_t draw_screen(app_t *a, gfx_surface_t *s)
{
    switch (a->screen) {
    case AT_TYPE:
        return draw_type(a, s);
    case AT_VALUE:
        return draw_result(a, s);
    case AT_STEPS:
        return draw_steps(a, s);
    case AT_BELT:
        return draw_belt(a, s);
    case AT_SHIFT:
        return draw_shifts(a, s);
    case AT_KEY:
        return draw_key(a, s);
    case AT_BROKEN:
        return draw_broken(a, s);
    case AT_MAKE:
        return draw_makes(a, s);
    case AT_SERVE:
        return draw_serve(a, s);
    case AT_CODE:
        return draw_code(a, s);
    case AT_NAME:
        return draw_name(a, s);
    case AT_COMPUTER:
        return draw_typing(a, s);
    case AT_FILES:
        return draw_files(a, s);
    case AT_CUT:
        return draw_cut(a, s);
    case AT_NOTE:
        return draw_note(a, s);
    case AT_HISTORY:
        return draw_history(a, s);
    case AT_RECIPES:
        return draw_recipes(a, s);
    case AT_INBOX:
        return draw_inbox(a, s);
    default:
        return draw_start(a, s);
    }
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    app_t *a = app;
    a->now = now;
    return finish_leaving(a, draw_screen(a, s));
}

/* --- Keys --- */

static void type_key(app_t *a, const os_key_t *k)
{
    char t[3];
    size_t n = os_key_text(k, t);
    if (k->code == OS_KEY_BACKSPACE) {
        while (a->n && (a->data[--a->n] & 0xc0) == 0x80)
            ;
        if (!a->n) { /* The recipe on the board stays. */
            forget_data(a);
            cook(a);
            go(a, AT_START);
            return;
        }
    } else if (n && a->n + (int)n <= DATA_MAX) {
        memcpy(a->data + a->n, t, n);
        a->n += (int)n;
    } else
        return;
    a->changed = true;
    cook(a);
}

static void start_key(app_t *a, const os_key_t *k)
{
    if (k->code == OS_KEY_UP || k->code == OS_KEY_DOWN) {
        int to = a->menu + arrow(k->code);
        a->menu = to < 0 ? 0 : to > START_ROWS ? START_ROWS : to;
        return;
    }
    if (k->code == OS_KEY_ENTER) {
        switch (a->menu) {
        case ROW_MAKE:
            open_makes(a);
            break;
        case ROW_HISTORY:
            open_history(a);
            break;
        case ROW_FILE:
            open_folder(a);
            break;
        case ROW_RECIPES:
            open_recipes(a);
            break;
        case ROW_COMPUTER:
            a->inbox = 0;
            a->since = a->now - LOOK_EVERY;
            go(a, AT_INBOX);
        }
        return;
    }
    char t[3];
    if (!os_key_text(k, t))
        return;
    a->menu = 0;
    go(a, AT_TYPE);
    type_key(a, k);
}

static void show_step(app_t *a)
{
    a->scroll = 0;
    a->hex = false;
    bake(a, a->at + 1);
}

static void value_key(app_t *a, const os_key_t *k)
{
    unsigned c = k->code;
    int last = a->guessed ? 2 : 1, page = k->held & OS_FN ? a->lines : 1;
    char t[4] = "";
    size_t n = os_key_text(k, t);
    if (c == OS_KEY_LEFT || c == OS_KEY_RIGHT) {
        int to = a->act + arrow(c);
        a->act = (uint8_t)(to < 0 ? 0 : to > last ? last : to);
    } else if (c == OS_KEY_DOWN) {
        a->scroll += page;
    } else if (c == OS_KEY_UP) {
        if (a->scroll)
            a->scroll = a->scroll > page ? a->scroll - page : 0;
        else if (a->steps) {
            a->at = (uint8_t)(a->steps - 1);
            go(a, AT_STEPS);
            show_step(a);
        }
    } else if (c == ' ') {
        a->hex = !a->hex;
        a->scroll = 0;
    } else if (c == OS_KEY_BACKSPACE) {
        if (a->steps) {
            a->steps--;
            a->changed = true;
            a->moved = a->now - 1000000;
            memset(a->says, 0, sizeof a->says);
            cook(a);
        }
        if (!a->steps && !a->loaded)
            go(a, AT_TYPE);
    } else if (c == OS_KEY_ENTER && a->guessed && !a->act) {
        take(a, a->guess.op, true);
    } else if (c == OS_KEY_ENTER && a->act == last) {
        open_serve(a);
    } else if ((c == OS_KEY_ENTER || c == OS_KEY_TAB || n) && a->broke < 0) {
        if (full_board(a))
            a->act = 0; /* The tray says why there is no more. */
        else
            open_belt(a, c == OS_KEY_ENTER || c == OS_KEY_TAB ? "" : t);
    }
}

static void steps_key(app_t *a, unsigned c)
{
    if (c == OS_KEY_LEFT || c == OS_KEY_RIGHT) {
        int to = a->at + arrow(c);
        a->at = (uint8_t)(to < 0 ? 0 : to >= a->steps ? a->steps - 1 : to);
        show_step(a);
    } else if (c == ' ') {
        a->step[a->at].off = !a->step[a->at].off;
        a->changed = true;
        show_step(a);
    } else if (c == OS_KEY_BACKSPACE) {
        memmove(a->step + a->at, a->step + a->at + 1,
                (size_t)(a->steps - a->at - 1) * sizeof(step_t));
        a->changed = true;
        if (!--a->steps) {
            cook(a);
            go(a, a->loaded ? AT_VALUE : AT_TYPE);
            return;
        }
        if (a->at >= a->steps)
            a->at = (uint8_t)(a->steps - 1);
        show_step(a);
    } else if (c == OS_KEY_DOWN || c == OS_KEY_ENTER || c == OS_KEY_ESC) {
        a->moved = a->now - 1000000;
        memset(a->says, 0, sizeof a->says);
        cook(a);
        go(a, AT_VALUE);
    }
}

static void serve_key(app_t *a, unsigned c)
{
    if (c == OS_KEY_UP || c == OS_KEY_DOWN) {
        a->menu = step(a->menu, arrow(c), WAYS);
    } else if (c == OS_KEY_ESC || c == OS_KEY_BACKSPACE) {
        go(a, AT_VALUE);
    } else if (c == OS_KEY_ENTER && !closed_row(a, a->menu)) {
        if (a->menu != BY_COMPUTER) {
            a->served = a->changed = true;
            keep(a);
        }
        if (a->menu == BY_CODE) {
            if (make_code(a))
                go(a, AT_CODE);
        } else if (a->menu == BY_CARD)
            save_file(a, false);
        else if (a->menu == BY_COMPUTER)
            open_typing(a);
        else
            open_name(a);
    }
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    app_t *a = app;
    os_key_t meant = *k;
    a->now = now;
    if (a->screen == AT_START || a->screen == AT_VALUE || a->screen == AT_BELT)
        meant = list_key_of(k);
    k = &meant;
    unsigned c = k->code;
    bool field = a->screen == AT_TYPE || a->screen == AT_BELT || a->screen == AT_KEY ||
                 a->screen == AT_NAME;
    if (k->kind == OS_RELEASE)
        return true;
    /* A key that is held repeats only where that helps: typing, deleting letters, moving. */
    if (k->kind == OS_REPEAT && c != OS_KEY_UP && c != OS_KEY_DOWN && c != OS_KEY_LEFT &&
        c != OS_KEY_RIGHT && (!field || c == OS_KEY_ENTER || c == OS_KEY_ESC || c == OS_KEY_TAB))
        return true;
    switch (a->screen) {
    case AT_START:
        if (c == OS_KEY_ESC && !a->steps)
            return false;
        if (c == OS_KEY_ESC)
            leave(a);
        else
            start_key(a, k);
        break;
    case AT_TYPE:
        if (c == OS_KEY_ESC)
            leave(a);
        else if (c == OS_KEY_ENTER && a->waiting && a->steps) {
            a->waiting = false;
            a->moved = a->now - 1000000;
            cook(a);
            go(a, AT_VALUE);
        } else if (c == OS_KEY_ENTER && a->guessed)
            take(a, a->guess.op, true);
        else if (c == OS_KEY_ENTER || (c == OS_KEY_TAB && !a->waiting))
            open_belt(a, "");
        else
            type_key(a, k);
        break;
    case AT_VALUE:
        if (c == OS_KEY_ESC)
            leave(a);
        else
            value_key(a, k);
        break;
    case AT_STEPS:
        steps_key(a, c);
        break;
    case AT_BELT:
        if (c == OS_KEY_ENTER) {
            finish_search(a);
            if (!a->rows)
                break;
            int op = a->row[a->pick];
            if (a->sums)
                take_large(a, op);
            else
                take(a, op, op_info[op].parameter != SHIFT);
        } else if (c == OS_KEY_ESC || (c == OS_KEY_BACKSPACE && !*a->filter)) {
            if (a->sums)
                leave_large(a);
            else
                to_data(a);
        } else
            belt_key(a, k);
        break;
    case AT_SHIFT:
        if (c == OS_KEY_ESC || c == OS_KEY_BACKSPACE)
            to_data(a);
        else
            shift_key(a, c);
        break;
    case AT_KEY:
        if (c == OS_KEY_ESC)
            to_data(a);
        else if (c == OS_KEY_ENTER) {
            step_t st = a->guess;
            if (*st.key && a->why >= 0)
                add(a, &st);
        } else if (edit(a->guess.key, sizeof a->guess.key, k, false))
            try_key(a);
        break;
    case AT_BROKEN:
        to_data(a);
        if (c != OS_KEY_ESC)
            open_belt(a, "");
        break;
    case AT_MAKE:
        if (c == OS_KEY_ESC || c == OS_KEY_BACKSPACE) {
            erase(a->work, sizeof(value_t) * MAKES);
            go(a, AT_START);
        } else
            make_key(a, c);
        break;
    case AT_SERVE:
        serve_key(a, c);
        break;
    case AT_CODE:
        if (c == OS_KEY_ENTER) {
            if (a->says[BY_CODE] != TEXT_SAVED)
                save_file(a, true);
        } else
            go(a, AT_SERVE);
        break;
    case AT_NAME:
        name_key(a, k);
        break;
    case AT_COMPUTER:
        typing_key(a, c);
        break;
    case AT_FILES:
        files_key(a, c);
        break;
    case AT_CUT:
        if (c == OS_KEY_ESC) {
            close_all(a);
            a->ordered = 0;
            open_belt(a, "");
        }
        break;
    case AT_NOTE:
        if (a->from == AT_FILES)
            open_folder(a);
        else
            go(a, AT_START);
        break;
    case AT_HISTORY:
        history_key(a, c);
        break;
    case AT_RECIPES:
        recipes_key(a, c);
        break;
    case AT_INBOX:
        if (c == OS_KEY_ESC || c == OS_KEY_BACKSPACE)
            go(a, AT_START);
        break;
    }
    return true;
}

static void open(void *app, int64_t now)
{
    app_t *a = app;
    a->now = now;
    a->moved = now - 1000000;
    a->unknown = -1;
    if (!os_load("folder", a->path, sizeof a->path) || a->path[0] != '/' ||
        !memchr(a->path, 0, sizeof a->path))
        strcpy(a->path, "/");
    if (os_load("sizes", a->size, sizeof a->size) != sizeof a->size)
        for (int i = 0; i < MAKES; i++)
            a->size[i] = make_info[i].usual;
    for (int i = 0; i < MAKES; i++) /* Sizes of another version. */
        if (a->size[i] >= sizeof make_info[i].sizes ||
            (a->size[i] && !make_info[i].sizes[a->size[i]]))
            a->size[i] = make_info[i].usual;
    forget_data(a);
    cook(a);
    go(a, AT_START);
}

static void close(void *app)
{
    app_t *a = app;
    if (a->screen == AT_COMPUTER || a->leaving) {
        let_go(a);
        os_hid(OS_HID_OFF);
    }
    close_all(a);
    keep(a);
    os_save("folder", a->path, strlen(a->path) + 1);
    os_save("sizes", a->size, sizeof a->size);
}

const os_app_t app_sushi = {SUMIOS_API, sizeof(app_t), open, close, key, draw};
