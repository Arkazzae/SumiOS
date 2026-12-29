#include "../common/opened.h"

enum { DECKS, FRONT, BACK, RESULTS };
enum { MAX_CARDS = 256, ACCENT = 0xffc460 };
typedef struct {
    uint32_t hash;
    uint16_t at;
    uint8_t marks[MAX_CARDS]; /* 0 untried, 1 learned, 2 to repeat */
} progress_t;
typedef struct {
    picker_t list;
    char opened[OS_PATH_MAX + 1];
    progress_t progress;
    char data[30721], typed[128];
    const char *front[MAX_CARDS], *back[MAX_CARDS];
    int screen, total, errors, scroll;
    bool below;
} cards_t;

static void save(cards_t *a)
{
    if (a->screen != DECKS)
        os_save("review", &a->progress, sizeof a->progress);
}
static void finish(void *app)
{
    cards_t *a = app;
    stop_scan(&a->list);
    save(a);
}

static void next_question(cards_t *a)
{
    a->scroll = 0;
    a->typed[0] = 0;
    while (a->progress.at < a->total && a->progress.marks[a->progress.at])
        a->progress.at++;
    a->screen = a->progress.at == a->total ? RESULTS : FRONT;
    a->errors = 0;
    for (int i = 0; i < a->total; i++)
        a->errors += a->progress.marks[i] == 2;
    os_typing(a->screen == FRONT);
}

static bool load_deck(cards_t *a)
{
    stop_scan(&a->list);
    if (a->list.example && !a->list.selected) {
        copy_text(a->data, sizeof a->data, T(DATA));
        for (char *c = a->data; *c; c++)
            if (*c == ';')
                *c = '\n';
            else if (*c == '=')
                *c = '\t';
    } else {
        uint32_t size;
        os_file_t *f = pick_source(&a->list, a->opened, &size);
        if (!f)
            return false;
        bool ok = size < sizeof a->data && os_read(f, a->data, size) == size;
        os_close(f);
        if (!ok || !valid_utf8(a->data, size))
            return false;
        a->data[size] = 0;
    }
    uint32_t hash = 2166136261u;
    for (const char *p = a->data; *p; p++)
        hash = (hash ^ (unsigned char)*p) * 16777619u;
    a->total = 0;
    char *p = a->data;
    if (!strncmp(p, "\xef\xbb\xbf", 3))
        p += 3;
    while (p) {
        char *q = strsep(&p, "\n");
        q[strcspn(q, "\r")] = 0;
        if (!*q)
            continue;
        char *answer = strchr(q, '\t');
        if (!answer || answer == q || !answer[1] || a->total == MAX_CARDS)
            return false;
        *answer++ = 0;
        a->front[a->total] = q;
        a->back[a->total++] = answer;
    }
    if (!a->total)
        return false;
    progress_t *v = &a->progress;
    if (os_load("review", v, sizeof *v) != sizeof *v || v->hash != hash || v->at > a->total)
        *v = (progress_t){.hash = hash};
    next_question(a);
    return true;
}

static void start(void *app, int64_t now)
{
    (void)now;
    cards_t *a = app;
    if (pick_opened(&a->list, a->opened))
        a->list.failed = !load_deck(a);
    else
        browse(&a->list, "/flashcards", ".tsv", T(EXAMPLE));
}

static bool matches(const char *a, const char *b)
{
    const char *x = a + strlen(a), *y = b + strlen(b);
    while (a < x && b < y)
        if (folded(gfx_utf8(&a, x)) != folded(gfx_utf8(&b, y)))
            return false;
    return a == x && b == y;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    cards_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    unsigned c = k->code;
    if (*a->opened) {
        if (c == OS_KEY_ESC)
            return false;
        if (a->screen == DECKS) {
            if (k->kind == OS_PRESS && (c == OS_KEY_ENTER || lower(c) == 'r'))
                a->list.failed = !load_deck(a);
            return true;
        }
    }
    if (a->screen == DECKS) {
        if (pick_key(&a->list, k))
            return true;
        if (c != OS_KEY_ENTER)
            return false;
        a->list.failed = !load_deck(a);
    } else if (c == OS_KEY_ESC) {
        save(a);
        os_typing(false);
        a->screen = DECKS;
    } else if (a->screen == RESULTS) {
        if (c == OS_KEY_ENTER && k->kind == OS_PRESS) {
            for (int i = 0; i < a->total; i++)
                if (!a->errors || a->progress.marks[i] == 2)
                    a->progress.marks[i] = 0;
            a->progress.at = 0;
            next_question(a);
        }
    } else if (c == OS_KEY_UP || c == OS_KEY_DOWN) {
        if (c == OS_KEY_DOWN && a->below)
            a->scroll++;
        if (c == OS_KEY_UP && a->scroll)
            a->scroll--;
    } else if (a->screen == FRONT) {
        if (c == OS_KEY_ENTER && k->kind == OS_PRESS) {
            a->screen = BACK;
            a->scroll = 0;
            os_typing(false);
        } else
            edit(a->typed, sizeof a->typed, k, false);
    } else if (k->kind == OS_PRESS &&
               (c == OS_KEY_LEFT || c == OS_KEY_RIGHT || c == OS_KEY_ENTER)) {
        int i = a->progress.at;
        bool again =
            c == OS_KEY_LEFT || (c == OS_KEY_ENTER && *a->typed && !matches(a->typed, a->back[i]));
        a->progress.marks[i] = again ? 2 : 1;
        a->progress.at++;
        next_question(a);
    }
    return true;
}

/* A card `w` by `h` around its middle, turned by an angle with this sine. Its corners are round. */
static void turned(gfx_surface_t *s, double x, double y, double w, double h, double sine,
                   unsigned c)
{
    enum { ROUND = 8 };
    double cosine = 1 - sine * sine / 2, a = (w - ROUND) / 2, b = (h - ROUND) / 2;
    gfx_point_t p[5];
    for (int i = 0; i < 5; i++) {
        double u = i % 4 == 1 || i % 4 == 2 ? a : -a, v = i % 4 > 1 ? b : -b;
        p[i] = (gfx_point_t){FX(x + u * cosine - v * sine), FX(y + u * sine + v * cosine)};
    }
    gfx_polygon(s, p, 4, ink(c));
    gfx_polyline(s, p, 5, FX(ROUND), ink(c));
}
/* Three cards in a hand. A deck that cannot be read has lost its colours. */
static void fan(gfx_surface_t *s, bool broken)
{
    double y = broken ? 73 : 85, z = broken ? 1 : .74;
    turned(s, 195 - 19 * z, y + 2 * z, 46 * z, 64 * z, -.27, broken ? 0x34425f : 0x7be6bf);
    turned(s, 195 + 19 * z, y + 2 * z, 46 * z, 64 * z, .27, broken ? 0x34425f : ACCENT);
    turned(s, 195, y - 1, 50 * z, 70 * z, 0, NIGHT);
    turned(s, 195, y - 1, 46 * z, 66 * z, 0, broken ? 0x4a5a7a : 0x32425e);
    /* The question mark. */
    gfx_arc(s, FX(195), FX(y - 9 * z), FX(8 * z), FX(5 * z), -16384, 40000, ink(ACCENT));
    line(s, 195 + 4.9 * z, y - 2.8 * z, 195, y + 2.5 * z, 5 * z, ACCENT);
    line(s, 195, y + 2.5 * z, 195, y + 5 * z, 5 * z, ACCENT);
    circle(s, 195, y + 14 * z, 3.2 * z, ACCENT);
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    cards_t *a = app;
    if (a->screen == DECKS)
        return pick_draw(&a->list, s, now, T(TITLE), ACCENT, fan);
    int i = a->progress.at;
    char count[28];
    clear(s, NIGHT);
    if (a->screen == RESULTS) {
        C(120, 28, T(DONE), Medium, WHITE);
        snprintf(count, sizeof count, "%d / %d", a->total - a->errors, a->total);
        C(120, 72, count, Title, ACCENT);
        C(120, 112, a->errors ? T(RETRY) : T(AGAIN), SmallB, SOFT);
    } else {
        bool front = a->screen == FRONT;
        unsigned tint = front ? ACCENT : 0x7be6bf;
        const char *title = front                           ? T(QUESTION)
                            : !*a->typed                    ? T(ANSWER)
                            : matches(a->typed, a->back[i]) ? T(CORRECT)
                                                            : T(WRONG);
        fit(12, 21, title, SmallB, tint, 145);
        snprintf(count, sizeof count, "%d / %d", i + 1, a->total);
        R(228, 21, count, CaptionB, SOFT);
        fill(s, 0, 0, (i + 1) * 240 / a->total, 3, tint);
        box(s, 6, 30, 228, 70, 10, 0x263346);
        const char *face = front ? a->front[i] : a->back[i];
        if (strlen(face) < 100 && width(face, Title) <= 212) {
            C(120, 72, face, Title, WHITE);
            a->below = false;
        } else
            a->below = paragraph(s, face, 49, 3, a->scroll, RowB, WHITE, false);
        if (a->below)
            fill(s, 107, 94, 26, 2, tint);
        if (front && *a->typed)
            field(s, 12, 123, a->typed, 214, WHITE, true);
        else
            C(120, 123, front ? T(REVEAL) : T(GRADE), CaptionB, tint);
    }
    return OS_NEVER;
}
const os_app_t app_flashcards = {SUMIOS_API, sizeof(cards_t), start, finish, key, draw};
