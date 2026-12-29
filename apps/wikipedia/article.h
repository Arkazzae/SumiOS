/* An article: its text as it arrives, in memory and on the card, and where its headings are.
 *
 * The first WINDOW bytes are always in memory while it arrives. The rest is on the card and can be
 * read when the file is complete, as a file open for writing cannot. */
#pragma once
#include "filter.h"

/* ---- The headings ---- */

static void find_headings(wiki_t *a, const char *s, size_t n)
{
    index_t *x = &a->index;
    for (; n--; s++, x->at++) {
        if (*s != '\n') {
            if (!x->size && *s != '=')
                x->skip = true;
            if (x->size == sizeof x->text)
                x->skip = true;
            if (!x->skip)
                x->text[x->size++] = *s;
            continue;
        }
        const char *name;
        size_t size;
        int level = x->skip ? 0 : heading(x->text, x->size, &name, &size);
        if (level && a->head_count < HEADS) {
            head_t *h = &a->heads[a->head_count++];
            h->at = x->line;
            h->level = (uint8_t)level;
            size = cut_at(name, size, sizeof h->name - 1);
            memcpy(h->name, name, size);
            h->name[size] = 0;
            if (a->contents && level < 4)
                a->stale = true;
        }
        x->line = x->at + 1;
        x->size = 0;
        x->skip = false;
    }
}

/* ---- The card ---- */

/* The name of an article as a file. */
static void file_name(char out[TITLE_SIZE], const char *title)
{
    copy_text(out, TITLE_SIZE, title);
    size_t n = strlen(out);
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)out[i] < 32 || out[i] == 127 || strchr("\\/:*?\"<>|", out[i]))
            out[i] = '_';
    while (n && (out[n - 1] == '.' || out[n - 1] == ' '))
        out[--n] = '_';
}
static void copy_path(const wiki_t *a, char out[PATH], const char *title)
{
    char name[TITLE_SIZE];
    file_name(name, title);
    snprintf(out, PATH, "/wiki/%s/%s.txt", a->lang, name);
}
static void part_path(const wiki_t *a, char out[PATH])
{
    snprintf(out, PATH, "/wiki/%s/new.part", a->lang);
}

/* The app goes on without the file. */
static void drop_part(wiki_t *a)
{
    if (!a->out)
        return;
    char path[PATH];
    os_close(a->out);
    a->out = NULL;
    a->out_size = 0;
    part_path(a, path);
    os_remove(path);
}
static void write_out(wiki_t *a)
{
    if (a->out && a->out_size && !os_write(a->out, a->out_text, a->out_size))
        drop_part(a);
    a->out_size = 0;
}
static void to_card(wiki_t *a, const char *s, size_t n)
{
    while (n && a->out) {
        size_t k = sizeof a->out_text - a->out_size;
        k = k < n ? k : n;
        memcpy(a->out_text + a->out_size, s, k);
        a->out_size += (uint16_t)k;
        s += k;
        n -= k;
        if (a->out_size == sizeof a->out_text)
            write_out(a);
    }
}
static void begin_part(wiki_t *a)
{
    char path[PATH];
    snprintf(path, sizeof path, "/wiki/%s", a->lang);
    if (!os_make_folder("/wiki") && os_error() != OS_EXISTS)
        return;
    if (!os_make_folder(path) && os_error() != OS_EXISTS)
        return;
    part_path(a, path);
    a->out_size = 0;
    a->out = os_open(path, OS_WRITE);
    if (!a->out)
        return;
    const row_t *r = &a->article;
    a->base = 0;
    const char *const head[] = {"= ", r->title, " =\n", "''", r->about, "''\n"};
    for (int i = 0; i < (*r->about ? 6 : 3); i++) {
        to_card(a, head[i], strlen(head[i]));
        a->base += (uint32_t)strlen(head[i]);
    }
}

static void remember(wiki_t *a, const char *title, uint32_t changed)
{
    int at = 0, i;
    for (i = 0; i < a->recents && strcmp(a->recent[i].title, title); i++)
        ;
    if (i < a->recents) {
        memmove(&a->recent[i], &a->recent[i + 1], (size_t)(--a->recents - i) * sizeof *a->recent);
    }
    while (at < a->recents && a->recent[at].changed >= changed)
        at++;
    if (at == RECENT)
        return;
    if (a->recents == RECENT)
        a->recents--;
    memmove(&a->recent[at + 1], &a->recent[at], (size_t)(a->recents - at) * sizeof *a->recent);
    copy_text(a->recent[at].title, TITLE_SIZE, title);
    a->recent[at].changed = changed;
    a->recents++;
}

/* The finished file takes the place of an older copy. */
static bool keep(wiki_t *a)
{
    write_out(a);
    if (!a->out)
        return false;
    char part[PATH];
    os_entry_t entry;
    part_path(a, part);
    copy_path(a, a->path, a->article.title);
    bool good = os_close(a->out);
    a->out = NULL;
    if (good && os_look(a->path, &entry))
        os_remove(a->path);
    good = good && os_rename(part, a->path);
    if (!good) {
        os_remove(part);
        return false;
    }
    remember(a, a->article.title, a->recents ? a->recent[0].changed + 1 : 1);
    return true;
}

/* `n` bytes of the text from `at`. */
static bool from_card(wiki_t *a, uint32_t at, char *to, size_t n)
{
    for (int i = 0; i < 2; i++) { /* Again with a new file when the card was out meanwhile. */
        if (!a->in)
            a->in = os_open(a->path, OS_READ);
        if (!a->in)
            return false;
        if (os_seek(a->in, a->base + at) && os_read(a->in, to, n) == n)
            return true;
        os_close(a->in);
        a->in = NULL;
    }
    return false;
}

/* ---- Text in memory ---- */

static void emit(wiki_t *a, const char *s, size_t n)
{
    if (!n)
        return;
    find_headings(a, s, n);
    to_card(a, s, n);
    size_t room = a->done ? WINDOW + TAIL : WINDOW;
    if (!a->overflow && a->size + n <= room) {
        memcpy(a->text + a->size, s, n);
        a->size += (uint32_t)n;
        a->text[a->size] = 0;
    } else
        a->overflow = true;
    a->total += (uint32_t)n;
}

/* Ends the article after what is in memory. The last line stands for the rest. */
static void cut_short(wiki_t *a, cut_t why)
{
    uint32_t n = a->size;
    if (n && a->text[n - 1] != '\n') {
        uint32_t line = n;
        while (line && a->text[line - 1] != '\n')
            line--;
        if (a->text[line] == '=')
            n = line; /* A heading. */
        else
            while (n > line && a->text[n - 1] != ' ')
                n--;
        if (n > line)
            n--;
    }
    if (n > WINDOW)
        n = WINDOW;
    if (n && a->text[n - 1] != '\n')
        a->text[n++] = '\n';
    a->cut = why;
    a->cut_at = n;
    strcpy(a->text + n, "-\n");
    a->size = a->total = n + 2;
    while (a->head_count && a->heads[a->head_count - 1].at >= n)
        a->head_count--;
    a->overflow = a->filed = false;
    a->done = true;
}

/* `n` bytes from `at` on, or as many as there are. NULL when they cannot be had now. The text ends
 * with a zero behind what is in memory. */
static const char *text_at(wiki_t *a, uint32_t at, size_t n)
{
    uint32_t have = a->start + a->size;
    if (at >= a->start && at <= have && (at + n <= have || (have == a->total && !a->overflow)))
        return a->text + (at - a->start);
    if (!a->filed || at > a->total) {
        a->stuck |= a->done;
        return a->done || at < a->start || at > have ? NULL : a->text + (at - a->start);
    }
    uint32_t start = at > 2048 ? at - 2048 : 0;
    uint32_t size = a->total - start < WINDOW ? a->total - start : WINDOW;
    size_t first = size < PIECE ? size : PIECE;
    if (!from_card(a, start, a->piece, first)) { /* Keep the page that is shown. */
        a->stuck = true;
        return NULL;
    }
    memcpy(a->text, a->piece, first);
    a->start = start;
    a->size = (uint32_t)first;
    if (size > first && from_card(a, start + (uint32_t)first, a->text + first, size - first))
        a->size = size;
    a->text[a->size] = 0;
    a->overflow = false;
    return at <= a->start + a->size ? a->text + (at - a->start) : NULL;
}

/* ---- Opening ---- */

static void clear_article(wiki_t *a)
{
    if (a->in)
        os_close(a->in);
    a->in = NULL;
    drop_part(a);
    memset(&a->filter, 0, sizeof a->filter);
    memset(&a->index, 0, sizeof a->index);
    memset(&a->page, 0, sizeof a->page);
    a->state = WAITING;
    a->contents = a->done = a->in_text = a->overflow = a->stuck = a->turning = a->filed = false;
    a->checking = false;
    a->base = a->total = a->start = a->size = 0;
    a->cut = WHOLE;
    a->head_count = a->back_count = 0;
    a->text[0] = 0;
}

/* Everything after the article came from the card or a set: the first window. */
static bool open_file(wiki_t *a)
{
    a->filed = a->done = true;
    if (!a->total || !text_at(a, 0, 1) || !a->size)
        return false;
    a->checking = true; /* For headings, a piece per draw. */
    return true;
}
/* The copy of the article on the card. */
static bool open_copy(wiki_t *a)
{
    char path[PATH];
    os_entry_t entry;
    copy_path(a, path, a->article.title);
    os_file_t *file = os_look(path, &entry) && !entry.folder ? os_open(path, OS_READ) : NULL;
    if (!file)
        return false;
    clear_article(a);
    strcpy(a->path, path);
    a->in = file;
    size_t n = os_read(a->in, a->piece, 512);
    a->piece[n] = 0;
    if (!strncmp(a->piece, "= ", 2)) {
        size_t line = strcspn(a->piece, "\n");
        if (a->piece[line]) {
            a->base = (uint32_t)line + 1;
            char *about = a->piece + line + 1;
            size_t size = strcspn(about, "\n");
            if (about[size] && size > 4 && !strncmp(about, "''", 2) &&
                !strncmp(about + size - 2, "''", 2)) {
                a->base += (uint32_t)size + 1;
                about[size - 2] = 0;
                copy_text(a->article.about, sizeof a->article.about, about + 2);
            }
        }
    }
    a->total = entry.size > a->base ? entry.size - a->base : 0;
    if (open_file(a))
        return true;
    clear_article(a);
    return false;
}
/* The text in a file of articles. */
static bool open_set(wiki_t *a)
{
    const row_t *r = &a->article;
    if (r->set < 0)
        return false;
    clear_article(a);
    snprintf(a->path, sizeof a->path, "/wiki/%s", a->sets[r->set].name);
    a->base = r->offset;
    a->total = r->size;
    if (open_file(a) && a->size == a->total && valid_utf8(a->text, a->size))
        return true;
    clear_article(a);
    return false;
}
/* The next piece of a file in search of headings. */
static void check_file(wiki_t *a)
{
    uint32_t at = a->index.at, n = a->total - at < PIECE ? a->total - at : PIECE;
    if (n && from_card(a, at, a->piece, n))
        find_headings(a, a->piece, n);
    else
        a->checking = false;
    if (!a->checking)
        a->stale = true;
}
