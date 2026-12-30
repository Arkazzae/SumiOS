/* The history and the owner's recipes: two lists with the pieces of each at the right. */
#pragma once
#include "files.h"

#define RECIPES "/sushi/recipes.txt"

enum {
    NUMBERS_MAX = 1536, /* Sessions in the list, more only if somebody put them there. */
    READ_AT = 6144,     /* In `work`: here a session is read for its row, */
    READ_ROOM = 2048,
    TEXT_ROOM = 7680, /* and here the places of the recipes begin, behind their text. */
    RECIPES_MAX = (DATA_MAX - TEXT_ROOM) / 2,
    WIPE_STEP = 8, /* Sessions removed for each picture. */
};

/* --- Rows --- */

/* A row 31 high. At most three pieces, and how many more there are. */
static void draw_bill(gfx_surface_t *s, int y, bool on, const char *name, const bill_t *b)
{
    int shown = b->steps > 3 ? 2 : b->steps, all = b->steps > 3 ? 3 : b->steps;
    row_ground(s, y, 31, on);
    fit(16, y + 20, name, on ? RowB : Row, on ? WHITE : INK, 208 - (all ? all * 27 + 4 : 0));
    for (int i = 0; i < shown; i++)
        piece(s, 220 - (all - 1 - i) * 27, y + 15.5, 12.5, b->op[i], b->off[i]);
    if (shown < all) {
        char more[16];
        snprintf(more, sizeof more, "+%d", b->steps - shown);
        maki(s, 220, y + 15.5, 12.5, 0xe9e2d3, INK, more, false);
    }
}

static void draw_question(app_t *a, gfx_surface_t *s, int y, const char *what, const char *yes)
{
    row_ground(s, y, 31, true);
    int w = choices(s, 226, y + 20, a->yes, T(KEEP), yes);
    fit(16, y + 20, what, RowB, WHITE, 206 - w);
}

/* The last row, of the text's own height. */
static void draw_all_row(app_t *a, gfx_surface_t *s, int y, bool on)
{
    if (on && a->asking) {
        draw_question(a, s, y, T(REMOVE_ALL_ASK), T(REMOVE));
        return;
    }
    row_ground(s, y, 31, on);
    fit(16, y + 20, T(REMOVE_ALL), Small, on ? STICK : BROWN, 208);
}

static void fill_bill(bill_t *b, const step_t *step, int steps)
{
    b->steps = (uint8_t)steps;
    for (int i = 0; i < steps; i++) {
        b->op[i] = step[i].op;
        b->off[i] = step[i].off;
    }
}

/* Left and Right choose the answer. True when the question is over. */
static bool answered(app_t *a, unsigned c)
{
    if (c == OS_KEY_LEFT || c == OS_KEY_RIGHT) {
        a->yes = c == OS_KEY_RIGHT;
        return false;
    }
    if (c == OS_KEY_ESC || c == OS_KEY_BACKSPACE)
        a->yes = false;
    else if (c != OS_KEY_ENTER)
        return false;
    a->asking = false;
    return true;
}

static void ask(app_t *a)
{
    a->asking = true;
    a->yes = false;
}

/* --- History --- */

static uint32_t *numbers(app_t *a)
{
    return (uint32_t *)(void *)a->work;
}

/* A session that was kept without a card goes to the card as soon as there is one. */
static void move_last(app_t *a)
{
    size_t n = os_load("last", a->work, LAST_MAX);
    char path[40];
    if (!n || n > LAST_MAX || !make_folder("/sushi") || !make_folder(HISTORY))
        return;
    session_path(path, next_number());
    if (write_whole(path, NULL, 0, a->work, n))
        os_forget("last");
    else
        os_remove(path);
}

static void open_history(app_t *a)
{
    uint32_t free_kb, total_kb;
    close_all(a);
    memset(a->bill, 0, sizeof a->bill);
    a->count = a->menu = a->first = 0;
    a->only_last = a->wiping = false;
    a->half = 0;
    a->since = a->now;
    go(a, AT_HISTORY);
    if (!os_space(&free_kb, &total_kb)) {
        a->only_last = true;
        a->count = os_load("last", a->work, LAST_MAX) > 0;
        numbers(a)[0] = 1;
        return;
    }
    move_last(a);
    a->folder = os_folder_open(HISTORY);
    a->reading = a->folder != NULL;
}

/* The newest is the first. */
static void add_number(app_t *a, uint32_t n)
{
    uint32_t *all = numbers(a);
    if (!n || (a->count == NUMBERS_MAX && n < all[a->count - 1]))
        return;
    int low = 0, high = a->count;
    while (low < high) {
        int middle = (low + high) / 2;
        if (all[middle] > n)
            low = middle + 1;
        else
            high = middle;
    }
    int kept = a->count < NUMBERS_MAX ? a->count : NUMBERS_MAX - 1;
    memmove(all + low + 1, all + low, (size_t)(kept - low) * sizeof *all);
    all[low] = n;
    a->count = kept + 1;
}

/* The card goes away while its list is open: the list is made anew. */
static void read_history(app_t *a)
{
    os_entry_t e;
    for (int i = 0; i < READ_STEP; i++) {
        if (!os_folder_next(a->folder, &e)) {
            bool gone = os_error() == OS_NO_CARD;
            close_all(a);
            if (gone)
                open_history(a);
            else if (a->half) {
                char path[40];
                session_path(path, a->half);
                bool missing = !os_look(path, &e);
                finish_swap(path);
                if (missing && os_look(path, &e))
                    add_number(a, a->half);
                a->half = 0;
            }
            return;
        }
        if (e.folder)
            continue;
        add_number(a, session_number(e.name));
        uint32_t half = numbered(e.name, ".new");
        a->half = half ? half : a->half;
    }
}

static size_t read_session(app_t *a, int i, char *to, size_t room)
{
    char path[40];
    if (a->only_last)
        return os_load("last", to, room);
    session_path(path, numbers(a)[i]);
    os_file_t *f = os_open(path, OS_READ);
    size_t n = f ? os_read(f, to, room) : 0;
    if (f)
        os_close(f);
    return n;
}

/* What the row of session `i` shows. */
static void read_bill(app_t *a, int i, bill_t *b)
{
    step_t step[STEPS_MAX];
    int steps = 0;
    char *text = (char *)a->work + READ_AT;
    size_t n = read_session(a, i, text, READ_ROOM);
    size_t at = session_read(text, n < READ_ROOM ? n : READ_ROOM, step, &steps);
    memset(b, 0, sizeof *b);
    b->id = numbers(a)[i];
    b->damaged = !at || at == n;
    if (b->damaged)
        return;
    fill_bill(b, step, steps);
    size_t size = n - at < PEEK * 2 ? n - at : (size_t)whole_characters((uint8_t *)text + at, PEEK * 2);
    glance(b->line, sizeof b->line, (uint8_t *)text + at, size);
    const char *end = memchr(text + at, '\n', size); /* The first line, if there is something in it. */
    if (end && end > text + at && op_text((uint8_t *)text + at, size))
        glance(b->line, sizeof b->line, (uint8_t *)text + at, (size_t)(end - text) - at);
}

static void open_session(app_t *a, int i)
{
    int steps = 0;
    uint32_t number = a->only_last ? 0 : numbers(a)[i];
    bool only_last = a->only_last;
    /* The buffer of the results is free here, and a whole session fits in two parts. */
    char *head = (char *)a->result, path[40];
    size_t n, at;
    if (only_last) {
        n = os_load("last", head, LAST_MAX);
        at = session_read(head, n, a->step, &steps);
        if (at && n > at)
            memcpy(a->data, head + at, n - at);
        n -= at;
    } else {
        session_path(path, number);
        os_file_t *f = os_open(path, OS_READ);
        n = f ? os_read(f, head, HEAD_MAX) : 0;
        at = session_read(head, n, a->step, &steps);
        n = 0;
        if (at && os_seek(f, (uint32_t)at)) {
            n = os_read(f, a->data, DATA_MAX);
            char more;
            if (os_read(f, &more, 1))
                at = 0;
        }
        if (f)
            os_close(f);
    }
    if (!at || !n) {
        if (a->bill[i % VISIBLE].id == number)
            a->bill[i % VISIBLE].damaged = true;
        return;
    }
    forget_data(a);
    a->n = (int)n;
    a->steps = (uint8_t)steps;
    taken(a, T(HISTORY_ROW));
    a->changed = only_last; /* It is there already. */
    a->number = number;
}

static void remove_session(app_t *a, int i)
{
    char path[40];
    if (a->only_last) {
        os_forget("last");
        a->count = 0;
        return;
    }
    session_path(path, numbers(a)[i]);
    if (!os_remove(path) && os_error() != OS_NOT_FOUND)
        return;
    memmove(numbers(a) + i, numbers(a) + i + 1, (size_t)(a->count - i - 1) * sizeof(uint32_t));
    a->count--;
    if (a->menu >= a->count && a->menu)
        a->menu--;
}

static void draw_bowl(gfx_surface_t *s, const char *title, const char *hint)
{
    dish(s, 176, 78, 36);
    beside(s, 78, BY_DISH, title, hint, INK, BROWN);
}

static int64_t draw_history(app_t *a, gfx_surface_t *s)
{
    if (a->reading)
        read_history(a);
    if (a->wiping) {
        for (int i = 0; i < WIPE_STEP && a->count; i++) {
            int was = a->count;
            remove_session(a, a->count - 1);
            if (a->count == was) { /* The card does not let it. */
                a->wiping = false;
                break;
            }
        }
        a->menu = 0;
        a->wiping &= a->count > 0;
    }
    clear(s, SALMON);
    bool slow = a->now - a->since >= UNSAID;
    heading(s, T(HISTORY_ROW), a->reading && slow ? T(READING) : "");
    if (a->reading)
        return a->now;
    if (!a->count) {
        if (a->only_last) {
            card_dish(s, 176, 78, 36, false);
            beside(s, 78, BY_DISH, T(NO_CARD), T(HISTORY_NEEDS_CARD), INK, BROWN);
        } else
            draw_bowl(s, T(HISTORY_EMPTY), T(HISTORY_EMPTY_HINT));
        return OS_NEVER;
    }
    int all = a->count + !a->only_last;
    a->first = first_row(a->menu, all, VISIBLE);
    bool loaded = false, more = a->wiping;
    for (int i = a->first; i < all && i < a->first + VISIBLE; i++) {
        int y = 34 + (i - a->first) * 33;
        bool on = i == a->menu;
        if (i == a->count) {
            draw_all_row(a, s, y, on);
            continue;
        }
        bill_t *b = &a->bill[i % VISIBLE];
        if (b->id != numbers(a)[i]) {
            if (loaded) {
                more = true;
                row_ground(s, y, 31, on);
                continue;
            }
            read_bill(a, i, b);
            loaded = true;
        }
        if (on && a->asking)
            draw_question(a, s, y, T(REMOVE_ASK), T(REMOVE));
        else
            draw_bill(s, y, on, b->damaged ? T(DAMAGED) : b->line, b);
    }
    scrollbar(s, 236, 36, 94, a->first, VISIBLE, all, NORI);
    return more ? a->now : OS_NEVER;
}

static void history_key(app_t *a, unsigned c)
{
    int all = a->count + (a->count && !a->only_last);
    if (a->wiping)
        return;
    if (a->asking) {
        if (!answered(a, c) || !a->yes)
            return;
        if (a->menu == a->count)
            a->wiping = true;
        else
            remove_session(a, a->menu);
    } else if (c == OS_KEY_ESC) {
        close_all(a);
        a->menu = 0;
        go(a, AT_START);
    } else if (a->reading || !a->count) {
        return;
    } else if (c == OS_KEY_UP || c == OS_KEY_DOWN) {
        a->menu = step(a->menu, arrow(c), all);
    } else if (c == OS_KEY_BACKSPACE || (c == OS_KEY_ENTER && a->menu == a->count)) {
        ask(a);
    } else if (c == OS_KEY_ENTER) {
        open_session(a, a->menu);
    }
}

/* --- Recipes --- */

static uint16_t *recipe_at(app_t *a)
{
    return (uint16_t *)(void *)(a->work + TEXT_ROOM);
}

/* The recipe in the line at `at`. Gives its name's length and where the next line begins. */
static int recipe_line(const app_t *a, int at, step_t *step, int *name, int *next)
{
    const char *p = (const char *)a->work + at;
    const char *end = memchr(p, '\n', (size_t)(a->used - at));
    int n = (int)((end ? end : (const char *)a->work + a->used) - p);
    *next = at + n + (end != NULL);
    if (n && p[n - 1] == '\r')
        n--;
    const char *tab = memchr(p, '\t', (size_t)n);
    *name = tab ? (int)(tab - p) : 0;
    if (!*name || !valid_utf8(p, (size_t)*name))
        return -1;
    return recipe_read(tab + 1, (size_t)(n - *name - 1), step);
}

/* The places of the lines without a mistake. The others stay in the file. */
static void find_recipes(app_t *a)
{
    step_t step[STEPS_MAX];
    int at = a->used >= 3 && !memcmp(a->work, "\xef\xbb\xbf", 3) ? 3 : 0, name, next;
    a->count = 0;
    for (; at < a->used && a->count < RECIPES_MAX; at = next)
        if (recipe_line(a, at, step, &name, &next) > 0)
            recipe_at(a)[a->count++] = (uint16_t)at;
}

/* Reads the file into `work`. Without one there are three examples. False when it is too long. */
static bool read_recipes(app_t *a)
{
    os_entry_t e;
    a->used = 0;
    a->examples = false;
    finish_swap(RECIPES);
    if (!os_look(RECIPES, &e)) {
        a->examples = true;
        a->used = snprintf((char *)a->work, TEXT_ROOM,
                           "%s\tfrom-base64 gunzip json\n%s\tjwt json\n%s\tsha256 upper\n",
                           T(EXAMPLE_DUMP), T(EXAMPLE_TOKEN), T(EXAMPLE_SUM));
        return true;
    }
    os_file_t *f = os_open(RECIPES, OS_READ);
    if (!f)
        return false;
    a->used = (int)os_read(f, a->work, TEXT_ROOM);
    bool ok = os_error() == OS_OK;
    os_close(f);
    return ok && e.size <= TEXT_ROOM && (uint32_t)a->used == e.size;
}

static os_error_t write_recipes(app_t *a)
{
    return make_folder("/sushi") ? replace_whole(RECIPES, NULL, 0, a->work, (size_t)a->used) : os_error();
}

static void open_recipes(app_t *a)
{
    close_all(a);
    a->menu = a->first = 0;
    a->unread = !read_recipes(a);
    find_recipes(a);
    go(a, AT_RECIPES);
}

static void cut_line(app_t *a, int at)
{
    step_t step[STEPS_MAX];
    int name, next;
    recipe_line(a, at, step, &name, &next);
    memmove(a->work + at, a->work + next, (size_t)(a->used - next));
    a->used -= next - at;
}

static int64_t draw_recipes(app_t *a, gfx_surface_t *s)
{
    clear(s, SALMON);
    heading(s, T(RECIPES_ROW), a->unread ? T(NOT_ALL) : a->says[3] ? T0(a->says[3]) : "");
    if (!a->count) {
        draw_bowl(s, T(RECIPES_EMPTY), T(RECIPES_EMPTY_HINT));
        return OS_NEVER;
    }
    a->first = first_row(a->menu, a->count, VISIBLE);
    for (int i = a->first; i < a->count && i < a->first + VISIBLE; i++) {
        step_t step[STEPS_MAX];
        bill_t b;
        char name[NAME_MAX_ * 2];
        int n, next, at = recipe_at(a)[i], y = 34 + (i - a->first) * 33;
        fill_bill(&b, step, recipe_line(a, at, step, &n, &next));
        snprintf(name, sizeof name, "%.*s", n, (const char *)a->work + at);
        if (i == a->menu && a->asking)
            draw_question(a, s, y, T(REMOVE_ASK), T(REMOVE));
        else
            draw_bill(s, y, i == a->menu, name, &b);
    }
    scrollbar(s, 236, 36, 94, a->first, VISIBLE, a->count, NORI);
    return OS_NEVER;
}

static void recipes_key(app_t *a, unsigned c)
{
    int name, next;
    a->says[3] = 0;
    if (a->asking) {
        if (!answered(a, c) || !a->yes)
            return;
        cut_line(a, recipe_at(a)[a->menu]);
        os_error_t why = write_recipes(a);
        int menu = a->menu;
        open_recipes(a);
        a->menu = menu < a->count ? menu : a->count ? a->count - 1 : 0;
        if (why != OS_OK)
            a->says[3] = why == OS_NO_CARD ? TEXT_SAYS_NO_CARD : TEXT_SAYS_NOT_SAVED;
    } else if (c == OS_KEY_ESC) {
        a->menu = 0;
        go(a, AT_START);
    } else if (!a->count) {
        return;
    } else if (c == OS_KEY_UP || c == OS_KEY_DOWN) {
        a->menu = step(a->menu, arrow(c), a->count);
    } else if (c == OS_KEY_BACKSPACE) {
        if (a->unread) /* Writing it back would cut it. */
            a->says[3] = TEXT_SAYS_FULL_FILE;
        else
            ask(a);
    } else if (c == OS_KEY_ENTER) {
        a->steps = (uint8_t)recipe_line(a, recipe_at(a)[a->menu], a->step, &name, &next);
        a->waiting = true;
        a->menu = a->first = 0;
        cook(a);
        go(a, AT_START);
    }
}
