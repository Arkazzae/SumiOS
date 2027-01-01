/* The grammar. See js.h for what comes out.
 *
 * Values never call themselves. What is open, such as a bracket, a sign that waits for its right
 * side or a function among its parameters, is a node too: it waits at the far end of the same
 * memory and moves to the front when it is complete. Only statements inside each other take stack,
 * at most DEEPEST times. */
#include "js_scan.h"
#include <string.h>

/* clang-format off */
enum {
    T_EOF, T_LBRACE, T_RBRACE, T_LPAREN, T_RPAREN, T_LBRACK, T_RBRACK, T_SEMI, T_COMMA, T_COLON,
    T_TILDE, T_TEMPLATE, /* so far as in js_kinds */
    T_NUMBER, T_STRING, T_PRIVATE, T_DOT, T_DOTS, T_QUESTION, T_CHAIN, T_ARROW, T_NOT, T_STEP,
    T_ASSIGN, T_BINARY,
    T_NAME, /* From here on the words, and up to T_YIELD they can be names. */
    T_AS, T_ASYNC, T_AWAIT, T_FROM, T_GET, T_LET, T_OF, T_SET, T_STATIC, T_YIELD,
    T_BREAK, T_CASE, T_CATCH, T_CLASS, T_CONST, T_CONTINUE, T_DEBUGGER, T_DEFAULT, T_DELETE, T_DO,
    T_ELSE, T_EXPORT, T_EXTENDS, T_FALSE, T_FINALLY, T_FOR, T_FUNCTION, T_IF, T_IMPORT, T_IN,
    T_INSTANCEOF, T_NEW, T_NULL, T_RETURN, T_SUPER, T_SWITCH, T_THIS, T_THROW, T_TRUE, T_TRY,
    T_TYPEOF, T_VAR, T_VOID, T_WHILE, T_WITH
};
/* clang-format on */
_Static_assert(T_TEMPLATE == (int)KIND_TEMPLATE && T_COMMA == (int)KIND_COMMA, "js_kinds");

/* Statements inside each other, each with 80 bytes of stack: less than 7 KB in all. */
enum { DEEPEST = 80 };
/* How strongly a sign binds. */
/* clang-format off */
enum {
    ASSIGNING, NULLISH, OR, AND, BIT_OR, XOR, BIT_AND, EQUAL, COMPARE, SHIFT, SUM, PRODUCT, POWER,
    PREFIX, NEWEST
};
/* clang-format on */
enum { IN_ASYNC = 1, IN_GENERATOR = 2, IN_FUNCTION = 4, FLAGS_AT = 5 };

static bool failed(js_t *j, const char *why)
{
    if (!j->error) {
        j->error = why;
        j->error_at = (uint32_t)(j->tok - j->src);
    }
    j->t = T_EOF;
    j->tok = j->p = j->end;
    return false;
}

static void full(js_t *j)
{
    failed(j, "the script is too large");
}

/* More nodes would help, which whoever called can find. */
static void no_room(js_t *j)
{
    if (!j->error)
        j->full = true;
    failed(j, "no room for more nodes");
}

static inline void emit(js_t *j, int kind, int op, uint32_t kids, uint32_t at)
{
    js_node_t *n = j->out;
    if (n == j->open || kids > UINT16_MAX) {
        if (n == j->open)
            no_room(j);
        else
            full(j);
        return;
    }
    n->head = (uint32_t)kind | (uint32_t)op << 8 | kids << 16;
    n->at = at;
    j->out = n + 1;
}

/* A node that is not complete yet. */
static inline void push(js_t *j, int kind, int op, uint32_t kids, uint32_t at)
{
    js_node_t *n = j->open;
    if (n == j->out) {
        no_room(j);
        return;
    }
    n--;
    n->head = (uint32_t)kind | (uint32_t)op << 8 | kids << 16;
    n->at = at;
    j->open = n;
}

/* The last open node is complete. It always has room, as it leaves its place at the far end. */
static inline void done(js_t *j, int kind, int op, uint32_t kids)
{
    js_node_t *n = j->out, *e = j->open;
    uint32_t at = e->at;
    j->open = e + 1;
    n->head = (uint32_t)kind | (uint32_t)op << 8 | kids << 16;
    n->at = at;
    j->out = n + 1;
}

static inline uint32_t here(const js_t *j)
{
    return (uint32_t)(j->tok - j->src);
}

/* --- Words, numbers and signs --- */

/* The words from T_AS on. Two letters and the length say which one a name could be: no two of these
 * share a place. */
/* clang-format off */
static const char texts[][11] = {
    "as", "async", "await", "from", "get", "let", "of", "set", "static", "yield", "break", "case",
    "catch", "class", "const", "continue", "debugger", "default", "delete", "do", "else", "export",
    "extends", "false", "finally", "for", "function", "if", "import", "in", "instanceof", "new",
    "null", "return", "super", "switch", "this", "throw", "true", "try", "typeof", "var", "void",
    "while", "with"};
/* clang-format on */
#define PLACE(a, b, n) (((a) + 13 * (b) + 11 * (n)) & 127)
#define AT(a, b, n)    [PLACE(a, b, n)]
/* clang-format off */
static const uint8_t places[128] = {
    AT('a', 's', 2) = T_AS, AT('a', 's', 5) = T_ASYNC, AT('a', 'w', 5) = T_AWAIT,
    AT('f', 'r', 4) = T_FROM, AT('g', 'e', 3) = T_GET, AT('l', 'e', 3) = T_LET,
    AT('o', 'f', 2) = T_OF, AT('s', 'e', 3) = T_SET, AT('s', 't', 6) = T_STATIC,
    AT('y', 'i', 5) = T_YIELD, AT('b', 'r', 5) = T_BREAK, AT('c', 'a', 4) = T_CASE,
    AT('c', 'a', 5) = T_CATCH, AT('c', 'l', 5) = T_CLASS, AT('c', 'o', 5) = T_CONST,
    AT('c', 'o', 8) = T_CONTINUE, AT('d', 'e', 8) = T_DEBUGGER, AT('d', 'e', 7) = T_DEFAULT,
    AT('d', 'e', 6) = T_DELETE, AT('d', 'o', 2) = T_DO, AT('e', 'l', 4) = T_ELSE,
    AT('e', 'x', 6) = T_EXPORT, AT('e', 'x', 7) = T_EXTENDS, AT('f', 'a', 5) = T_FALSE,
    AT('f', 'i', 7) = T_FINALLY, AT('f', 'o', 3) = T_FOR, AT('f', 'u', 8) = T_FUNCTION,
    AT('i', 'f', 2) = T_IF, AT('i', 'm', 6) = T_IMPORT, AT('i', 'n', 2) = T_IN,
    AT('i', 'n', 10) = T_INSTANCEOF, AT('n', 'e', 3) = T_NEW, AT('n', 'u', 4) = T_NULL,
    AT('r', 'e', 6) = T_RETURN, AT('s', 'u', 5) = T_SUPER, AT('s', 'w', 6) = T_SWITCH,
    AT('t', 'h', 4) = T_THIS, AT('t', 'h', 5) = T_THROW, AT('t', 'r', 4) = T_TRUE,
    AT('t', 'r', 3) = T_TRY, AT('t', 'y', 6) = T_TYPEOF, AT('v', 'a', 3) = T_VAR,
    AT('v', 'o', 4) = T_VOID, AT('w', 'h', 5) = T_WHILE, AT('w', 'i', 4) = T_WITH};
/* clang-format on */

/* T_NAME or one of the words. */
static inline int word(const char *p, size_t n)
{
    if (n < 2 || n > 10)
        return T_NAME;
    int t = places[PLACE((uint8_t)p[0], (uint8_t)p[1], n)];
    if (!t)
        return T_NAME;
    const char *text = texts[t - T_AS];
    for (size_t i = 0; i < n; i++)
        if (text[i] != p[i])
            return T_NAME;
    return text[n] ? T_NAME : t;
}

static inline bool name_like(int t)
{
    return t >= T_NAME && t <= T_YIELD;
}

/* One of the two line separators that are not ASCII. */
static bool separator(const char *p)
{
    return *p == '\xe2' && p[1] == '\x80' && (p[2] & 0xfe) == 0xa8;
}

/* How many bytes at p, which is not ASCII, are a letter. 0 when it ends a name, and then *skip is
 * the length of the space it is, and *line whether it ends a line. */
static int letter(const char *p, int *skip, bool *line)
{
    *skip = js_wide_space(p);
    if (separator(p))
        *line = true;
    if (*skip)
        return 0;
    int n = 1;
    while (n < 4 && (p[n] & 0xc0) == 0x80)
        n++;
    return n;
}

static const char *digits(const char *p, int base)
{
    for (;; p++) {
        int c = *p | 32;
        int v = *p >= '0' && *p <= '9' ? *p - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 99;
        if (v >= base && *p != '_')
            return p;
    }
}

/* The rest of a name with a letter that is not ASCII or an escape at p. NULL after an error. */
static const char *odd_name(js_t *j, const char *p)
{
    for (;; p = js_name(p)) {
        if (*p == '\\') {
            const char *from = p + 2;
            if (p[1] == 'u' && *from == '{') {
                p = digits(++from, 16);
                if (p > from && *p == '}') {
                    p++;
                    continue;
                }
            } else if (p[1] == 'u') {
                p = digits(from, 16);
                if (p >= from + 4) {
                    p = from + 4;
                    continue;
                }
            }
            failed(j, "a stray backslash");
            return NULL;
        }
        int skip;
        bool line;
        int n = (signed char)*p < 0 ? letter(p, &skip, &line) : 0;
        if (!n)
            return p;
        p += n;
    }
}

static const char *number(js_t *j, const char *p)
{
    int base = 10, x = p[1] | 32;
    if (*p == '0' && (x == 'x' || x == 'o' || x == 'b'))
        base = x == 'x' ? 16 : x == 'o' ? 8 : 2;
    const char *from = p;
    if (base != 10) {
        p = digits(p + 2, base);
        if (p == from + 2)
            failed(j, "a number without digits");
    } else {
        p = digits(p, 10);
        if (*p != 'n') {
            if (*p == '.')
                p = digits(p + 1, 10);
            if (*p == 'e' || *p == 'E') {
                p += p[1] == '+' || p[1] == '-' ? 2 : 1;
                const char *e = p;
                p = digits(p, 10);
                if (p == e)
                    failed(j, "a number without an exponent");
            }
        }
    }
    if (*p == 'n')
        p++;
    if (js_kinds[(uint8_t)*p] & KIND_NAME)
        failed(j, "a name right after a number");
    return p;
}

/* Behind a comment at p that ends with its line. */
static const char *line_end(const js_t *j, const char *p)
{
    static const js_set_t ends = JS_SET('\n', '\r', '\xe2');
    do
        p = js_find(p + 1, j->end, &ends);
    while (p < j->end && *p == '\xe2' && !separator(p));
    return p;
}

/* Behind a comment of the other kind, with j->line set when a line ended in it. */
static const char *comment_end(js_t *j, const char *p)
{
    static const js_set_t ends = JS_SET('*', '\n', '\xe2');
    const char *from = p;
    for (p += 2; (p = js_find(p, j->end, &ends)) < j->end; p++) {
        if (*p == '*' && p[1] == '/') {
            /* \r without \n is too rare for a place among the three. */
            if (!j->line && memchr(from, '\r', (size_t)(p - from)))
                j->line = true;
            return p + 2;
        }
        if (*p == '\n' || separator(p))
            j->line = true;
    }
    j->tok = from;
    failed(j, "a comment without an end");
    return NULL;
}

/* The next token. At the end of the source, and after an error, it is T_EOF again and again. */
static void next(js_t *j)
{
    static const js_set_t in_quotes[2] = {JS_SET('"', '\\', '\n'), JS_SET('\'', '\\', '\n')};
    const char *p = j->p;
    unsigned k;
    int t, n = 1, op = 0, skip;
    if (j->error)
        return;
    j->line = false;
    for (;;) {
        k = js_kinds[(uint8_t)*p];
        if (k & KIND_NAME) {
            j->tok = p;
            if (k == KIND_DIGIT) {
                const char *q = p + 1;
                while ((unsigned)(*q - '0') < 10)
                    q++;
                if (js_kinds[(uint8_t)*q] & KIND_NAME || *q == '.')
                    q = number(j, p);
                if (!j->error) {
                    j->t = T_NUMBER;
                    j->p = q;
                }
                return;
            }
            const char *q = js_name(p + 1);
            if (*q == '\\' || (signed char)*q < 0) {
                bool plain = *q != '\\' && !letter(q, &skip, &(bool){0});
                if (!plain) {
                    q = odd_name(j, q);
                    if (q) {
                        j->p = q;
                        j->t = T_NAME;
                    }
                    return;
                }
            }
            j->p = q;
            j->t = (uint8_t)word(p, (size_t)(q - p));
            return;
        }
        if (k - 1 < KIND_TEMPLATE) {
            j->tok = p;
            j->p = p + 1;
            j->t = (uint8_t)k;
            return;
        }
        switch (k) {
        case KIND_LINE:
            j->line = true;
            /* fall through */
        case KIND_SPACE:
            p++;
            continue;
        case KIND_SLASH:
            if (p[1] == '/') {
                p = line_end(j, p);
                continue;
            }
            if (p[1] == '*') {
                p = comment_end(j, p);
                if (!p)
                    return;
                continue;
            }
            op = JS_DIV;
            k = PRODUCT;
            break;
        case KIND_HIGH:
            j->tok = p;
            if (!letter(p, &skip, &j->line)) {
                p += skip;
                continue;
            }
            p = odd_name(j, p);
            if (p) {
                j->p = p;
                j->t = T_NAME;
            }
            return;
        case KIND_BACKSLASH:
            j->tok = p;
            p = odd_name(j, p);
            if (p) {
                j->p = p;
                j->t = T_NAME;
            }
            return;
        case KIND_ZERO:
            j->tok = p;
            if (p < j->end) {
                failed(j, "a zero byte");
                return;
            }
            j->p = j->tok = j->end;
            j->t = T_EOF;
            return;
        case KIND_QUOTE: {
            const js_set_t *ends = &in_quotes[*p == '\''];
            const char *q = js_find(p + 1, j->end, ends);
            j->tok = p;
            while (q < j->end && *q == '\\')
                q = js_find(q + (q[1] == '\r' && q[2] == '\n' ? 3 : 2), j->end, ends);
            if (q >= j->end || *q == '\n') {
                failed(j, "a string without an end");
                return;
            }
            j->p = q + 1;
            j->t = T_STRING;
            return;
        }
        case KIND_DOT:
            if ((unsigned)(p[1] - '0') < 10) {
                j->tok = p;
                p = number(j, p);
                if (!j->error) {
                    j->t = T_NUMBER;
                    j->p = p;
                }
                return;
            }
            t = T_DOT;
            if (p[1] == '.' && p[2] == '.') {
                t = T_DOTS;
                n = 3;
            }
            goto sign;
        case KIND_EQUAL:
            t = T_ASSIGN;
            op = 0;
            if (p[1] == '>') {
                t = T_ARROW;
                n = 2;
            } else if (p[1] == '=') {
                n = p[2] == '=' ? 3 : 2;
                op = n == 3 ? JS_SAME : JS_EQUAL;
                k = EQUAL;
                goto compared;
            }
            goto sign;
        case KIND_NOT:
            t = T_NOT;
            op = JS_NOT;
            if (p[1] == '=') {
                n = p[2] == '=' ? 3 : 2;
                op = n == 3 ? JS_DIFFERENT : JS_UNEQUAL;
                k = EQUAL;
                goto compared;
            }
            goto sign;
        case KIND_MINUS:
            /* The end of an HTML comment counts as one of its own, where a line begins. */
            if (p[1] == '-' && p[2] == '>' && !j->module && (j->line || !j->tok)) {
                p = line_end(j, p);
                continue;
            }
            /* fall through */
        case KIND_PLUS:
            op = *p == '+' ? JS_ADD : JS_SUB;
            k = SUM;
            if (p[1] == *p) {
                t = T_STEP;
                n = 2;
                goto sign;
            }
            break;
        case KIND_STAR:
            op = JS_MUL;
            k = PRODUCT;
            if (p[1] == '*') {
                op = JS_POWER;
                k = POWER;
                n = 2;
            }
            break;
        case KIND_PERCENT:
            op = JS_MOD;
            k = PRODUCT;
            break;
        case KIND_AND:
            op = JS_BIT_AND;
            k = BIT_AND;
            if (p[1] == '&') {
                op = JS_AND;
                k = AND;
                n = 2;
            }
            break;
        case KIND_OR:
            op = JS_BIT_OR;
            k = BIT_OR;
            if (p[1] == '|') {
                op = JS_OR;
                k = OR;
                n = 2;
            }
            break;
        case KIND_XOR:
            op = JS_XOR;
            k = XOR;
            break;
        case KIND_LESS:
            if (p[1] == '!' && p[2] == '-' && p[3] == '-' && !j->module) {
                p = line_end(j, p);
                continue;
            }
            /* fall through */
        case KIND_MORE:
            op = *p == '<' ? JS_LESS : JS_MORE;
            if (p[1] == *p) {
                op = *p == '<' ? JS_LEFT : JS_RIGHT;
                k = SHIFT;
                n = 2;
                if (*p == '>' && p[2] == '>') {
                    op = JS_RIGHT_ZERO;
                    n = 3;
                }
                break;
            }
            if (p[1] == '=') {
                op += JS_LESS_EQUAL - JS_LESS;
                n = 2;
            }
            k = COMPARE;
            goto compared;
        case KIND_QUESTION:
            t = T_QUESTION;
            if (p[1] == '?') {
                op = JS_NULLISH;
                k = NULLISH;
                n = 2;
                break;
            }
            if (p[1] == '.' && (unsigned)(p[2] - '0') >= 10) {
                t = T_CHAIN;
                n = 2;
            }
            goto sign;
        case KIND_HASH:
            if (p == j->src && p[1] == '!') {
                p = line_end(j, p);
                continue;
            }
            j->tok = p;
            p = js_kinds[(uint8_t)p[1]] == KIND_DIGIT ? NULL : odd_name(j, js_name(p + 1));
            if (!p || p == j->tok + 1) {
                failed(j, "a stray #");
                return;
            }
            j->p = p;
            j->t = T_PRIVATE;
            return;
        default:
            j->tok = p;
            failed(j, "a sign that means nothing here");
            return;
        }
        /* a += b and the like. */
        if (p[n] == '=') {
            n++;
            t = T_ASSIGN;
            goto sign;
        }
    compared:
        t = T_BINARY;
        j->prec = (uint8_t)k;
    sign:
        j->tok = p;
        j->p = p + n;
        j->t = (uint8_t)t;
        j->op = (uint8_t)op;
        return;
    }
}

/* The same where a sign that stands alone is likely, which takes no call. */
static inline void step(js_t *j)
{
    const char *p = j->p;
    unsigned k = js_kinds[(uint8_t)*p];
    if (k - 1 < KIND_TEMPLATE) {
        j->tok = p;
        j->p = p + 1;
        j->line = false;
        j->t = (uint8_t)k;
    } else
        next(j);
}

static bool eat(js_t *j, int t)
{
    if (j->t != t)
        return false;
    next(j);
    return true;
}

static void want(js_t *j, int t, const char *why)
{
    if (j->t == t)
        next(j);
    else
        failed(j, why);
}

static void semicolon(js_t *j)
{
    if (j->t == T_SEMI)
        next(j);
    else if (j->t != T_RBRACE && j->t != T_EOF && !j->line)
        failed(j, "no ; here");
}

/* The token after this one, or the `far`th, without going there. */
static __attribute__((noinline)) int ahead(js_t *j, int far, bool *line)
{
    const char *tok = j->tok, *p = j->p;
    uint8_t t = j->t, op = j->op, prec = j->prec;
    bool was = j->line;
    const char *error = j->error;
    *line = false;
    while (far--) {
        next(j);
        *line = *line || j->line;
    }
    int found = j->t;
    j->tok = tok;
    j->p = p;
    j->t = t;
    j->op = op;
    j->prec = prec;
    j->line = was;
    j->error = error; /* Whatever is wrong there comes again when the parser gets to it. */
    return found;
}

/* --- What can be a pattern --- */

/* {a = 1} is an object until a later = or => shows that it was a pattern. So each object, list and
 * bracket says in `op` what it could not be. */
enum {
    HOLDS = 1,      /* {a = 1}, which is no value */
    NO_NAME = 2,    /* something that is no parameter or variable */
    NO_PLACE = 4,   /* something that cannot be set */
    ONLY_ARROW = 8, /* (a,) or (...a) */
    OF_ASYNC = 32,  /* async(...), which can turn out to be an arrow function */
    OF_NEW = 64
};

static unsigned shape(const js_node_t *n)
{
    switch (n->kind) {
    case N_NAME:
        return 0;
    case N_ARRAY:
    case N_OBJECT:
    case N_SPREAD:
        return n->op & (HOLDS | NO_NAME | NO_PLACE);
    case N_ASSIGN:
        return n->op ? NO_NAME | NO_PLACE : 0;
    case N_MEMBER:
    case N_INDEX:
        return n->op ? NO_NAME | NO_PLACE : NO_NAME;
    case N_PAREN:
        return NO_NAME | (n->op & NO_PLACE);
    default:
        return NO_NAME | NO_PLACE;
    }
}

/* Whether `a op= b` may have the node as its a. What a call gives back can be set as far as the
 * grammar goes: pages have such code where it never runs. */
static bool settable(const js_node_t *n, int op)
{
    if (n->kind == N_NAME || n->kind == N_CALL)
        return true;
    if (op && (n->kind == N_ARRAY || n->kind == N_OBJECT))
        return false;
    return n->kind != N_ASSIGN && n->kind != N_SPREAD && !(shape(n) & NO_PLACE);
}

/* --- Values --- */

static bool spells(const js_t *j, const char *word)
{
    size_t n = strlen(word);
    return j->t == T_NAME && (size_t)(j->p - j->tok) == n && !memcmp(j->tok, word, n);
}

/* Skip a body at { and leave N_BODY for it. */
static void body(js_t *j)
{
    const char *from = j->tok;
    if (j->t != T_LBRACE) {
        failed(j, "no { for a function");
        return;
    }
    const char *behind = js_skip(j, from);
    if (!behind) {
        failed(j, j->full ? "no room for more nodes" : "a function without an end");
        return;
    }
    uint32_t size = (uint32_t)(behind - from);
    j->functions++;
    emit(j, N_BODY, size >> 16, size & 0xffff, (uint32_t)(from - j->src));
    j->p = behind;
    next(j);
}

/* A regular expression, whose first slash was taken for a sign. */
static void regular(js_t *j)
{
    const char *p = j->tok + 1;
    for (bool set = false; set || *p != '/'; p++) {
        if (*p == '\\')
            p++;
        else if (*p == '[')
            set = true;
        else if (*p == ']')
            set = false;
        if (*p == '\n' || *p == '\r' || p >= j->stop) {
            failed(j, "a regular expression without an end");
            return;
        }
    }
    emit(j, N_REGEX, 0, 0, here(j));
    j->p = js_name(p + 1);
    next(j);
}

/* What `async` begins: 1 a function, 2 an arrow function with one name, 0 nothing. */
static __attribute__((noinline)) int after_async(js_t *j)
{
    bool line;
    int t = ahead(j, 1, &line);
    if (line)
        return 0;
    return t == T_FUNCTION ? 1 : name_like(t) && ahead(j, 2, &line) == T_ARROW && !line ? 2 : 0;
}

/* get, set, async and * in front of a method, and static in a class. They can be names too. */
static __attribute__((noinline)) int modifiers(js_t *j, bool of_class, int *flags)
{
    int kind = 0;
    bool line;
    if (of_class && j->t == T_STATIC) {
        int t = ahead(j, 1, &line);
        if (t != T_LPAREN && t != T_ASSIGN && t != T_SEMI && t != T_RBRACE) {
            next(j);
            kind = JS_STATIC;
        }
    }
    if (j->t == T_GET || j->t == T_SET || j->t == T_ASYNC) {
        int t = ahead(j, 1, &line);
        bool star = t == T_BINARY && j->t != T_ASYNC;
        if (t != T_LPAREN && t != T_COMMA && t != T_COLON && t != T_RBRACE && t != T_ASSIGN &&
            t != T_SEMI && t != T_EOF && !star && !(j->t == T_ASYNC && line)) {
            if (j->t == T_ASYNC)
                *flags |= F_ASYNC;
            else
                kind |= j->t == T_GET ? JS_GET : JS_SET;
            next(j);
        }
    }
    if (j->t == T_BINARY && j->op == JS_MUL) {
        *flags |= F_GENERATOR;
        next(j);
    }
    return kind;
}

enum { LIST = 1, NO_IN = 2, ALONE = 4, PARAMETERS = 8, BEFORE_ARROW = 16 };

/* A value, which leaves one node on top of its parts. LIST takes commas too, NO_IN leaves `in` to a
 * for, and ALONE takes just one function, class or pattern. PARAMETERS and BEFORE_ARROW take what
 * stands before the body of a function, and leave N_PAREN or what the arrow had before it.
 *
 * It goes round between three places: `start` of a value, `suffix` behind one, and `complete` when
 * nothing more sticks to it, where the last open node says what the value was for. */
static void value(js_t *j, int how)
{
    static const js_set_t in_template = JS_SET('`', '$', '\\');
    js_node_t *const bottom = j->open, *e;
    const char *p;
    uint32_t at;
    unsigned inside = 0; /* Brackets around this, in which `in` is a sign again. */
    int flags, kind, chain;
    bool async = false, last;
    push(j, N_EMPTY, how, 0, 0);
    if (how & PARAMETERS) {
        flags = j->flags & (F_ASYNC | F_GENERATOR);
        goto parameters;
    }
#define OPEN(kind, op, kids, at) push(j, kind, op, kids, at)
#define ROOT                     (&j->out[-1])
#define SIGN(node)               ((unsigned)(node)->kind - N_UNARY <= N_NEW - N_UNARY)
#define WRONG(why)                                                                                 \
    do {                                                                                           \
        failed(j, why);                                                                            \
        goto out;                                                                                  \
    } while (0)
start:
    at = here(j);
    chain = 0;
    async = false;
    switch (j->t) {
    case T_YIELD:
        if (j->flags & IN_GENERATOR) {
            if (SIGN(j->open))
                WRONG("yield inside a sum");
            next(j);
            flags = !j->line && j->t == T_BINARY && j->op == JS_MUL;
            if (flags)
                next(j);
            if (flags || (!j->line && j->t != T_RPAREN && j->t != T_RBRACK && j->t != T_RBRACE &&
                          j->t != T_COMMA && j->t != T_SEMI && j->t != T_COLON && j->t != T_EOF &&
                          j->t != T_IN)) {
                OPEN(N_YIELD, flags, 0, at);
                goto start;
            }
            emit(j, N_YIELD, 0, 0, at);
            if (j->error)
                goto out;
            goto complete;
        }
        goto name;
    case T_AWAIT:
        if (j->flags & IN_ASYNC) {
            OPEN(N_AWAIT, 0, PREFIX, at);
            next(j);
            goto start;
        }
        goto name;
    case T_ASYNC:
        kind = after_async(j);
        if (kind) {
            flags = F_ASYNC;
            next(j);
            if (kind == 1)
                goto function;
            emit(j, N_NAME, 0, 0, here(j));
            next(j);
            goto arrow;
        }
        async = true;
        goto name;
    case T_AS:
    case T_FROM:
    case T_GET:
    case T_LET:
    case T_OF:
    case T_SET:
    case T_STATIC:
    case T_NAME:
    name:
        emit(j, N_NAME, 0, 0, at);
        step(j);
        goto suffix;
    case T_NUMBER:
        emit(j, N_NUMBER, 0, 0, at);
        step(j);
        goto suffix;
    case T_STRING:
        emit(j, N_STRING, 0, 0, at);
        step(j);
        goto suffix;
    case T_PRIVATE:
        emit(j, N_PRIVATE, 0, 0, at);
        next(j);
        if (j->t != T_IN)
            WRONG("no value here");
        goto suffix;
    case T_THIS:
        kind = JS_THIS;
        goto constant;
    case T_NULL:
        kind = JS_NULL;
        goto constant;
    case T_TRUE:
        kind = JS_TRUE;
        goto constant;
    case T_FALSE:
        kind = JS_FALSE;
        goto constant;
    case T_SUPER:
        kind = JS_SUPER;
    constant:
        emit(j, N_WORD, kind, 0, at);
        step(j);
        goto suffix;
    case T_TYPEOF:
        kind = JS_TYPEOF;
        goto prefix;
    case T_VOID:
        kind = JS_VOID;
        goto prefix;
    case T_DELETE:
        kind = JS_DELETE;
        goto prefix;
    case T_NOT:
        kind = JS_NOT;
        goto prefix;
    case T_TILDE:
        kind = JS_INVERT;
        goto prefix;
    case T_STEP:
        OPEN(N_UPDATE, j->op, PREFIX, at);
        next(j);
        goto start;
    case T_BINARY:
    case T_ASSIGN:
        if (j->op == JS_DIV) {
            regular(j);
            goto suffix;
        }
        if (j->t == T_ASSIGN || (j->op != JS_ADD && j->op != JS_SUB))
            WRONG("no value here");
        kind = j->op;
    prefix:
        OPEN(N_UNARY, kind, PREFIX, at);
        next(j);
        goto start;
    case T_TEMPLATE:
        goto template_value;
    case T_LPAREN:
        OPEN(N_PAREN, 0, 0, at);
        next(j);
        inside++;
        if (j->t == T_RPAREN) {
            j->open->op = ONLY_ARROW;
            goto close_paren;
        }
        goto element;
    case T_LBRACK:
        OPEN(N_ARRAY, 0, 0, at);
        next(j);
        inside++;
        goto hole;
    case T_LBRACE:
        OPEN(N_OBJECT, 0, 0, at);
        next(j);
        inside++;
        goto property;
    case T_FUNCTION:
        flags = 0;
        goto function;
    case T_CLASS:
        goto class_value;
    case T_NEW:
        next(j);
        if (j->t == T_DOT) {
            emit(j, N_WORD, JS_NEW_TARGET, 0, at);
            next(j);
            if (!spells(j, "target"))
                WRONG("new. without target");
            next(j);
            goto suffix;
        }
        OPEN(N_NEW, 0, NEWEST, at);
        goto start;
    case T_IMPORT:
        next(j);
        if (j->t == T_DOT) {
            emit(j, N_WORD, JS_IMPORT_META, 0, at);
            next(j);
            if (!j->module || !spells(j, "meta"))
                WRONG("import. without meta");
            next(j);
            goto suffix;
        }
        if (j->t != T_LPAREN)
            WRONG("import is not a value");
        OPEN(N_IMPORT, 0, 0, at);
        next(j);
        inside++;
        goto element;
    default:
        WRONG("no value here");
    }

suffix:
    switch (j->t) {
    case T_DOT:
        at = here(j);
        p = j->p;
        if (js_kinds[(uint8_t)*p] == KIND_NAME) { /* A word means nothing here. */
            const char *q = js_name(p + 1);
            if (*q != '\\' && (signed char)*q >= 0) {
                emit(j, N_NAME, 0, 0, (uint32_t)(p - j->src));
                emit(j, N_MEMBER, chain, 2, at);
                if (!j->error)
                    j->p = q;
                step(j);
                goto suffix;
            }
        }
        next(j);
    member:
        if (j->t < T_NAME && j->t != T_PRIVATE)
            WRONG("no name behind a dot");
        emit(j, j->t == T_PRIVATE ? N_PRIVATE : N_NAME, 0, 0, here(j));
        next(j);
        emit(j, N_MEMBER, chain, 2, at);
        goto suffix;
    case T_CHAIN:
        if (j->open->kind == N_NEW)
            WRONG("new does not take ?.");
        at = here(j);
        emit(j, N_CHAIN, chain, 1, at);
        chain = JS_CHAINED;
        next(j);
        if (j->t == T_TEMPLATE)
            WRONG("?. before a template");
        if (j->t != T_LPAREN && j->t != T_LBRACK)
            goto member;
        goto suffix;
    case T_LBRACK:
        OPEN(N_INDEX, chain, 0, here(j));
        next(j);
        inside++;
        goto start;
    case T_LPAREN:
        e = j->open;
        if (e->kind == N_NEW) {
            e->kind = N_CALL;
            e->op = OF_NEW;
            e->kids = 1;
        } else if (async && ROOT->kind == N_NAME && !j->line)
            OPEN(N_CALL, chain | OF_ASYNC, 1, ROOT->at);
        else
            OPEN(N_CALL, chain, 1, here(j));
        next(j);
        inside++;
        goto element;
    case T_TEMPLATE:
        if (chain)
            WRONG("?. before a template");
        OPEN(N_TAGGED, 0, 2, here(j));
        goto template_value;
    case T_STEP:
        if (j->line)
            break;
        if (j->open->kind == N_NEW || !settable(ROOT, 1))
            WRONG("this cannot be counted");
        emit(j, N_UPDATE, j->op | JS_AFTER, 1, here(j));
        next(j);
        /* Nothing sticks to this any more. */
        if (j->t == T_BINARY)
            goto sign;
        if (j->t == T_IN)
            goto in;
        if (j->t == T_INSTANCEOF)
            goto instance;
        if (j->t == T_QUESTION)
            goto question;
        break;
    case T_BINARY:
        /* Signs wait for the value on their right. A stronger one has it first. */
    sign:
        kind = j->op;
        flags = j->prec;
        goto wait;
    case T_IN:
    in:
        if (how & NO_IN && !inside)
            break;
        kind = JS_IN;
        flags = COMPARE;
        goto wait;
    case T_INSTANCEOF:
    instance:
        kind = JS_INSTANCEOF;
        flags = COMPARE;
    wait:
        if (flags == POWER && (j->open->kind == N_UNARY || j->open->kind == N_AWAIT))
            WRONG("-a ** b needs brackets");
        for (e = j->open; SIGN(e) && e->kids >= flags + (flags == POWER); e = j->open) {
            if (e->kind == N_UPDATE && !settable(ROOT, 1))
                WRONG("this cannot be counted");
            done(j, e->kind, e->op, e->kind == N_BINARY ? 2 : 1);
        }
        if (flags <= AND && (kind != JS_NULLISH ? e->kind == N_BINARY && e->op == JS_NULLISH
                                                : ROOT->kind == N_BINARY &&
                                                      (ROOT->op == JS_OR || ROOT->op == JS_AND)))
            WRONG("?? with || or && needs brackets");
        OPEN(N_BINARY, kind, flags, here(j));
        next(j);
        goto start;
    case T_ASSIGN:
        if (!settable(ROOT, j->op) || SIGN(j->open))
            WRONG("this cannot be set");
        OPEN(N_ASSIGN, j->op, 0, here(j));
        next(j);
        goto start;
    case T_ARROW:
        e = ROOT;
        at = e->at;
        flags = 0;
        if (e->kind == N_CALL && e->op & OF_ASYNC)
            flags = F_ASYNC;
        else if (e->kind != N_NAME && e->kind != N_PAREN)
            WRONG("no parameters before =>");
        if (SIGN(j->open))
            WRONG("no parameters before =>");
        if (e->kind != N_NAME && e->op & NO_NAME)
            WRONG("this cannot be a parameter");
        e->op = 0;
    arrow:
        if (j->line)
            WRONG("a line ends before =>");
        next(j);
        if (j->open->kind == N_EMPTY && how & BEFORE_ARROW)
            goto out;
        if (j->t == T_LBRACE) {
            body(j);
            emit(j, N_FUNC, flags | F_ARROW, 2, at);
            goto complete;
        }
        j->functions++;
        OPEN(N_FUNC, flags | F_ARROW | j->flags << FLAGS_AT, 0, at);
        j->flags = (uint8_t)(IN_FUNCTION | (flags & F_ASYNC));
        goto start;
    case T_EOF:
        if (j->error)
            goto out;
        break;
    default:
        break;
    }
question:
    for (e = j->open; SIGN(e); e = j->open) {
        if (e->kind == N_UPDATE && !settable(ROOT, 1))
            WRONG("this cannot be counted");
        done(j, e->kind, e->op, e->kind == N_BINARY ? 2 : 1);
    }
    if (j->t == T_QUESTION) {
        OPEN(N_COND, 1, 0, here(j));
        next(j);
        inside++;
        goto start;
    }

complete:
    e = j->open;
    switch (e->kind) {
    case N_ASSIGN:
        done(j, N_ASSIGN, e->op, 2);
        goto complete;
    case N_YIELD:
        done(j, N_YIELD, e->op, 1);
        goto complete;
    case N_COND:
        if (e->op) {
            if (j->t != T_COLON)
                WRONG("no : after ?");
            e->op = 0;
            inside--;
            next(j);
            goto start;
        }
        done(j, N_COND, 0, 3);
        goto complete;
    case N_SPREAD:
        done(j, N_SPREAD, shape(ROOT), 1);
        goto complete;
    case N_LIST:
        if (++e->kids == UINT16_MAX)
            full(j);
        if (eat(j, T_COMMA))
            goto start;
        done(j, N_LIST, 0, e->kids);
        goto complete;
    case N_PAREN:
        last = ROOT->kind == N_SPREAD;
        e->op |= (uint8_t)(shape(ROOT) | (last ? ONLY_ARROW : 0));
        if (++e->kids == UINT16_MAX)
            full(j);
        if (j->t == T_COMMA && !last) {
            next(j);
            if (j->t != T_RPAREN)
                goto element;
            e->op |= ONLY_ARROW;
        }
    close_paren:
        if (j->t != T_RPAREN)
            WRONG("no ) here");
        next(j);
        inside--;
        e = j->open;
        flags = e->op;
        if (j->t != T_ARROW && flags & ONLY_ARROW)
            WRONG("nothing between ( and )");
        if (j->t != T_ARROW && flags & HOLDS)
            WRONG("{a = 1} is not a value");
        flags &= HOLDS | NO_NAME;
        if (e->kids != 1 || !settable(ROOT, 1))
            flags |= NO_PLACE;
        done(j, N_PAREN, flags, e->kids);
        chain = 0;
        goto suffix;
    case N_ARRAY:
        e->op |= (uint8_t)shape(ROOT);
        if (++e->kids == UINT16_MAX)
            full(j);
        if (j->t == T_COMMA)
            next(j);
        else if (j->t != T_RBRACK)
            WRONG("no ] after a list");
    hole:
        e = j->open;
        for (; j->t == T_COMMA; next(j)) {
            emit(j, N_HOLE, 0, 0, here(j));
            if (++e->kids == UINT16_MAX)
                full(j);
        }
        if (j->t != T_RBRACK)
            goto element;
        next(j);
        inside--;
        flags = e->op;
        done(j, N_ARRAY, flags, e->kids);
        goto pattern;
    case N_CALL:
        if (e->op & OF_ASYNC)
            e->op |= (uint8_t)shape(ROOT);
        /* fall through */
    case N_IMPORT:
        if (++e->kids == UINT16_MAX)
            full(j);
        if (eat(j, T_COMMA))
            goto element;
        if (j->t != T_RPAREN)
            WRONG("no ) after what a function gets");
    close_call:
        next(j);
        inside--;
        e = j->open;
        chain = e->op & JS_CHAINED;
        kind = e->kind;
        flags = chain;
        if (e->op & OF_NEW)
            kind = N_NEW;
        else if (e->op & OF_ASYNC && j->t == T_ARROW && !j->line)
            flags = e->op;
        else if (e->op & OF_ASYNC && e->op & HOLDS)
            WRONG("{a = 1} is not a value");
        done(j, kind, flags, e->kids);
        goto suffix;
    case N_INDEX:
        if (j->t == T_COMMA)
            goto list;
        if (j->t != T_RBRACK)
            WRONG("no ] here");
        next(j);
        inside--;
        chain = e->op;
        done(j, N_INDEX, chain, 2);
        goto suffix;
    case N_TEMPLATE:
        if (j->t == T_COMMA)
            goto list;
        if (j->t != T_RBRACE)
            WRONG("no } in a template");
        e->kids++;
        goto text;
    case N_COMPUTED:
        if (j->t != T_RBRACK)
            WRONG("no ] after a name");
        next(j);
        inside--;
        done(j, N_COMPUTED, 0, 1);
        last = false;
        goto named;
    case N_PROP:
        flags = e->op == ':' ? (int)shape(ROOT) : 0;
        done(j, N_PROP, e->op, 2);
        j->open->op |= (uint8_t)flags;
        goto next_property;
    case N_FIELD:
        j->flags = (uint8_t)e->kids;
        emit(j, N_FUNC, F_VALUE, 1, e->at);
        done(j, N_FIELD, e->op, 2);
        semicolon(j);
        goto next_property;
    case N_OBJECT: /* ...a */
        e->op |= (uint8_t)shape(ROOT);
        goto next_property;
    case N_CLASS: /* what it extends */
        if (ROOT->kind >= N_UNARY && ROOT->kind <= N_YIELD && ROOT->kind != N_NEW)
            WRONG("this cannot be extended");
        goto members;
    case N_FUNC:
        if (e->op & F_ARROW) {
            j->flags = e->op >> FLAGS_AT;
            done(j, N_FUNC, e->op & (F_ASYNC | F_ARROW), 2);
            goto complete;
        }
        last = ROOT->kind == N_SPREAD;
        if (shape(ROOT) & NO_NAME)
            WRONG("this cannot be a parameter");
        if (++e->kids == UINT16_MAX)
            full(j);
        if (j->t == T_COMMA && !last)
            next(j);
        else if (j->t != T_RPAREN)
            WRONG("no ) after the parameters");
        goto parameter;
    default: /* N_EMPTY, at the bottom */
        if (j->t == T_COMMA && how & LIST)
            goto list;
        goto out;
    }

list: /* At the first comma of several. */
    OPEN(N_LIST, 0, 1, here(j));
    next(j);
    goto start;

element: /* Of a list in brackets that can end here. */
    if (j->t == T_RPAREN && (j->open->kind == N_CALL || j->open->kind == N_IMPORT))
        goto close_call;
    if (j->t == T_DOTS) {
        OPEN(N_SPREAD, 0, 1, here(j));
        next(j);
    }
    goto start;

template_value:
    OPEN(N_TEMPLATE, 0, 0, here(j));
    inside++;
text:
    p = j->tok + 1;
    emit(j, N_TEXT, 0, 0, (uint32_t)(p - j->src));
    for (;; p += *p == '\\' ? 2 : 1) {
        p = js_find(p, j->end, &in_template);
        if (p >= j->end)
            WRONG("a template without an end");
        if (*p == '`' || (*p == '$' && p[1] == '{'))
            break;
    }
    e = j->open;
    if (++e->kids >= UINT16_MAX - 1)
        full(j);
    if (*p == '$') {
        j->p = p + 2;
        next(j);
        goto start;
    }
    j->p = p + 1;
    next(j);
    inside--;
    done(j, N_TEMPLATE, 0, e->kids);
    chain = 0;
    if (j->open->kind == N_TAGGED)
        done(j, N_TAGGED, 0, 2);
    goto suffix;

function: /* At the word, with F_ASYNC in flags when that came before. */
    next(j);
    if (j->t == T_BINARY && j->op == JS_MUL) {
        flags |= F_GENERATOR;
        next(j);
    }
    if (name_like(j->t)) {
        emit(j, N_NAME, 0, 0, here(j));
        next(j);
        OPEN(N_DECL, JS_FUNCTION, 2, at);
    }
parameters:
    OPEN(N_FUNC, flags | j->flags << FLAGS_AT, 0, here(j));
    /* await and yield among the parameters are those of the function. */
    j->flags = (uint8_t)(IN_FUNCTION | (flags & (F_ASYNC | F_GENERATOR)));
    if (j->t != T_LPAREN)
        WRONG("no ( for a function");
    next(j);
    inside++;
parameter:
    if (j->t != T_RPAREN)
        goto element;
    next(j);
    inside--;
    e = j->open;
    if (how & PARAMETERS && e + 2 == bottom) {
        done(j, N_PAREN, 0, e->kids);
        goto out;
    }
    body(j);
    e = j->open;
    flags = e->op & ~(~0u << FLAGS_AT);
    j->flags = e->op >> FLAGS_AT;
    done(j, N_FUNC, flags, e->kids + 1u);
    if (flags & F_METHOD) {
        done(j, N_PROP, j->open->op, 2);
        j->open->op |= j->open->kind == N_OBJECT ? NO_NAME | NO_PLACE : 0;
        goto next_property;
    }
    if (j->open->kind == N_DECL)
        done(j, N_DECL, JS_FUNCTION, 2);
    if (j->open->kind == N_EMPTY && j->open->op & ALONE)
        goto out;
    chain = 0;
    goto suffix;

class_value:
    OPEN(N_CLASS, 0, 1, at);
    next(j);
    if (name_like(j->t)) {
        emit(j, N_NAME, 0, 0, here(j));
        next(j);
    } else
        emit(j, N_EMPTY, 0, 0, at);
    if (j->t == T_EXTENDS) {
        j->open->op = 1;
        j->open->kids = 2;
        next(j);
        goto start;
    }
members:
    if (j->t != T_LBRACE)
        WRONG("no { for a class");
    next(j);
    inside++;
    goto property;

next_property: /* Behind one. */
    e = j->open;
    if (++e->kids == UINT16_MAX)
        full(j);
    if (e->kind == N_OBJECT && j->t != T_RBRACE) {
        if (j->t != T_COMMA)
            WRONG("no } after an object");
        next(j);
    }
property: /* Of an object, or of a class. */
    e = j->open;
    at = here(j);
    if (e->kind == N_CLASS)
        while (j->t == T_SEMI)
            next(j);
    else if (j->t == T_DOTS) {
        OPEN(N_SPREAD, 0, 1, at);
        next(j);
        goto start;
    }
    if (j->t == T_RBRACE) {
        next(j);
        inside--;
        kind = e->kind;
        flags = e->op;
        done(j, kind, flags, e->kids);
        if (kind == N_OBJECT)
            goto pattern;
        if (j->open->kind == N_EMPTY && j->open->op & ALONE)
            goto out;
        chain = 0;
        goto suffix;
    }
    at = here(j);
    flags = F_METHOD;
    kind = 0;
    if (j->t != T_NAME && j->t != T_STRING) {
        kind = modifiers(j, e->kind == N_CLASS, &flags);
        if (kind == JS_STATIC && j->t == T_LBRACE) {
            body(j);
            emit(j, N_FIELD, JS_BLOCK, 1, at);
            goto next_property;
        }
    }
    OPEN(N_PROP, kind, flags, at);
    last = name_like(j->t); /* A name that can stand alone. */
    if (j->t == T_LBRACK) {
        OPEN(N_COMPUTED, 0, 0, here(j));
        next(j);
        inside++;
        goto start;
    }
    if (j->t < T_NAME && j->t != T_STRING && j->t != T_NUMBER && j->t != T_PRIVATE)
        WRONG("no name of a property");
    kind = j->t >= T_NAME     ? N_NAME
           : j->t == T_STRING ? N_STRING
           : j->t == T_NUMBER ? N_NUMBER
                              : N_PRIVATE;
    emit(j, kind, 0, 0, here(j));
    next(j);
named: /* Behind the name. The open node has the kind and flags. */
    e = j->open;
    flags = e->kids;
    at = e->at;
    if (j->t == T_LPAREN)
        goto parameters;
    if (flags != F_METHOD || e->op & ~JS_STATIC)
        WRONG("no ( for a function");
    if (e[1].kind == N_CLASS) {
        if (j->t == T_ASSIGN && !j->op) {
            e->kind = N_FIELD;
            e->kids = j->flags;
            j->flags = IN_FUNCTION;
            next(j);
            e->at = here(j);
            goto start;
        }
        done(j, N_FIELD, e->op, 1);
        semicolon(j);
        goto next_property;
    }
    if (j->t == T_COLON) {
        e->op = ':';
        next(j);
        goto start;
    }
    if (!last)
        WRONG("no : in an object");
    if (j->t == T_ASSIGN && !j->op) {
        e->op = '=';
        e[1].op |= HOLDS;
        next(j);
        goto start;
    }
    done(j, N_PROP, JS_SHORT, 1);
    goto next_property;

pattern: /* Behind an object or list, with its op in flags. */
    e = j->open;
    if (e->kind == N_EMPTY && e->op & ALONE)
        goto out;
    chain = 0;
    /* {a = 1} needs a = now, or has to be a part of something that can still be a pattern. */
    if (flags & HOLDS && !(j->t == T_ASSIGN && !j->op)) {
        if (j->t == T_IN || j->t == T_OF) {
            if (e->kind == N_EMPTY && how & NO_IN)
                goto suffix;
        } else if (j->t == T_COMMA || j->t == T_RPAREN || j->t == T_RBRACK || j->t == T_RBRACE) {
            if (e->kind == N_SPREAD)
                e++;
            if (e->kind == N_ARRAY || e->kind == N_PAREN || e->kind == N_OBJECT ||
                (e->kind == N_PROP && e->op == ':') || (e->kind == N_FUNC && !(e->op & F_ARROW)) ||
                (e->kind == N_CALL && e->op & OF_ASYNC))
                goto suffix;
        }
        WRONG("{a = 1} is not a value");
    }
    goto suffix;

out:
    j->open = bottom;
#undef OPEN
#undef ROOT
#undef SIGN
#undef WRONG
}

/* --- Statements --- */

static void condition(js_t *j)
{
    want(j, T_LPAREN, "no ( here");
    value(j, LIST);
    want(j, T_RPAREN, "no ) here");
}

/* A name or pattern to declare. */
static void binding(js_t *j)
{
    if (name_like(j->t)) {
        emit(j, N_NAME, 0, 0, here(j));
        next(j);
        return;
    }
    if (j->t != T_LBRACE && j->t != T_LBRACK) {
        failed(j, "no name to declare");
        return;
    }
    value(j, ALONE);
    if (!j->error && shape(&j->out[-1]) & NO_NAME)
        failed(j, "this cannot be declared");
}

/* var, let or const up to where ; would be. `loop` is for the head of a for. */
static void declaration(js_t *j, bool loop)
{
    uint32_t at = here(j), n = 0;
    int op = *j->tok;
    next(j);
    do {
        uint32_t from = here(j);
        bool name = name_like(j->t);
        binding(j);
        bool set = j->t == T_ASSIGN && !j->op;
        if (set) {
            next(j);
            value(j, loop ? NO_IN : 0);
        } else if (!loop && (op == 'c' || !name))
            failed(j, "no value to declare");
        emit(j, N_DECL, op, set ? 2 : 1, from);
        n++;
    } while (eat(j, T_COMMA));
    emit(j, N_VAR, op, n, at);
}

/* Whether `let` begins a declaration. It can be a name too. */
static bool lets(js_t *j)
{
    bool line;
    if (j->t != T_LET)
        return false;
    int t = ahead(j, 1, &line);
    return name_like(t) || t == T_LBRACE || t == T_LBRACK;
}

static void statement(js_t *j);

static uint32_t statements(js_t *j)
{
    uint32_t n = 0;
    for (; j->t != T_RBRACE && j->t != T_EOF; n++)
        statement(j);
    return n;
}

/* What is the whole body of an if, a loop or a label declares nothing, or nobody could use it. Only
 * an old function can stand there, and not in a loop. */
static void single(js_t *j, bool loop)
{
    bool line;
    if (j->t == T_CONST || j->t == T_CLASS || lets(j) || (loop && j->t == T_FUNCTION) ||
        (j->t == T_ASYNC && ahead(j, 1, &line) == T_FUNCTION && !line))
        failed(j, "a declaration needs { around it here");
}

/* As a statement of its own, so that between two of them only statement() takes stack. */
static void block(js_t *j)
{
    if (j->t != T_LBRACE)
        failed(j, "no { here");
    statement(j);
}

/* What stands between the brackets of a for. The kind it turns out to be, and the op of it. */
static int head(js_t *j, int *op)
{
    uint32_t at = here(j);
    next(j);
    *op = eat(j, T_AWAIT);
    want(j, T_LPAREN, "no ( after for");
    if (j->t == T_VAR || j->t == T_CONST || lets(j))
        declaration(j, true);
    else if (j->t == T_SEMI)
        emit(j, N_EMPTY, 0, 0, at);
    else
        value(j, LIST | NO_IN);
    if (j->t == T_IN || j->t == T_OF) {
        int kind = j->t == T_OF ? N_FOR_OF : N_FOR_IN;
        const js_node_t *root = &j->out[-1];
        if (root->kind != N_VAR && !settable(root, 0))
            failed(j, "this cannot be set");
        next(j);
        value(j, kind == N_FOR_OF ? 0 : LIST);
        want(j, T_RPAREN, "no ) after for");
        return kind;
    }
    want(j, T_SEMI, "no ; in for");
    for (int i = 0; i < 2; i++) {
        int close = i ? T_RPAREN : T_SEMI;
        if (j->t == close)
            emit(j, N_EMPTY, 0, 0, at);
        else
            value(j, LIST);
        want(j, close, "for needs two ; and a )");
    }
    return N_FOR;
}

static void switching(js_t *j)
{
    uint32_t at = here(j), cases = 0;
    next(j);
    condition(j);
    want(j, T_LBRACE, "no { after switch");
    for (; j->t == T_CASE || j->t == T_DEFAULT; cases++) {
        uint32_t from = here(j), n = 0;
        bool other = j->t == T_DEFAULT;
        next(j);
        if (!other)
            value(j, LIST);
        want(j, T_COLON, "no : after a case");
        for (; j->t != T_CASE && j->t != T_DEFAULT && j->t != T_RBRACE && j->t != T_EOF; n++)
            statement(j);
        emit(j, N_CASE, other, n + !other, from);
    }
    want(j, T_RBRACE, "no } after switch");
    emit(j, N_SWITCH, 0, cases + 1, at);
}

static void trying(js_t *j)
{
    uint32_t at = here(j), n = 1;
    int op = 0;
    next(j);
    block(j);
    if (eat(j, T_CATCH)) {
        op = 1;
        if (eat(j, T_LPAREN)) {
            binding(j);
            want(j, T_RPAREN, "no ) after catch");
            op |= 2;
            n++;
        }
        block(j);
        n++;
    }
    if (eat(j, T_FINALLY)) {
        block(j);
        op |= 4;
        n++;
    }
    if (!op)
        failed(j, "try without catch or finally");
    emit(j, N_TRY, op, n, at);
}

/* The names of import and export between { and }, which only have to close. */
static void names(js_t *j)
{
    while (j->t != T_RBRACE && j->t != T_EOF)
        next(j);
    want(j, T_RBRACE, "no } after the names");
}

/* import and export. What they name is left to who loads modules. */
static void exchange(js_t *j)
{
    uint32_t at = here(j);
    bool out = j->t == T_EXPORT, line;
    if (!j->module || j->depth > 1 || j->flags & IN_FUNCTION) {
        failed(j, "import and export are for the top of a module");
        return;
    }
    next(j);
    if (out && eat(j, T_DEFAULT)) {
        bool whole = j->t == T_FUNCTION || j->t == T_CLASS ||
                     (j->t == T_ASYNC && ahead(j, 1, &line) == T_FUNCTION && !line);
        value(j, whole ? ALONE : 0);
        if (!whole)
            semicolon(j);
        emit(j, N_EXPORT, 2, 1, at);
        return;
    }
    if (out && j->t != T_LBRACE && !(j->t == T_BINARY && j->op == JS_MUL)) {
        statement(j);
        emit(j, N_EXPORT, 1, 1, at);
        return;
    }
    bool from = !out;
    if (j->t != T_STRING) {
        for (bool more = true; more; more = eat(j, T_COMMA))
            if (eat(j, T_LBRACE))
                names(j);
            else {
                if (j->t == T_BINARY && j->op == JS_MUL) {
                    from = true;
                    next(j);
                    if (eat(j, T_AS))
                        next(j);
                } else if (!out && name_like(j->t))
                    next(j);
                else
                    failed(j, "no names to import");
            }
        if (from || j->t == T_FROM)
            want(j, T_FROM, "no from");
        else {
            semicolon(j);
            emit(j, N_EXPORT, 0, 0, at);
            return;
        }
    }
    want(j, T_STRING, "no name of a module");
    if (eat(j, T_WITH)) {
        want(j, T_LBRACE, "no { after with");
        names(j);
    }
    semicolon(j);
    emit(j, out ? N_EXPORT : N_IMPORT, !out, 0, at);
}

static void statement(js_t *j)
{
    js_node_t *const open = j->open;
    uint32_t at = here(j), n = 0, before;
    int t = j->t, op;
    bool line;
    if (++j->depth > DEEPEST) {
        failed(j, "too deep");
        return;
    }
    if (j->depth > j->deepest)
        j->deepest = j->depth;
    switch (t) {
    case T_LBRACE:
        next(j);
        n = statements(j);
        want(j, T_RBRACE, "no } here");
        emit(j, N_BLOCK, 0, n, at);
        break;
    case T_SEMI:
        next(j);
        emit(j, N_EMPTY, 0, 0, at);
        break;
    case T_VAR:
    case T_CONST:
    declare:
        declaration(j, false);
        semicolon(j);
        break;
    case T_FUNCTION:
    function:
        value(j, ALONE);
        if (!j->error && j->out[-1].kind != N_DECL)
            failed(j, "a function without a name");
        break;
    case T_CLASS:
        if (!name_like(ahead(j, 1, &line)))
            failed(j, "a class without a name");
        value(j, ALONE);
        break;
    case T_IF:
        /* A long row of else if is no deeper than one. */
        for (bool again = true; again;) {
            push(j, N_IF, 0, 2, here(j));
            next(j);
            condition(j);
            single(j, false);
            statement(j);
            again = false;
            if (j->t == T_ELSE && !j->error) {
                j->open->kids = 3;
                next(j);
                again = j->t == T_IF;
                if (!again) {
                    single(j, false);
                    statement(j);
                }
            }
        }
        while (j->open != open) {
            js_node_t *e = j->open++;
            emit(j, N_IF, 0, e->kids, e->at);
        }
        break;
    case T_FOR:
        t = head(j, &op);
        single(j, true);
        statement(j);
        emit(j, t, op, t == N_FOR ? 4 : 3, at);
        break;
    case T_WHILE:
    case T_WITH:
        next(j);
        condition(j);
        single(j, true);
        statement(j);
        emit(j, t == T_WHILE ? N_WHILE : N_WITH, 0, 2, at);
        break;
    case T_DO:
        next(j);
        single(j, true);
        statement(j);
        want(j, T_WHILE, "do without while");
        condition(j);
        eat(j, T_SEMI);
        emit(j, N_DO, 0, 2, at);
        break;
    case T_RETURN:
        if (!(j->flags & IN_FUNCTION)) {
            failed(j, "return outside a function");
            return;
        }
        next(j);
        if (j->t != T_SEMI && j->t != T_RBRACE && j->t != T_EOF && !j->line) {
            value(j, LIST);
            n = 1;
        }
        semicolon(j);
        emit(j, N_RETURN, 0, n, at);
        break;
    case T_THROW:
        next(j);
        if (j->line)
            failed(j, "throw without a value");
        value(j, LIST);
        semicolon(j);
        emit(j, N_THROW, 0, 1, at);
        break;
    case T_BREAK:
    case T_CONTINUE:
        next(j);
        if (name_like(j->t) && !j->line) {
            emit(j, N_NAME, 0, 0, here(j));
            next(j);
            n = 1;
        }
        semicolon(j);
        emit(j, t == T_BREAK ? N_BREAK : N_CONTINUE, 0, n, at);
        break;
    case T_TRY:
        trying(j);
        break;
    case T_SWITCH:
        switching(j);
        break;
    case T_DEBUGGER:
        next(j);
        semicolon(j);
        emit(j, N_EMPTY, 0, 0, at);
        break;
    case T_EXPORT:
        exchange(j);
        break;
    case T_IMPORT:
        t = ahead(j, 1, &line);
        if (t != T_LPAREN && t != T_DOT) {
            exchange(j);
            break;
        }
        goto other;
    case T_ASYNC:
        if (after_async(j) == 1)
            goto function;
        goto other;
    case T_LET:
        if (lets(j))
            goto declare;
        /* fall through */
    default:
    other:
        before = (uint32_t)(j->out - j->node);
        value(j, LIST);
        if (j->t == T_COLON && j->out == j->node + before + 1 && j->out[-1].kind == N_NAME) {
            next(j);
            single(j, false);
            statement(j);
            emit(j, N_LABEL, 0, 2, at);
            break;
        }
        semicolon(j);
        emit(j, N_EXPR, 0, 1, at);
    }
    j->depth--;
}

static void begin(js_t *j, const char *src, size_t size, js_node_t *nodes, uint32_t room,
                  bool module)
{
    *j = (js_t){.src = src,
                .end = src + size,
                .stop = src + size,
                .p = src,
                .node = nodes,
                .out = nodes,
                .open = nodes + room,
                .module = module};
}

static bool finished(js_t *j, uint32_t n, uint32_t at)
{
    emit(j, N_SCRIPT, j->module, n, at);
    j->count = (uint32_t)(j->out - j->node);
    return !j->error;
}

bool js_parse(js_t *j, const char *src, size_t size, js_node_t *nodes, uint32_t room, bool module)
{
    begin(j, src, size, nodes, room, module);
    j->flags = module ? IN_ASYNC : 0;
    if (size > JS_SIZE_MAX) {
        j->tok = src;
        full(j);
        return false;
    }
    next(j);
    uint32_t n = statements(j);
    if (j->t != T_EOF)
        failed(j, "a } without its {");
    return finished(j, n, 0);
}

bool js_body(js_t *j, const char *src, size_t size, const js_node_t *body, int flags,
             js_node_t *nodes, uint32_t room, bool module)
{
    begin(j, src, size, nodes, room, module);
    j->flags = (uint8_t)(IN_FUNCTION | (flags & (F_ASYNC | F_GENERATOR)));
    j->p = j->tok = src + body->at;
    j->stop = j->p + js_body_size(body);
    next(j);
    want(j, T_LBRACE, "no { for a function");
    uint32_t n = statements(j);
    /* js_skip reads less of the grammar than this does, so it could have been wrong. */
    if (j->t != T_RBRACE || here(j) + 1 != body->at + js_body_size(body))
        failed(j, "the function ends somewhere else");
    return finished(j, n, body->at);
}

bool js_function(js_t *j, const char *src, size_t size, uint32_t at, uint32_t behind, int flags,
                 js_node_t *nodes, uint32_t room, bool module)
{
    begin(j, src, size, nodes, room, module);
    j->flags = (uint8_t)(IN_FUNCTION | (flags & (F_ASYNC | F_GENERATOR)));
    j->p = j->tok = src + at;
    next(j);
    if (flags & F_ARROW)
        value(j, BEFORE_ARROW);
    else if (j->t == T_LPAREN && !(flags & F_VALUE))
        value(j, PARAMETERS);
    else
        emit(j, N_PAREN, 0, 0, at);
    uint32_t n = 1, from = here(j);
    if (j->t != T_LBRACE || flags & F_VALUE) {
        value(j, 0);
        emit(j, N_RETURN, 0, 1, from);
        return finished(j, 2, at);
    }
    next(j);
    n += statements(j);
    /* js_skip reads less of the grammar than this does, so it could have been wrong. */
    if (j->t != T_RBRACE || here(j) + 1 != behind)
        failed(j, "the function ends somewhere else");
    return finished(j, n, at);
}
