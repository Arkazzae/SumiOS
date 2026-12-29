/* The belt: every operation with what it would give, the shifts of Caesar's cipher, and the things
 * Sushi makes out of nothing. */
#pragma once
#include "look.h"
#include "session.h"

enum {
    /* What does not fit goes to the end of the belt, so its operations are tried while it comes in.
     * An app has no clock but its pictures: the first tries get this many bytes in all, and then
     * the time between the pictures says how many more fit into one. */
    FIRST_BYTES = 4096,
    FOR_TRIES = 12000,  /* Of each picture, in microseconds. */
    COMES_IN = 400000, /* In all. */
    SHIFTS = 25,
    VALUE_ROOM = 140, /* Of one made value, the longest is a key of 64 bytes in hex. */
};

/* Runs an operation once and remembers what it gave. Uses `work`. */
static void attempt(app_t *a, int op)
{
    step_t st = {.op = (uint8_t)op, .shift = 13};
    if (a->guessed && a->guess.op == op)
        st = a->guess;
    a->preview[op][0] = 0;
    if (op == HEAD_OF_FILE || a->sums || (op_info[op].parameter == KEY && !*st.key)) {
        a->state[op] = FITS;
        return;
    }
    int bad, n = op_run(&st, a->result, (size_t)a->out, a->work, DATA_MAX, &bad);
    a->state[op] = n >= 0 ? FITS : n == OP_TOO_LONG ? TOO_LONG : REFUSED;
    if (n >= 0)
        preview_of(a->preview[op], PEEK, op, a->work, (size_t)n);
}

/* Without a try: a hash fits any data, and a key is asked for first. */
static bool surely_fits(int op)
{
    return op_info[op].kind == HASH || op_info[op].parameter == KEY;
}

/* The order for what is on the plate, from what is known now: what fits, what was not tried, and
 * what does not fit. It stays until the data changes, whatever the later tries give. */
static void arrange(app_t *a)
{
    a->coming = false;
    int n = 0;
    if (a->sums) {
        static const uint8_t large[] = {HEAD_OF_FILE, CRC32, MD5, SHA1, SHA256, SHA512};
        memcpy(a->order, large, sizeof large);
        n = sizeof large;
    } else {
        if (a->guessed)
            a->order[n++] = a->guess.op;
        for (int rank = 0; rank < 3; rank++)
            for (int i = 0; i < OPS; i++) {
                int state = a->state[i];
                int its = state == FITS || surely_fits(i) ? 0 : state == UNTRIED ? 1 : 2;
                if (its == rank && !(a->guessed && a->guess.op == i))
                    a->order[n++] = (uint8_t)i;
            }
    }
    a->ordered = (uint8_t)n;
}

/* The rows that the search leaves. */
static void sift(app_t *a)
{
    a->rows = 0;
    for (int i = 0; i < a->ordered; i++)
        if (op_found(a->order[i], a->filter))
            a->row[a->rows++] = a->order[i];
    a->pick = 0;
    a->belt = 0;
}

/* The next `n` tries. True when there are no more. */
static bool try_some(app_t *a, int n)
{
    for (; a->tried < OPS; a->tried++) {
        if (surely_fits(a->tried) || a->state[a->tried] != UNTRIED)
            continue;
        if (!n--)
            return false;
        attempt(a, a->tried);
    }
    return true;
}

static void open_belt(app_t *a, const char *filter)
{
    copy_text(a->filter, sizeof a->filter, filter);
    if (!a->ordered) {
        int n = a->out ? FIRST_BYTES / a->out : OPS;
        memset(a->state, UNTRIED, sizeof a->state);
        a->batch = (uint8_t)(n < 1 ? 1 : n > OPS ? OPS : n);
        a->tried = 0;
        a->coming = true;
        a->coming_from = a->frame = 0;
        for (int i = 0; i < OPS && n >= OPS && !a->sums; i++)
            attempt(a, i);
        if (a->sums || n >= OPS)
            arrange(a);
    }
    sift(a);
    go(a, AT_BELT);
}

/* One picture of the belt that comes in. The first two only show how long a picture takes. */
static void come_in(app_t *a)
{
    int64_t gap = a->now - a->last_picture;
    a->last_picture = a->now;
    if (!a->coming_from) {
        a->coming_from = a->now;
        return;
    }
    if (!a->frame)
        a->frame = gap;
    else {
        int64_t took = gap - a->frame, most = a->batch * 2, n = most;
        if (took > 1000)
            n = a->batch * (int64_t)FOR_TRIES / took;
        n = n > most ? most : n;
        a->batch = (uint8_t)(n < 1 ? 1 : n > OPS ? OPS : n);
    }
    bool late = a->now + a->frame + FOR_TRIES - a->coming_from > COMES_IN;
    if (late || try_some(a, a->batch)) {
        arrange(a);
        sift(a);
        a->moved = a->now - 1000000;
    }
}

/* Enter comes before the belt is in: what was searched for is enough. */
static void finish_search(app_t *a)
{
    if (!a->coming || !*a->filter)
        return;
    for (int i = 0; i < OPS; i++)
        if (a->state[i] == UNTRIED && !surely_fits(i) && op_found(i, a->filter))
            attempt(a, i);
    arrange(a);
    sift(a);
}

/* From the belt back to the data. */
static void to_data(app_t *a)
{
    if (!a->n) {
        go(a, AT_START);
        return;
    }
    cook(a);
    go(a, pieces(a) || a->loaded ? AT_VALUE : AT_TYPE);
}

static void slide(app_t *a, int to, int all)
{
    double k = 1 - ease((double)(a->now - a->moved) / 180000);
    a->belt = a->pick + (a->belt - a->pick) * k;
    a->pick = to < 0 || !all ? 0 : to >= all ? all - 1 : to;
    a->moved = a->now;
}

/* An operation from the belt or the tray. Asks for what is missing and says when it does not fit. */
static void take(app_t *a, int op, bool as_guessed)
{
    step_t st = {.op = (uint8_t)op};
    if (a->guessed && a->guess.op == op && as_guessed) {
        st = a->guess;
        add(a, &st);
        return;
    }
    if (op_info[op].parameter == SHIFT) {
        a->pick = a->guessed && a->guess.op == op ? a->guess.shift - 1 : 12;
        a->belt = a->pick;
        go(a, AT_SHIFT);
        return;
    }
    a->guess = st;
    a->guessed = false;
    if (op_info[op].parameter == KEY) {
        a->scroll = 0;
        a->why = 0;
        go(a, AT_KEY);
        return;
    }
    int bad = -1, n = op_run(&st, a->result, (size_t)a->out, a->work, DATA_MAX, &bad);
    if (n < 0) {
        a->why = n;
        a->bad = bad;
        go(a, AT_BROKEN);
        return;
    }
    add(a, &st);
}

/* --- Made out of nothing --- */

static const uint16_t make_names[MAKES] = {TEXT_MAKE_UUID,   TEXT_MAKE_PASSWORD, TEXT_MAKE_PIN,
                                           TEXT_MAKE_HEX,    TEXT_MAKE_BASE64,   TEXT_MAKE_NUMBER,
                                           TEXT_MAKE_LOREM,  TEXT_MAKE_NOW};

/* While its belt is open the values lie in `work`, with a length in front that is negative when
 * there is none. */
typedef struct {
    int16_t n;
    char text[VALUE_ROOM];
} value_t;

static value_t *value_at(app_t *a, int make)
{
    return (value_t *)(void *)a->work + make;
}

/* Seconds since 1970, or 0 while the time is not known. */
static int64_t utc_now(void)
{
    os_time_t t;
    if (!os_time(&t))
        return 0;
    int y = t.year - (t.month <= 2), m = t.month + (t.month > 2 ? -3 : 9);
    int era = y / 400, of_era = y - era * 400, day = (153 * m + 2) / 5 + t.day - 1;
    int64_t days = (int64_t)era * 146097 + of_era * 365 + of_era / 4 - of_era / 100 + day - 719468;
    return days * 86400 + t.hour * 3600 + t.minute * 60 + t.second - t.zone * 60;
}

static int size_of(const app_t *a, int make)
{
    return make_info[make].sizes[a->size[make]];
}

/* A new value. The long text is made again when it is taken, it is always the same. Uses `result`,
 * which is empty here. */
static void make_value(app_t *a, int make)
{
    value_t *v = value_at(a, make);
    int n = make_run(make, size_of(a, make), os_entropy, utc_now(), (char *)a->result, DATA_MAX);
    size_t kept = n < 0 ? 0 : (size_t)n < sizeof v->text - 1 ? (size_t)n : sizeof v->text - 1;
    erase(v, sizeof *v);
    memcpy(v->text, a->result, kept);
    v->n = (int16_t)(n < 0 ? -1 : (int)kept);
    if (n > 0)
        erase(a->result, (size_t)n);
}

static void open_makes(app_t *a)
{
    for (int i = 0; i < MAKES; i++)
        make_value(a, i);
    a->pick = 0;
    a->belt = 0;
    a->moved = a->now - 1000000;
    go(a, AT_MAKE);
}

static void make_title(const app_t *a, int make, char *t, size_t cap)
{
    const char *l = os_language();
    int n = size_of(a, make);
    switch (make) {
    case PASSWORD:
        text_password_of(l, t, cap, n);
        break;
    case PIN:
        text_pin_of(l, t, cap, n);
        break;
    case KEY_HEX:
        text_hex_of(l, t, cap, n);
        break;
    case KEY_BASE64:
        text_base64_of(l, t, cap, n);
        break;
    case NUMBER:
        text_number_to(l, t, cap, n);
        break;
    case LOREM:
        text_lorem_of(l, t, cap, n);
        break;
    default:
        copy_text(t, cap, T0(make_names[make]));
    }
}

static void take_value(app_t *a)
{
    int make = a->pick;
    value_t *v = value_at(a, make);
    if (v->n < 0)
        return;
    forget_data(a);
    if (make == LOREM)
        a->n = make_run(make, size_of(a, make), os_entropy, 0, (char *)a->data, DATA_MAX);
    else {
        a->n = v->n;
        memcpy(a->data, v->text, (size_t)v->n);
    }
    erase(a->work, sizeof *v * MAKES);
    a->made = true;
    taken(a, T0(make_names[make]));
}

/* --- Drawing --- */

/* One picture of the belt with `all` rows. Sets where row `i` is and whether it shows. */
static double belt_at(app_t *a, int all)
{
    double k = 1 - ease((double)(a->now - a->moved) / 180000);
    double at = a->pick + (a->belt - a->pick) * k;
    if (at > all - 2)
        at = all - 2;
    return at < 1 ? 1 : at;
}

static bool sliding(const app_t *a)
{
    return a->now - a->moved < 180000;
}

static void belt_row(gfx_surface_t *s, double y, bool on, bool no, const char *name,
                     const char *second)
{
    if (on)
        box(s, 40, y - 18, 212, 36, 11, WHITE);
    fit(56, (int)(y - 2), name, on ? SmallB : Small, no && !on ? FADED : INK, 176);
    fit(56, (int)(y + 13), second, Caption, on ? SOFT : no ? FADED : BROWN, 176);
}

static const char *second_line(const app_t *a, int op)
{
    if (op == HEAD_OF_FILE)
        return T(HEAD_HINT);
    if (a->sums)
        return T(SUM_HINT);
    if (a->state[op] == REFUSED)
        return T(NO_FIT);
    if (a->state[op] == TOO_LONG)
        return T(TOO_LONG_HERE);
    if (a->state[op] == FITS && op_info[op].parameter == KEY)
        return T(WANTS_KEY);
    return a->preview[op];
}

static int64_t draw_belt(app_t *a, gfx_surface_t *s)
{
    if (a->coming)
        come_in(a);
    double at = a->coming ? (double)(a->now - a->coming_from) / 100000 : belt_at(a, a->rows);
    /* One operation for each picture, those on the screen only. */
    bool more = false;
    for (int i = 0, tried = 0; i < a->rows; i++) {
        double y = 82 + (i - at) * 36;
        if (y < -20 || y > 160 || a->state[a->row[i]] != UNTRIED)
            continue;
        if (tried++)
            more = true;
        else
            attempt(a, a->row[i]);
    }
    clear(s, SALMON);
    belt(s, at);
    for (int i = 0; i < a->rows; i++) {
        double y = 82 + (i - at) * 36;
        if (y < -20 || y > 160)
            continue;
        int op = a->row[i];
        bool on = i == a->pick, no = a->state[op] == REFUSED || a->state[op] == TOO_LONG;
        char name[64];
        if (a->guessed && op == a->guess.op)
            named(name, sizeof name, &a->guess);
        else
            copy_text(name, sizeof name, op_name(op));
        belt_row(s, y, on, no, name, second_line(a, op));
        piece(s, 24, y, on ? 15.5 : 14, op, no);
        if (on)
            hold_side(s, 24, y, 15.5);
    }
    if (!a->rows && !a->coming) {
        dish(s, 130, 72, 28);
        fit(56, 125, T(NO_OPERATION), Small, INK, 176);
    }
    fill(s, 0, 0, 240, 28, INK);
    int kind = a->rows && a->row[a->pick] < OPS ? op_info[a->row[a->pick]].kind : -1;
    int room = 212 - (kind < 0 ? 0 : width(T0(kind_names[kind]), Caption));
    if (*a->filter) {
        const char *t = a->filter;
        while (*t && width(t, SmallB) > room)
            t = next_char(t);
        fill(s, 14 + L(12, 19, t, SmallB, WHITE), 7, 2, 15, STICK);
    } else {
        fill(s, 12, 7, 2, 15, STICK);
        fit(18, 19, a->sums ? a->name : T(WHAT_NEXT), Small, PALE, room - 6);
    }
    if (kind >= 0)
        R(228, 19, T0(kind_names[kind]), Caption, kind_text[kind]);
    return sliding(a) || more || a->coming ? a->now : OS_NEVER;
}

static int64_t draw_shifts(app_t *a, gfx_surface_t *s)
{
    double at = belt_at(a, SHIFTS);
    clear(s, SALMON);
    belt(s, at);
    for (int i = 0; i < SHIFTS; i++) {
        double y = 82 + (i - at) * 36;
        if (y < -20 || y > 160)
            continue;
        const step_t st = {.op = CAESAR, .shift = (int8_t)(i + 1)};
        char name[40], t[PEEK], mark[8];
        int bad, n = op_run(&st, a->result, (size_t)(a->out < 80 ? a->out : 80), a->work, DATA_MAX,
                            &bad);
        snprintf(mark, sizeof mark, "%d", i + 1);
        if (i == 12)
            copy_text(name, sizeof name, T(ROT13));
        else
            snprintf(name, sizeof name, "+%d", i + 1);
        /* The end may be cut inside a character. */
        while (n > 0 && a->out > 80 && (a->work[n - 1] & 0x80))
            n--;
        glance(t, sizeof t, a->work, n > 0 ? (size_t)n : 0);
        belt_row(s, y, i == a->pick, false, name, t);
        maki(s, 24, y, i == a->pick ? 15.5 : 14, fillings[CIPHER], INK, mark, false);
        if (i == a->pick)
            hold_side(s, 24, y, 15.5);
    }
    fill(s, 0, 0, 240, 28, INK);
    L(12, 19, T(WHICH_READS), SmallB, WHITE);
    return sliding(a) ? a->now : OS_NEVER;
}

static int64_t draw_makes(app_t *a, gfx_surface_t *s)
{
    double at = belt_at(a, MAKES);
    clear(s, SALMON);
    belt(s, at);
    for (int i = 0; i < MAKES; i++) {
        double y = 82 + (i - at) * 36;
        if (y < -20 || y > 160)
            continue;
        const value_t *v = value_at(a, i);
        bool on = i == a->pick, no = v->n < 0;
        char name[64], t[PEEK];
        make_title(a, i, name, sizeof name);
        glance(t, sizeof t, (const uint8_t *)v->text, no ? 0 : (size_t)v->n);
        belt_row(s, y, on, no, name, !no ? t : i == NOW ? T(NO_TIME) : T(NEWER_SYSTEM));
        maki(s, 24, y, on ? 15.5 : 14, GINGER, INK, make_info[i].glyph, no);
        if (!on)
            continue;
        hold_side(s, 24, y, 15.5);
        if (make_info[i].sizes[0]) { /* Left and Right change it. */
            const unsigned less = a->size[i] ? INK : 0xd5d0da;
            const unsigned larger = make_info[i].sizes[a->size[i] + 1] ? INK : 0xd5d0da;
            tri(s, 215, y - 6, 215, y - 14, 210, y - 10, less);
            tri(s, 222, y - 6, 222, y - 14, 227, y - 10, larger);
        }
    }
    fill(s, 0, 0, 240, 28, INK);
    L(12, 19, T(MAKE), SmallB, WHITE);
    R(228, 19, T(SPACE_NEW), Caption, 0xf9b9c8);
    return sliding(a) ? a->now : OS_NEVER;
}

/* --- Keys --- */

static void belt_key(app_t *a, const os_key_t *k)
{
    unsigned c = k->code;
    if (c == OS_KEY_UP || c == OS_KEY_DOWN) {
        slide(a, a->pick + (c == OS_KEY_DOWN ? 1 : -1), a->rows);
    } else if ((c == OS_KEY_LEFT || c == OS_KEY_RIGHT) && a->rows) { /* To the next filling. */
        int i = a->pick, by = c == OS_KEY_RIGHT ? 1 : -1;
        int was = a->row[i] < OPS ? op_info[a->row[i]].kind : -1;
        while (i >= 0 && i < a->rows && (a->row[i] < OPS ? op_info[a->row[i]].kind : -1) == was)
            i += by;
        slide(a, i, a->rows);
    } else if (edit(a->filter, sizeof a->filter, k, false)) {
        sift(a);
    }
}

static void shift_key(app_t *a, unsigned c)
{
    if (c == OS_KEY_UP || c == OS_KEY_DOWN)
        slide(a, a->pick + (c == OS_KEY_DOWN ? 1 : -1), SHIFTS);
    else if (c == OS_KEY_ENTER)
        add(a, &(step_t){.op = CAESAR, .shift = (int8_t)(a->pick + 1)});
}

static void make_key(app_t *a, unsigned c)
{
    if (c == OS_KEY_UP || c == OS_KEY_DOWN)
        slide(a, a->pick + (c == OS_KEY_DOWN ? 1 : -1), MAKES);
    else if (c == ' ')
        make_value(a, a->pick);
    else if (c == OS_KEY_LEFT && a->size[a->pick]) {
        a->size[a->pick]--;
        make_value(a, a->pick);
    } else if (c == OS_KEY_RIGHT && make_info[a->pick].sizes[0] &&
               make_info[a->pick].sizes[a->size[a->pick] + 1]) {
        a->size[a->pick]++;
        make_value(a, a->pick);
    } else if (c == OS_KEY_ENTER)
        take_value(a);
}
