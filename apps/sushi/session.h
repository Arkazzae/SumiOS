/* The data, its steps, and where they are kept: one file for each session in /sushi/history. */
#pragma once
#include "words.h"

#define HISTORY "/sushi/history"

/* Runs the first `until` steps into `result`. Stops at one that does not fit. */
static void bake(app_t *a, int until)
{
    memcpy(a->result, a->data, (size_t)a->n);
    a->out = a->n;
    a->broke = -1;
    for (int i = 0; i < until && a->n; i++) {
        int bad = -1;
        if (a->step[i].off)
            continue;
        int r = op_run(&a->step[i], a->result, (size_t)a->out, a->work, DATA_MAX, &bad);
        if (r < 0) {
            a->broke = (int8_t)i;
            a->why = r;
            a->bad = bad;
            return;
        }
        memcpy(a->result, a->work, (size_t)r);
        a->out = r;
    }
}

/* The operation that made what is on the plate, or NO_OP for the owner's own data. */
static int last_op(const app_t *a)
{
    for (int i = a->broke >= 0 ? a->broke : a->steps; i--;)
        if (!a->step[i].off)
            return a->step[i].op;
    return a->sum;
}

/* All steps, and what to do next. Uses `work`. */
static void cook(app_t *a)
{
    bake(a, a->steps);
    int last = last_op(a);
    bool closed = last < OPS && (op_info[last].kind == HASH || op_info[last].back);
    a->guessed = a->n && !a->waiting && a->broke < 0 && !full_board(a) && !closed &&
                 op_guess(a->result, (size_t)a->out, &a->guess, a->work);
    a->peek[0] = 0;
    if (a->guessed) {
        int bad, r = op_run(&a->guess, a->result, (size_t)a->out, a->work, DATA_MAX, &bad);
        if (r >= 0)
            preview_of(a->peek, PEEK, a->guess.op, a->work, (size_t)r);
        else
            a->guessed = false;
    } else if (a->waiting && a->broke < 0)
        preview_of(a->peek, PEEK, last, a->result, (size_t)a->out);
    a->act = a->guessed || !pieces(a) ? 0 : 1;
    a->scroll = 0;
    a->hex = false;
    a->ordered = 0;
}

/* --- The history on the card --- */

static void session_path(char out[40], uint32_t number)
{
    snprintf(out, 40, HISTORY "/%06lu.txt", (unsigned long)number);
}

/* The number in a name such as 000123.txt, or 0. */
static uint32_t numbered(const char *name, const char *ending)
{
    uint32_t v = 0;
    int k = 0;
    for (; name[k] >= '0' && name[k] <= '9' && k < 9; k++)
        v = v * 10 + (uint32_t)(name[k] - '0');
    for (int i = 0; i < 5; i++)
        if ((name[k + i] | (i % 4 ? 32 : 0)) != ending[i])
            return 0;
    return k >= 6 ? v : 0;
}

static uint32_t session_number(const char *name)
{
    return numbered(name, ".txt");
}

/* The number of the next session. The oldest go when there are too many, a few at a time if
 * somebody has put more there. */
static uint32_t next_number(void)
{
    char path[40];
    os_entry_t e;
    uint32_t last = 0;
    for (int turn = 0; turn < 4; turn++) {
        uint32_t first = 0;
        int count = 0;
        os_folder_t *f = os_folder_open(HISTORY);
        if (!f)
            break;
        while (os_folder_next(f, &e)) {
            uint32_t n = e.folder ? 0 : session_number(e.name);
            if (!n) { /* A number with only its new file is taken too. */
                n = e.folder ? 0 : numbered(e.name, ".new");
                last = n > last ? n : last;
                continue;
            }
            count++;
            last = n > last ? n : last;
            first = !first || n < first ? n : first;
        }
        os_folder_close(f);
        if (count < KEPT_MAX)
            break;
        session_path(path, first);
        os_remove(path);
    }
    return last + 1;
}

/* The first line of a session, with its end. Returns its length. */
static size_t session_head(const app_t *a, char out[HEAD_MAX])
{
    static const char mark[] = "sushi 1 ";
    size_t n = sizeof mark - 1;
    memcpy(out, mark, n);
    out[n] = 0;
    n += recipe_write(a->step, a->steps, out + n, HEAD_MAX - n - 1);
    out[n++] = '\n';
    return n;
}

static bool make_folder(const char *path)
{
    os_entry_t e;
    return os_look(path, &e) ? e.folder : os_make_folder(path);
}

static bool write_whole(const char *path, const void *head, size_t n, const void *data, size_t size)
{
    os_file_t *f = os_open(path, OS_WRITE);
    if (!f)
        return false;
    bool ok = (!n || os_write(f, head, n)) && (!size || os_write(f, data, size));
    return os_close(f) && ok;
}

/* The new file beside `path`, which ends with .txt. */
static void new_beside(char out[40], const char *path)
{
    snprintf(out, 40, "%.*s.new", (int)strlen(path) - 4, path);
}

/* After a loss of power. A .new file beside its .txt was cut short, and the .txt is whole. Without
 * the .txt the new one is whole, and only its name is missing. */
static void finish_swap(const char *path)
{
    char fresh[40];
    os_entry_t e;
    new_beside(fresh, path);
    if (os_look(path, &e))
        os_remove(fresh);
    else if (os_error() == OS_NOT_FOUND)
        os_rename(fresh, path);
}

/* Writes a file anew. Whenever the power goes, the old one or the new one is there. */
static os_error_t replace_whole(const char *path, const void *head, size_t n, const void *data,
                                size_t size)
{
    char fresh[40];
    os_entry_t e;
    finish_swap(path);
    bool first = !os_look(path, &e);
    new_beside(fresh, path);
    bool ok = (!first || write_whole(path, NULL, 0, NULL, 0)) && write_whole(fresh, head, n, data, size);
    os_error_t why = os_error();
    if (!ok) {
        os_remove(fresh);
        if (first)
            os_remove(path);
    } else if (os_remove(path) && os_rename(fresh, path))
        return OS_OK;
    else
        why = os_error();
    return why == OS_OK ? OS_FAILED : why;
}

static bool keep_on_card(app_t *a)
{
    char path[40], head[HEAD_MAX];
    bool fresh = !a->number;
    if (!make_folder("/sushi") || !make_folder(HISTORY))
        return false;
    if (fresh)
        a->number = next_number();
    session_path(path, a->number);
    if (replace_whole(path, head, session_head(a, head), a->data, (size_t)a->n) == OS_OK)
        return true;
    if (fresh)
        a->number = 0;
    return false;
}

/* Writes the session when the owner leaves it, serves it or closes the app. Uses `work`. */
static void keep(app_t *a)
{
    if (!a->changed || !a->n || !(pieces(a) || a->made || a->served || a->number))
        return;
    a->changed = false;
    if (keep_on_card(a))
        return;
    char *kept = (char *)a->work;
    size_t n = session_head(a, kept);
    if (n + (size_t)a->n > LAST_MAX) {
        os_forget("last");
        return;
    }
    memcpy(kept + n, a->data, (size_t)a->n);
    os_save("last", kept, n + (size_t)a->n);
}

/* The steps of a session and where its data begins, 0 when this is none. */
static size_t session_read(const char *p, size_t n, step_t *step, int *steps)
{
    const char *end = memchr(p, '\n', n < HEAD_MAX ? n : HEAD_MAX);
    if (!end || end - p < 8 || memcmp(p, "sushi 1 ", 8))
        return 0;
    *steps = recipe_read(p + 8, (size_t)(end - p) - 8, step);
    return *steps < 0 ? 0 : (size_t)(end - p) + 1;
}

/* --- From one session to the next --- */

static void forget_data(app_t *a)
{
    a->n = a->out = 0;
    a->sum = NO_OP;
    a->loaded = a->made = a->served = a->changed = a->sums = false;
    a->number = 0;
    a->name[0] = 0;
    memset(a->says, 0, sizeof a->says);
}

/* Back to the empty field. What was there is in the history. */
static void leave(app_t *a)
{
    keep(a);
    forget_data(a);
    a->steps = 0;
    a->waiting = false;
    a->menu = a->first = 0;
    cook(a);
    go(a, AT_START);
}

/* Data that did not come from the keys is on the plate, `a->n` bytes. A recipe that waited runs. */
static void taken(app_t *a, const char *name)
{
    copy_text(a->name, sizeof a->name, name);
    a->loaded = a->changed = true;
    a->sums = a->waiting = false;
    a->menu = a->first = 0;
    a->moved = a->now - 1000000;
    cook(a);
    go(a, AT_VALUE);
}

static bool add(app_t *a, const step_t *st)
{
    if (full_board(a))
        return false;
    a->step[a->steps++] = *st;
    a->moved = a->now;
    a->changed = true;
    memset(a->says, 0, sizeof a->says);
    cook(a);
    go(a, AT_VALUE);
    return true;
}
