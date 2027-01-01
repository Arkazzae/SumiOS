/* Regular expressions for the machine. The matcher walks the pattern as it stands, so there is
 * nothing to make first and nothing to keep. What it can still try lies in the free part of the
 * block, as it never calls itself, and it takes a limited number of steps, so a script can make it
 * neither deep nor endless. See js_engine.md for what is missing. */
#include "js_small.h"
#include "js_vm.h"

enum { MOST_TIMES = 0x1ffe, CLASS = 1 << 24 };
#define ENDLESS ~0u
#define NOWHERE ~0u

/* What can still be tried, has to be put back, or is a group that the matcher is in. Places in the
 * pattern and in the text are counted from their start. */
typedef struct {
    uint32_t at;    /* in the text. Of B_SLOT: what it held. */
    uint32_t more;  /* B_RUN: down to this. B_FEW: so many more. */
    uint16_t q;     /* where it goes on. Of a group the bracket, of B_SLOT its number. */
    uint16_t end;   /* the bracket at the end of a group */
    uint16_t group; /* the one around it, or 0. They count from 1, by their place among these. */
    uint16_t what;  /* B_, and how many times before << 3 */
} back_t;
enum {
    B_GROUP,
    B_LOOK, /* (?= */
    B_NOT,  /* (?! goes on behind the group when what is in it fits nowhere. */
    B_SLOT,
    B_TRY,
    B_OPTION, /* the same, where an alternative begins */
    B_RUN,    /* one letter less, or so many bytes << 3 */
    B_FEW     /* one more letter, or the group once more */
};

/* Everything is in here and not in variables, as few of those outlive a call on this chip. */
typedef struct {
    const char *q, *end;     /* where it is in the pattern, and where that ends */
    uint32_t at, size;       /* the same for the text */
    const char *open, *last; /* The brackets of the group that it deals with. */
    uint32_t n, min, max;    /* It was there so often, and can be. */
    uint32_t group;
    back_t *first, *next, *most;
    uint32_t *slot; /* where each group begins and ends */
    int32_t steps;
    uint32_t flags, groups;
    const char *pattern, *text;
    bool few;
    /* For ASCII, whether it is known already what fits at a place, and the answer. Most of the time
     * the matcher takes many letters there. */
    const char *at_known;
    uint32_t known[4], yes[4];
} match_t;

static inline bool is_word(uint32_t c)
{
    return c - '0' < 10 || (c | 32) - 'a' < 26 || c == '_';
}

/* --- The pattern --- */

/* One letter of it, or what stands for one. \d and the like give CLASS and their letter. */
static uint32_t letter(match_t *m)
{
    const char *from;
    uint32_t c = (uint8_t)*m->q, high = 0;
    char text[4];
    if (c != '\\')
        return js_letter_at(&m->q);
    c = (uint8_t)m->q[1];
    if (memchr("dDsSwW", (int)c, 6)) {
        m->q += 2;
        return CLASS | c;
    }
    for (;;) {
        js_escape(&m->q, text);
        from = text;
        c = js_letter_at(&from);
        if (high) /* The halves of a pair are one letter here. */
            return high + (c & 0x3ff);
        if (c >> 10 != 0xd800 >> 10 || *m->q != '\\' || m->q[1] != 'u')
            return c;
        high = 0x10000 + ((c & 0x3ff) << 10);
    }
}

static uint32_t number(match_t *m)
{
    uint32_t n = 0;
    for (; m->q < m->end && is_digit(*m->q); m->q++)
        n = n < MOST_TIMES / 10 ? 10 * n + (uint32_t)(*m->q - '0') : MOST_TIMES;
    return n;
}

/* * + ? {2} {2,} {2,3}, and ? behind it. Without any it is once, and false. */
static bool times(match_t *m)
{
    const char *const q = m->q;
    char c = *q;
    m->min = c == '+';
    m->max = c == '?' ? 1 : ENDLESS;
    if (c == '{' && is_digit(q[1])) {
        m->q++;
        m->min = m->max = number(m);
        if (*m->q == ',') {
            m->q++;
            m->max = is_digit(*m->q) ? number(m) : ENDLESS;
        }
        c = *m->q == '}' ? '*' : 0;
    }
    if (m->q >= m->end || !c || !memchr("*+?", c, 3)) {
        m->q = q;
        m->min = m->max = 1;
        return m->few = false;
    }
    m->few = ++m->q < m->end && *m->q == '?';
    m->q += m->few;
    return true;
}

/* Goes into a group, over ( and what says what it is. False for a kind that is not known. Behind
 * every text there are a few bytes more to look at. */
static bool inside(match_t *m)
{
    const char *q = m->q;
    m->q++;
    if (q[1] != '?')
        return true;
    m->q = q + 3;
    if (q[2] == '<' && q[3] != '=' && q[3] != '!')
        while (m->q < m->end && *m->q++ != '>')
            ;
    else
        return q[2] == ':' || q[2] == '=' || q[2] == '!';
    return true;
}

/* Goes over a letter or a set. */
static bool behind(match_t *m)
{
    if (*m->q == '[') {
        const char *const from = m->q;
        do
            m->q += 1 + (*m->q == '\\');
        while (m->q < m->end && *m->q != ']');
        m->steps -= (int32_t)(m->q - from) / 8;
    } else if (*m->q == '\\' && m->end - m->q == 1)
        return false;
    letter(m);
    return m->q <= m->end;
}

/* Goes on to the bracket that closes what it is in, or to a | before it when `option` is given.
 * True at the end of the pattern, when nothing is wrong. */
static bool over(match_t *m, bool option)
{
    const char *const from = m->q;
    uint32_t depth = 0;
    bool some = false; /* Something stands before that can be there more than once. */
    while (m->q < m->end) {
        const char c = *m->q;
        if (c == ')' && !depth--)
            break;
        if (c == '|' && option && !depth)
            break;
        if (c == '(') {
            depth++;
            some = false;
            if (!inside(m))
                return false;
        } else if (c == ')' || c == '|' || c == '^' || c == '$') {
            some = c == ')';
            m->q++;
        } else if (times(m)) {
            if (!some || m->min > m->max)
                return false;
            some = false;
        } else {
            some = true;
            if (!behind(m))
                return false;
        }
    }
    m->steps -= (int32_t)(m->q - from) / 2;
    return !depth;
}

/* How many groups that are remembered begin before q. The first is the whole match. */
static uint32_t groups_before(match_t *m, const char *to)
{
    uint32_t n = 1;
    bool set = false;
    m->steps -= (int32_t)(to - m->pattern) / 4;
    for (const char *q = m->pattern; q < to; q++)
        if (*q == '\\')
            q++;
        else if (set)
            set = *q != ']';
        else if (*q == '[')
            set = true;
        else if (*q == '(')
            n += q[1] != '?' || q[2] == '<';
    return n;
}

static void use_pattern(match_t *m, js_text_t t)
{
    m->q = m->pattern = t.p;
    m->end = t.p + t.n;
}

val_t js_regex(js_vm_t *vm, val_t pattern, js_text_t flags)
{
    static const char letters[] = JS_RE_LETTERS;
    uint32_t bits = 0, groups;
    match_t m;
    for (uint32_t i = 0; i < flags.n; i++) {
        const char *at = memchr(letters, flags.p[i], sizeof letters - 1);
        uint32_t bit = at ? 1u << (at - letters) : bits;
        if (!at || bits & bit) {
            js_throw(vm, E_FLAGS, V_NONE);
            return V_NONE;
        }
        bits |= bit;
    }
    m.steps = 0;
    use_pattern(&m, js_text(vm, pattern));
    groups = groups_before(&m, m.end);
    if (m.end - m.q > 0xffff || groups > 255 || !over(&m, false)) {
        js_throw(vm, E_PATTERN, pattern);
        return V_NONE;
    }
    val_t proto = js_builtin(vm, B_REGEXP_PROTO);
    val_t regex = proto ? js_object(vm, C_REGEX, REGEX_WORDS, proto) : proto;
    if (regex) {
        cell(vm, regex)[REGEX_PATTERN] = pattern;
        cell(vm, regex)[REGEX_FLAGS] = from_int((int32_t)(bits | groups << 8));
    }
    return regex;
}

val_t js_copy_regex(js_vm_t *vm, val_t regex)
{
    val_t copy = js_object(vm, C_REGEX, REGEX_WORDS, vm->root[ROOT_BUILTIN + B_REGEXP_PROTO]);
    if (copy)
        memcpy(&cell(vm, copy)[REGEX_PATTERN], &cell(vm, regex)[REGEX_PATTERN], 8);
    return copy;
}

/* --- Matching --- */

static void put(match_t *m, uint32_t what, const char *q)
{
    back_t *b = m->next++;
    b->at = m->at;
    b->q = (uint16_t)(q - m->pattern);
    b->end = (uint16_t)(m->last - m->pattern);
    b->group = (uint16_t)m->group;
    b->what = (uint16_t)what;
}

static void set_slot(match_t *m, uint32_t i, uint32_t at)
{
    put(m, B_SLOT, m->pattern + i);
    m->next[-1].at = m->slot[i];
    m->slot[i] = at;
}

/* The group that a \1 at q means, or 0. */
static const uint32_t *same_as(match_t *m)
{
    const char *q = m->open;
    if (*q != '\\' || q[1] == '0' || !is_digit(q[1]))
        return NULL;
    m->q = q + 1;
    uint32_t n = number(m);
    return n < m->groups ? &m->slot[2 * n] : NULL;
}

static bool between(uint32_t c, uint32_t low, uint32_t high)
{
    return c - low <= high - low;
}

/* Whether a letter of the text, from p to `to`, fits what stands at m->q. */
static bool fits(match_t *m, const char *p, const char *to)
{
    const char *from = p;
    const uint32_t c = js_letter_at(&from);
    const bool set = *m->q == '[';
    uint32_t small = c, capital = c;
    bool inverse = false, yes = false;
    if (*m->q == '.')
        return m->flags & JS_RE_ALL || !(c == '\n' || c == '\r' || c >> 1 == 0x2028 >> 1);
    if (m->flags & JS_RE_FOLD) {
        small = js_case(c, false);
        capital = js_case(c, true);
    }
    if (set)
        inverse = *++m->q == '^';
    m->q += inverse;
    from = m->q;
    while (!yes && !(set && *m->q == ']')) {
        uint32_t low = letter(m), high = low;
        if (low & CLASS) {
            uint32_t kind = (low | 32) & 0xff;
            yes = kind == 'd'   ? is_digit((char)c)
                  : kind == 's' ? js_skip_space(p, to) == to
                                : is_word(c);
            yes = yes == !!(low & 32);
        } else {
            if (set && *m->q == '-' && m->q[1] != ']') {
                m->q++;
                high = letter(m);
            }
            yes = between(c, low, high) || between(small, low, high) || between(capital, low, high);
        }
        if (!set)
            break;
    }
    m->steps -= (int32_t)(m->q - from);
    return yes != inverse;
}

/* Takes a letter of the text when it fits what stands at m->open. */
static bool take(match_t *m)
{
    const char *const p = m->text + m->at, *to = p, *const end = m->text + m->size;
    const uint32_t *same;
    const uint32_t c = p < end ? (uint8_t)*p : 0x80, i = c >> 5, bit = 1u << (c & 31);
    if (m->open == m->at_known && c < 0x80 && m->known[i] & bit) {
        m->at += !!(m->yes[i] & bit);
        return m->yes[i] & bit;
    }
    if (is_word((uint8_t)*m->open) && !(m->flags & JS_RE_FOLD)) { /* most letters */
        if (p == end || *p != *m->open)
            return false;
        to++;
    } else if ((same = same_as(m))) {
        uint32_t n = same[1] == NOWHERE ? 0 : same[1] - same[0];
        m->steps -= (int32_t)n / 8;
        if (n > (size_t)(end - p) || memcmp(p, m->text + same[0], n))
            return false;
        to += n;
    } else {
        if (p == end)
            return false;
        js_letter_at(&to);
        to = to < end ? to : end;
        m->q = m->open;
        bool yes = fits(m, p, to);
        if (c < 0x80) {
            if (m->open != m->at_known)
                memset(m->known, 0, sizeof m->known);
            m->at_known = m->open;
            m->known[i] |= bit;
            m->yes[i] = yes ? m->yes[i] | bit : m->yes[i] & ~bit;
        }
        if (!yes)
            return false;
    }
    m->at = (uint32_t)(to - m->text);
    return true;
}

/* Goes into the group at m->open. */
static void enter(match_t *m, uint32_t what)
{
    put(m, what | (m->n < MOST_TIMES ? m->n : MOST_TIMES) << 3, m->open);
    m->group = (uint32_t)(m->next - m->first);
    if (m->n) { /* The groups in a loop found nothing yet. */
        uint32_t i = 2 * groups_before(m, m->open), to = 2 * groups_before(m, m->last);
        m->steps -= (int32_t)(to - i);
        for (; i < to; i++)
            set_slot(m, i, NOWHERE);
    }
    m->q = m->open;
    inside(m);
}

/* The group was there m->n times, and m->q is behind it. Whether it goes into it again. */
static bool again(match_t *m)
{
    if (m->n >= m->max)
        return false;
    if (m->n >= m->min) {
        if (m->few) {
            put(m, B_FEW | m->n << 3, m->open);
            return false;
        }
        put(m, B_TRY, m->q);
    }
    enter(m, B_GROUP);
    return true;
}

/* Takes as many letters as it should of what stands at m->q. */
static bool run(match_t *m)
{
    uint32_t least = m->at, from, n = 0;
    m->open = m->q;
    behind(m);
    times(m);
    const char *const q = m->q;
    while (n < (m->few ? m->min : m->max)) {
        from = m->at;
        if (!take(m))
            break;
        if (++n == m->min)
            least = m->at;
        if (m->at == from) /* \1 when that is nothing */
            n = m->max;
    }
    m->q = q;
    m->steps -= (int32_t)(m->at - least);
    if (n < m->min)
        return false;
    if (m->few && n < m->max) {
        put(m, B_FEW, m->open);
        m->next[-1].more = m->max - n;
    } else if (m->at > least) {
        put(m, B_RUN, q);
        m->next[-1].more = least;
        m->next[-1].end = (uint16_t)(same_as(m) ? (m->at - least) / (n - m->min) : 0);
        m->q = q;
    }
    return true;
}

/* The end of a group. Whether that is well. Then m->n says how often it was there, or 0 when it
 * only looks ahead. */
static bool leave(match_t *m)
{
    back_t *b = m->first + m->group - 1;
    const back_t g = *b;
    m->open = m->pattern + g.q;
    m->last = m->pattern + g.end;
    m->q = m->last + 1;
    m->group = g.group;
    times(m);
    if ((g.what & 7) != B_GROUP) {
        /* What could be tried inside is settled. Slots still have to be put back. */
        const back_t *from = b;
        while (++from < m->next)
            if ((from->what & 7) == B_SLOT)
                *b++ = *from;
        m->next = b;
        m->at = g.at;
        m->n = 0;
        return (g.what & 7) == B_LOOK;
    }
    m->n = (g.what >> 3) + 1u;
    if (m->at == g.at && m->n > m->min)
        return false;
    if (m->open[1] != '?' || m->open[2] == '<') {
        uint32_t i = 2 * groups_before(m, m->open);
        set_slot(m, i, g.at);
        set_slot(m, i + 1, m->at);
    }
    return true;
}

/* Goes back to the last thing that can still be tried. */
static bool back(match_t *m, bool *option)
{
    while (m->next > m->first) {
        back_t *b = --m->next;
        const uint32_t what = b->what & 7;
        m->steps--;
        if (what == B_SLOT)
            m->slot[b->q] = b->at;
        if (what < B_NOT || what == B_SLOT)
            continue;
        m->at = b->at;
        m->q = m->open = m->pattern + b->q;
        m->last = m->pattern + b->end;
        m->group = b->group;
        *option = what == B_OPTION;
        if (what == B_NOT) {
            m->q = m->last + 1;
            times(m);
        } else if (what == B_RUN) {
            /* A plain letter that has to come next is looked for right here. */
            const bool plain = m->q < m->end && is_word((uint8_t)*m->q) &&
                               (m->q + 1 == m->end || !memchr("*?{", m->q[1], 3)) &&
                               !(m->flags & JS_RE_FOLD);
            m->at -= b->end ? b->end : 1;
            if (!b->end)
                while (m->at > b->more && (((uint8_t)m->text[m->at] & 0xc0) == 0x80 ||
                                           (plain && m->text[m->at] != *m->q)))
                    m->at--;
            m->steps -= (int32_t)(b->at - m->at) / 2;
            if (m->at > b->more) {
                b->at = m->at;
                m->next++;
            }
        } else if (what == B_FEW) {
            if (*m->q == '(') {
                m->n = b->what >> 3;
                enter(m, B_GROUP);
                *option = true;
                return true;
            }
            if (!take(m))
                continue;
            if (b->more > 1 && m->at > b->at) {
                b->at = m->at;
                b->more -= b->more != ENDLESS;
                m->next++;
            }
            m->q = m->open;
            behind(m);
            times(m);
        }
        return true;
    }
    return false;
}

static bool edge(const match_t *m, uint32_t at)
{
    return at < m->size && is_word((uint8_t)m->text[at]);
}

/* For ^ and $ with the flag m. The two line ends outside ASCII are none here. */
static bool ends_line(const match_t *m, uint32_t at)
{
    return m->flags & JS_RE_LINES && (m->text[at] == '\n' || m->text[at] == '\r');
}

typedef enum { NOT_FOUND, FOUND, NO_ROOM } went_t;

static went_t match(match_t *m, bool option)
{
    m->next = m->first;
    m->group = 0;
    m->q = m->pattern;
    memset(m->slot, 0xff, 8 * m->groups);
    m->slot[0] = m->at;
    m->steps -= 10 + (int32_t)m->groups / 8;
    for (;;) {
        bool well = true;
        if ((m->steps -= 4) < 0 || m->next >= m->most)
            return NO_ROOM;
        if (option) {
            const char *q = m->q;
            over(m, true);
            if (m->q < m->end && *m->q == '|')
                put(m, B_OPTION, m->q + 1);
            m->q = q;
            option = false;
        }
        switch (m->q < m->end ? *m->q : ')') {
        case ')':
        case '|':
            if (!m->group) {
                m->slot[1] = m->at;
                return FOUND;
            }
            well = leave(m);
            option = well && m->n && again(m);
            break;
        case '(':
            m->open = m->q;
            inside(m);
            over(m, false);
            m->last = m->q++;
            m->n = 0;
            times(m);
            if (m->open[1] != '?' || (m->open[2] != '=' && m->open[2] != '!'))
                option = again(m);
            else if ((option = m->min)) /* (?=a)* takes no letter, so it counts for nothing. */
                enter(m, m->open[2] == '=' ? B_LOOK : B_NOT);
            break;
        case '^':
            m->q++;
            well = !m->at || ends_line(m, m->at - 1);
            break;
        case '$':
            m->q++;
            well = m->at == m->size || ends_line(m, m->at);
            break;
        case '\\':
            if ((m->q[1] | 32) == 'b') {
                well = (m->at && edge(m, m->at - 1)) != edge(m, m->at);
                well = well == (m->q[1] == 'b');
                m->q += 2;
                break;
            }
            /* fall through */
        default:
            well = run(m);
        }
        if (!well && !back(m, &option))
            return NOT_FOUND;
    }
}

const uint32_t *js_search(js_vm_t *vm, val_t regex, val_t text, uint32_t at)
{
    enum { MOST_STEPS = 1 << 18 }; /* of about 70 instructions */
    match_t m;
    js_text_t t = js_text(vm, text);
    m.flags = js_regex_flags(vm, regex);
    m.groups = m.flags >> 8;
    if (!js_room(vm, 8 * m.groups + 1024))
        return NULL;
    m.text = t.p;
    m.size = t.n;
    m.steps = MOST_STEPS;
    m.slot = (uint32_t *)(void *)vm->limit - 2 * m.groups;
    m.first = (back_t *)(void *)vm->free;
    /* A step adds a few, and two for each group. */
    size_t room = (size_t)((char *)m.slot - vm->free) / sizeof(back_t);
    m.most = m.first + (room < 0xffff ? room : 0xffff) - 2 * m.groups - 6;
    use_pattern(&m, js_text(vm, cell(vm, regex)[REGEX_PATTERN]));
    m.at_known = NULL;
    /* How most patterns begin makes short work of most places. */
    const char first = *m.pattern;
    bool alone = over(&m, true) && m.q >= m.end,
         here = m.flags & JS_RE_HERE || (alone && first == '^' && !(m.flags & JS_RE_LINES));
    bool lead = false; /* A letter that fits what stands first has to be there. */
    m.q = m.pattern;
    if (alone && !here && m.q < m.end && !memchr("(^$", first, 3) && (m.q[1] | 32) != 'b') {
        behind(&m);
        times(&m);
        lead = m.min;
    }
    went_t went;
    for (;;) {
        m.at = at;
        m.open = m.pattern;
        went = NOT_FOUND;
        m.steps--;
        if (!lead || take(&m)) {
            m.at = at;
            went = match(&m, !alone);
        }
        if (went != NOT_FOUND || here || at >= t.n)
            break;
        const char *next = t.p + at;
        js_letter_at(&next);
        at = (uint32_t)(next - t.p);
        at = at < t.n ? at : t.n;
    }
    vm->charge += (MOST_STEPS - m.steps) / 4;
    if (went == FOUND) {
        vm->limit = (char *)m.slot; /* What the caller makes now has to leave them as they are. */
        return m.slot;
    }
    if (went == NO_ROOM && m.steps < 0)
        js_throw(vm, E_LONG, V_NONE);
    else if (went == NO_ROOM)
        js_room(vm, (uint32_t)(vm->limit - vm->free) + 4096);
    return NULL;
}
