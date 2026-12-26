/* One transfer at a time. A partial download never replaces a user's file. */
#include "../common/hosts.h"

enum { CONFIRM = HOME + 1, TRANSFER, QUEUE };
enum { LIST, START };
enum { MAX_FILES = 40, QUEUED = 5, MAX_BYTES = 16 * 1024 * 1024 };
enum { MAX_NAME = 128, MAX_DIR = 255 };
typedef struct {
    char name[MAX_NAME + 1], dir[MAX_DIR + 1];
    uint32_t size;
    bool upload;
} job_t;
typedef struct {
    hosts_t h;
    char data[6144], *rows[MAX_FILES * 3], dir[MAX_DIR + 1], local[sizeof "/ftp/" + MAX_NAME];
    job_t jobs[QUEUED];
    int count, selected, op, queued;
    bool card;
    const char *notice;
} ftp_t;

static bool safe(const char *name)
{
    size_t n = strlen(name);
    return n && n <= MAX_NAME && name[n - 1] != '.' && name[n - 1] != ' ' && strcmp(name, ".part") &&
           !name[strcspn(name, "/\\:*?\"<>|\t\r\n")] && valid_utf8(name, n);
}
static void listing(ftp_t *a)
{
    a->count = a->selected = 0;
    a->op = LIST;
    if (!a->card) {
        a->h.status = host_request(&a->h, "list", a->dir, sizeof a->data);
        return;
    }
    os_make_folder("/ftp");
    os_folder_t *d = os_folder_open("/ftp");
    if (!d) {
        a->notice = T(MISSING);
        return;
    }
    os_entry_t e;
    char *at = a->data, *end = at + sizeof a->data;
    while (a->count < MAX_FILES && os_folder_next(d, &e)) {
        if (e.folder || e.name[0] == '.' || !safe(e.name))
            continue;
        if (end - at < 160)
            break;
        char **row = a->rows + 3 * a->count++;
        row[0] = at;
        strcpy(at, e.name);
        at += strlen(at) + 1;
        row[1] = "file";
        row[2] = at;
        snprintf(at, 16, "%u", (unsigned)e.size);
        at += strlen(at) + 1;
    }
    os_folder_close(d);
}
static void open_host(ftp_t *a)
{
    a->card = false;
    a->dir[0] = 0;
    listing(a);
}
static void failed(ftp_t *a, int result)
{
    a->h.screen = QUEUE;
    a->h.status = result;
}
static void start(ftp_t *a)
{
    if (!a->queued)
        return;
    job_t *j = a->jobs;
    snprintf(a->local, sizeof a->local, "/ftp/%.*s", MAX_NAME, j->name);
    os_entry_t e;
    os_make_folder("/ftp");
    a->h.screen = QUEUE;
    if (!j->upload) {
        if (os_look(a->local, &e) || os_error() != OS_NOT_FOUND) {
            a->notice = T(COLLISION);
            return;
        }
    } else {
        if (!os_look(a->local, &e) || e.size != j->size) {
            a->notice = T(CHANGED);
            return;
        }
    }
    char query[MAX_DIR + MAX_NAME + sizeof "/\n4294967295"];
    snprintf(query, sizeof query, "%.*s%s%.*s\n%u", MAX_DIR, j->dir, *j->dir ? "/" : "",
             MAX_NAME, j->name, (unsigned)j->size);
    a->op = START;
    a->h.status = host_request(&a->h, j->upload ? "put" : "get", query, 2);
    if (a->h.status != OS_PENDING) {
        failed(a, a->h.status);
        return;
    }
    a->h.screen = TRANSFER;
}
static void pop(ftp_t *a)
{
    if (a->queued)
        memmove(a->jobs, a->jobs + 1, (--a->queued) * sizeof(job_t));
}
static void complete(ftp_t *a)
{
    pop(a);
    if (a->queued)
        start(a);
    else {
        a->h.screen = HOME;
        a->notice = T(DONE);
        listing(a);
    }
}
static void finish(ftp_t *a)
{
    int n = answer(a->data, sizeof a->data);
    a->h.status = n < 0 ? n : 0;
    if (n == OS_PENDING)
        return;
    if (n < 0) {
        if (a->op != LIST)
            failed(a, n);
        return;
    }
    if (a->op == LIST) {
        int count = records(a->data, 3, MAX_FILES);
        if (count < 0) {
            a->h.status = OS_FAILED_REQUEST;
            return;
        }
        split(a->data, a->rows, count, 3);
        for (int i = 0; i < count; i++) {
            char **row = a->rows + 3 * i;
            if (!safe(row[0]) || !row[2][0] || row[2][strspn(row[2], "0123456789")]) {
                a->h.status = OS_FAILED_REQUEST;
                return;
            }
        }
        a->count = count;
    } else
        complete(a);
}
static void open_app(void *app, int64_t now)
{
    (void)now;
    list_hosts(&((ftp_t *)app)->h);
}
static void close_app(void *app)
{
    ftp_t *a = app;
    os_cancel();
    erase(a, sizeof *a);
}
static void select_entry(ftp_t *a)
{
    char **row = a->rows + 3 * a->selected;
    if (!strcmp(row[1], "dir")) {
        size_t used = strlen(a->dir);
        if (used + strlen(row[0]) + 2 > sizeof a->dir) {
            a->notice = T(LIMIT);
            return;
        }
        if (used)
            a->dir[used++] = '/';
        strcpy(a->dir + used, row[0]);
        listing(a);
        return;
    }
    unsigned long bytes = strtoul(row[2], NULL, 10);
    if (bytes > MAX_BYTES || a->queued >= QUEUED) {
        a->notice = T(LIMIT);
        return;
    }
    job_t *j = &a->jobs[a->queued];
    j->upload = a->card;
    j->size = (uint32_t)bytes;
    strcpy(j->name, row[0]);
    strcpy(j->dir, a->dir);
    a->h.screen = CONFIRM;
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    ftp_t *a = app;
    hosts_t *h = &a->h;
    if (k->kind == OS_RELEASE)
        return true;
    int c = lower(k->code), d = arrow(c);
    if (h->status == OS_PENDING) {
        if (c == OS_KEY_ESC) {
            os_cancel();
            h->status = 0;
            if (h->screen == TRANSFER) {
                h->screen = QUEUE;
            }
        }
        return true;
    }
    h->status = 0;
    a->notice = NULL;
    if (h->screen == HOSTS) {
        if (!hosts_key(h, c))
            return false;
        if (h->screen == HOME)
            open_host(a);
    } else if (h->screen == CONFIRM) {
        if (c == OS_KEY_ESC)
            h->screen = HOME;
        if (k->kind == OS_PRESS && (c == 'q' || c == OS_KEY_ENTER)) {
            a->queued++;
            h->screen = HOME;
            if (c == OS_KEY_ENTER)
                start(a);
            else
                a->notice = T(QUEUE);
        }
    } else if (h->screen == QUEUE) {
        if (c == OS_KEY_ESC)
            h->screen = HOME;
        if (c == OS_KEY_DELETE) {
            pop(a);
            if (!a->queued)
                h->screen = HOME;
        }
        if (c == OS_KEY_ENTER && k->kind == OS_PRESS)
            start(a);
    } else if (c == OS_KEY_ESC) {
        if (!a->card && *a->dir) {
            char *last = strrchr(a->dir, '/');
            if (last)
                *last = 0;
            else
                a->dir[0] = 0;
            listing(a);
        } else if (a->card) {
            a->card = false;
            listing(a);
        } else if (a->queued)
            h->screen = QUEUE;
        else
            h->screen = HOSTS;
    } else if (c == OS_KEY_TAB) {
        a->card = !a->card;
        listing(a);
    } else if (c == 'r')
        listing(a);
    else if (c == 'q' && a->queued)
        h->screen = QUEUE;
    else if (d)
        a->selected = step(a->selected, d, a->count);
    else if (c == OS_KEY_ENTER && a->count)
        select_entry(a);
    return true;
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    ftp_t *a = app;
    hosts_t *h = &a->h;
    if (h->screen == HOSTS)
        hosts_view(h, s, "FTP");
    if (only_host(h))
        open_host(a);
    if (h->screen != HOSTS) {
        if (h->status == OS_PENDING)
            finish(a);
        clear(s, BG);
        if (h->screen == HOME) {
            fit(12, 23, a->card ? "/ftp" : *a->dir ? a->dir : hostname_of(h), Medium, WHITE, 140);
            R(228, 23, a->card ? T(LOCAL) : T(SERVER), CaptionB, PURPLE);
            if (!a->count)
                C(120, 74, T(EMPTY), Row, MUTED);
            int start = first_row(a->selected, a->count, 4);
            for (int i = start; i < a->count && i < start + 4; i++) {
                char **row = a->rows + 3 * i, b[32];
                bool folder = !strcmp(row[1], "dir");
                snprintf(b, sizeof b, "%lu %s", strtoul(row[2], NULL, 10) / 1024u, T(KB));
                host_line(s, i - start, row[0], folder ? "/" : b, folder ? GREEN : MUTED,
                          i == a->selected);
            }
        } else {
            job_t *j = &a->jobs[h->screen == CONFIRM ? a->queued : 0];
            L(12, 24,
              h->screen == QUEUE ? T(QUEUE)
              : j->upload        ? T(UPLOAD)
                                 : T(DOWNLOAD),
              Title, WHITE);
            char size[42];
            snprintf(size, sizeof size, "%u %s", (unsigned)j->size / 1024, T(KB));
            R(228, 23, size, Caption, MUTED);
            L(12, 55, j->name, RowB, GREEN);
            if (h->screen == TRANSFER) {
                box(s, 12, 78, 216, 8, 3, FOCUS);
                int phase = (int)(now / 12000 % 344);
                box(s, 12 + (phase < 172 ? phase : 344 - phase), 78, 44, 8, 3, GREEN);
            } else {
                L(12, 88, T(CONFIRM), SmallB, WHITE);
                if (h->screen == CONFIRM)
                    L(12, 117, "Q +", Small, PURPLE);
                else {
                    snprintf(size, sizeof size, "%d / %d", 1, a->queued);
                    L(12, 117, size, Small, MUTED);
                }
            }
        }
        if (h->status && h->screen != TRANSFER)
            toast(s, reason(h->status));
        else if (a->notice)
            toast(s, a->notice);
    }
    return h->status == OS_PENDING ? now + 120000 : OS_NEVER;
}
const os_app_t app_ftp = {SUMIOS_API, sizeof(ftp_t), open_app, close_app, key, draw};
