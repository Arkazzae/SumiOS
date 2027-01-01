/* Looking at 16 bytes of a script at once, and skipping what nobody has asked for yet. */
#include "js_scan.h"
#include <string.h>

#ifdef __XTENSA__ /* see "Size" in js_engine.md */
#pragma GCC optimize("Os")
#endif

/* clang-format off */
#define A KIND_NAME
#define D KIND_DIGIT
#define H KIND_HIGH
#define H8 H, H, H, H, H, H, H, H
const uint8_t js_kinds[256] = {
    [0] = KIND_ZERO, ['\t'] = KIND_SPACE, ['\n'] = KIND_LINE, ['\v'] = KIND_SPACE,
    ['\f'] = KIND_SPACE, ['\r'] = KIND_LINE, [' '] = KIND_SPACE, ['!'] = KIND_NOT,
    ['"'] = KIND_QUOTE, ['#'] = KIND_HASH, ['$'] = A, ['%'] = KIND_PERCENT, ['&'] = KIND_AND,
    ['\''] = KIND_QUOTE, ['('] = KIND_LPAREN, [')'] = KIND_RPAREN, ['*'] = KIND_STAR,
    ['+'] = KIND_PLUS, [','] = KIND_COMMA, ['-'] = KIND_MINUS, ['.'] = KIND_DOT,
    ['/'] = KIND_SLASH, ['0'] = D, D, D, D, D, D, D, D, D, D,
    [':'] = KIND_COLON, [';'] = KIND_SEMI, ['<'] = KIND_LESS, ['='] = KIND_EQUAL,
    ['>'] = KIND_MORE, ['?'] = KIND_QUESTION,
    ['A'] = A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A,
    ['['] = KIND_LBRACK, ['\\'] = KIND_BACKSLASH, [']'] = KIND_RBRACK, ['^'] = KIND_XOR, ['_'] = A,
    ['`'] = KIND_TEMPLATE,
    ['a'] = A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A, A,
    ['{'] = KIND_LBRACE, ['|'] = KIND_OR, ['}'] = KIND_RBRACE, ['~'] = KIND_TILDE,
    [128] = H8, H8, H8, H8, H8, H8, H8, H8, H8, H8, H8, H8, H8, H8, H8, H8};
#undef A
#undef D
#undef H
#undef H8
/* clang-format on */

void js_index_plain(const char *from, uint16_t *masks, unsigned blocks)
{
    for (; blocks--; from += 16) {
        unsigned m = 0;
        for (int i = 0; i < 16; i++) {
            signed char c = (signed char)from[i];
            if (c == '"' || c == '/' || c == '\\' || c == '`' || c > 'z' || (c > '&' && c < '*'))
                m |= 1u << i;
        }
        *masks++ = (uint16_t)m;
    }
}

const char *js_find_plain(const char *p, const char *end, const js_set_t *set)
{
    for (; p < end; p++)
        if (*p == *set->a || *p == *set->b || *p == *set->c)
            return p;
    return end;
}

/* The next mark of this window, or NULL. */
static const char *mark_here(js_walk_t *w)
{
    while (!w->left) {
        if (w->mask == w->last)
            return NULL;
        w->at += 16;
        w->left = *++w->mask;
    }
    unsigned low = w->left & -w->left;
    w->left ^= low;
    return w->at - __builtin_clz(low);
}

/* Passes the rest of a string whose first quote is at p. False, with the walk still behind that
 * quote, when it does not end in this window or has a \ at the end of a block. */
static bool string(js_walk_t *w, const char *p)
{
    js_walk_t was = *w;
    for (const char *q; (q = mark_here(w));) {
        if (*q == *p)
            return true;
        if (*q == '\\') {
            unsigned at = (uintptr_t)q & 15;
            if (at == 15)
                break;
            w->left &= ~(2u << at);
        }
    }
    *w = was;
    return false;
}

const char *js_brackets_plain(js_walk_t *w)
{
    for (const char *p; (p = mark_here(w));)
        switch (*p) {
        case '(':
        case '{':
            if ((unsigned char)(p[-1] - 1) < ' ' || (signed char)p[-1] < 0 || p[-1] == '/' ||
                w->open == w->limit)
                return p;
            w->open--;
            if (*p == '{' && p[-1] == ')') {
                w->open->kind = '}';
                w->open->op = 1;
            } else
                *w->open = (js_node_t){.kind = *p == '(' ? ')' : '}', .at = (uint32_t)(p - w->src)};
            break;
        case ')':
        case '}':
            if (w->open->kind != *p)
                return p;
            if (++w->open == w->base)
                return p + 1;
            break;
        case '"':
        case '\'':
            if (!string(w, p))
                return p;
            break;
        case '/':
        case '`':
            return p;
        default: /* | ~ DEL came with the braces, and \\ matters only in strings. */
            break;
        }
    return NULL;
}

#ifdef __XTENSA__
/* A comparison leaves 0 or -1 in each byte. Its products with these weights add up to the mask. */
#define NONE    0, 0, 0, 0, 0, 0, 0, 0
#define WEIGHTS -1, -2, -4, -8, -16, -32, -64, -128
__attribute__((used, aligned(16))) static const signed char js_weights[] = {WEIGHTS, NONE, NONE,
                                                                            WEIGHTS};
/* What js_index compares with, in the order its loop needs it. */
__attribute__((used, aligned(16))) static const signed char js_marks[][16] = {
    JS_X16('"'), JS_X16('/'), JS_X16('`'),     JS_X16('z'),    JS_X16('\\'),
    JS_X16('&'), JS_X16('*'), {WEIGHTS, NONE}, {NONE, WEIGHTS}};

__asm__("    .text\n"
        "    .align 4\n"
        "    .literal_position\n"
        "    .global js_index\n"
        "    .type js_index, @function\n"
        "js_index:\n"
        "    entry a1, 32\n"
        "    movi a5, js_marks\n"
        "    ee.vld.128.ip q4, a5, 16\n"
        "    ee.vld.128.ip q5, a5, 16\n"
        "    ee.vld.128.ip q6, a5, 16\n"
        "    ee.vld.128.ip q7, a5, 16\n"
        "    movi a8, 0\n"
        "    loopnez a4, .Lindexed\n"
        "    ee.vld.128.ip q0, a2, 16\n"
        "    ee.vld.128.ip q3, a5, 16\n" /* \ */
        "    ee.vcmp.eq.s8 q1, q0, q4\n"
        "    ee.vcmp.eq.s8 q2, q0, q5\n"
        "    ee.vcmp.eq.s8 q3, q0, q3\n"
        "    ee.orq q1, q1, q2\n"
        "    ee.vcmp.eq.s8 q2, q0, q6\n"
        "    ee.orq q1, q1, q3\n"
        "    ee.vld.128.ip q3, a5, 16\n" /* & */
        "    ee.orq q1, q1, q2\n"
        "    ee.vcmp.gt.s8 q2, q0, q7\n"
        "    ee.vcmp.gt.s8 q3, q0, q3\n"
        "    ee.orq q1, q1, q2\n"
        "    ee.vld.128.ip q2, a5, 16\n" /* * */
        "    ee.vcmp.lt.s8 q2, q0, q2\n"
        "    ee.vld.128.ip q0, a5, 16\n" /* the weights of the first half */
        "    ee.andq q2, q2, q3\n"
        "    ee.orq q1, q1, q2\n"
        "    ee.zero.accx\n"
        "    ee.vmulas.s8.accx q1, q0\n"
        "    ee.vld.128.ip q0, a5, -64\n" /* and of the second */
        "    ee.srs.accx a6, a8, 0\n"
        "    ee.zero.accx\n"
        "    ee.vmulas.s8.accx q1, q0\n"
        "    s8i a6, a3, 0\n"
        "    ee.srs.accx a7, a8, 0\n"
        "    s8i a7, a3, 1\n"
        "    addi a3, a3, 2\n"
        ".Lindexed:\n"
        "    retw\n"
        "    .size js_index, .-js_index\n"

        /* The mask of a whole block costs as much as a look at five or six bytes one by one, and
         * most strings are longer. What lies before p in the first block is shifted out. */
        "    .align 4\n"
        "    .literal_position\n"
        "    .global js_find\n"
        "    .type js_find, @function\n"
        "js_find:\n"
        "    entry a1, 32\n"
        "    bgeu a2, a3, .Lnowhere\n"
        "    ee.vld.128.ip q3, a4, 16\n"
        "    ee.vld.128.ip q4, a4, 16\n"
        "    ee.vld.128.ip q5, a4, 0\n"
        "    movi a5, js_weights\n"
        "    ee.vld.128.ip q6, a5, 16\n"
        "    ee.vld.128.ip q7, a5, 0\n"
        "    extui a7, a2, 0, 4\n"
        "    movi a8, 0\n"
        "    sub a2, a2, a7\n"
        "    ee.vld.128.ip q0, a2, 16\n"
        "    ee.vcmp.eq.s8 q1, q0, q3\n"
        "    ee.vcmp.eq.s8 q2, q0, q4\n"
        "    ee.vcmp.eq.s8 q0, q0, q5\n"
        "    ee.orq q1, q1, q2\n"
        "    ee.orq q1, q1, q0\n"
        "    ssl a7\n"
        "    movi a7, -1\n"
        "    ee.zero.accx\n"
        "    ee.vmulas.s8.accx q1, q6\n"
        "    ee.srs.accx a9, a8, 0\n"
        "    ee.zero.accx\n"
        "    ee.vmulas.s8.accx q1, q7\n"
        "    ee.srs.accx a10, a8, 0\n"
        "    slli a10, a10, 8\n"
        "    or a9, a9, a10\n"
        "    sll a7, a7\n"
        "    and a9, a9, a7\n"
        "    bnez a9, .Lhere\n"
        "    bgeu a2, a3, .Lnowhere\n"
        "    sub a6, a3, a2\n"
        "    addi a6, a6, 15\n"
        "    srli a6, a6, 4\n"
        "    loop a6, .Lnowhere\n"
        "    ee.vld.128.ip q0, a2, 16\n"
        "    ee.vcmp.eq.s8 q1, q0, q3\n"
        "    ee.vcmp.eq.s8 q2, q0, q4\n"
        "    ee.vcmp.eq.s8 q0, q0, q5\n"
        "    ee.orq q1, q1, q2\n"
        "    ee.orq q1, q1, q0\n"
        "    ee.zero.accx\n"
        "    ee.vmulas.s8.accx q1, q1\n" /* how many of the 16 */
        "    ee.srs.accx a9, a8, 0\n"
        "    bnez a9, .Lblock\n"
        ".Lnowhere:\n"
        "    mov a2, a3\n"
        "    retw\n"
        ".Lblock:\n"
        "    ee.zero.accx\n"
        "    ee.vmulas.s8.accx q1, q6\n"
        "    ee.srs.accx a9, a8, 0\n"
        "    ee.zero.accx\n"
        "    ee.vmulas.s8.accx q1, q7\n"
        "    ee.srs.accx a10, a8, 0\n"
        "    slli a10, a10, 8\n"
        "    or a9, a9, a10\n"
        ".Lhere:\n"
        "    neg a10, a9\n"
        "    and a9, a9, a10\n"
        "    nsau a9, a9\n"
        "    movi a10, 15\n" /* 31 - 16: a2 is behind the block */
        "    sub a9, a10, a9\n"
        "    add a2, a2, a9\n"
        "    minu a2, a2, a3\n"
        "    retw\n"
        "    .size js_find, .-js_find\n"

        /* a2 walk, a3 left, a4 at, a5 mask, a6 open, a7 limit, a8 the mark, a12 last, a15 src. The
         * byte at the mark counts from '(', and the one before a bracket from 1. */
        "    .align 4\n"
        "    .global js_brackets\n"
        "    .type js_brackets, @function\n"
        "js_brackets:\n"
        "    entry a1, 32\n"
        "    l32i a3, a2, 0\n"
        "    l32i a4, a2, 4\n"
        "    l32i a5, a2, 8\n"
        "    l32i a12, a2, 12\n"
        "    l32i a6, a2, 16\n"
        "    l32i a7, a2, 20\n"
        "    l32i a15, a2, 28\n"
        "    movi a13, 41\n" /* ) */
        "    movi a14, 46\n" /* / */
        ".Lon:\n"
        "    beqz a3, .Lempty\n"
        ".Lmark:\n"
        "    neg a10, a3\n"
        "    and a10, a3, a10\n"
        "    xor a3, a3, a10\n"
        "    nsau a10, a10\n"
        "    sub a8, a4, a10\n"
        "    l8ui a9, a8, 0\n"
        "    addi a9, a9, -40\n"
        "    beqz a9, .Lopen\n"
        "    beqi a9, 1, .Lclose\n"
        "    beqi a9, -1, .Lquote\n" /* ' */
        "    addi a11, a9, 6\n"
        "    beqz a11, .Lquote\n" /* \" */
        "    addi a11, a9, -83\n"
        "    beqz a11, .Lbrace\n"      /* { */
        "    beqi a11, 2, .Lunbrace\n" /* } */
        "    beqi a9, 7, .Lleave\n"    /* / */
        "    addi a11, a9, -56\n"
        "    bnez a11, .Lon\n" /* anything but ` */
        ".Lleave:\n"
        "    s32i a3, a2, 0\n"
        "    s32i a4, a2, 4\n"
        "    s32i a5, a2, 8\n"
        "    s32i a6, a2, 16\n"
        "    mov a2, a8\n"
        "    retw\n"
        ".Lopen:\n"
        "    addi a11, a8, -1\n"
        "    l8ui a10, a11, 0\n"
        "    sub a11, a8, a15\n"
        "    bbsi a10, 7, .Lleave\n" /* a letter or space that is not ASCII */
        "    addi a10, a10, -1\n"
        "    bltui a10, 32, .Lleave\n" /* a space or the end of a line */
        "    beq a10, a14, .Lleave\n"  /* maybe a comment */
        "    beq a6, a7, .Lleave\n"
        "    addi a6, a6, -8\n"
        "    s32i a13, a6, 0\n"
        "    s32i a11, a6, 4\n"
        "    bnez a3, .Lmark\n"
        ".Lempty:\n"
        "    beq a5, a12, .Lused\n"
        "    l16ui a3, a5, 2\n"
        "    addi a5, a5, 2\n"
        "    addi a4, a4, 16\n"
        "    bnez a3, .Lmark\n"
        "    j .Lempty\n"
        ".Lused:\n"
        "    movi a8, 0\n"
        "    j .Lleave\n"
        ".Lclose:\n"
        "    l32i a10, a6, 0\n"
        "    bne a10, a13, .Lleave\n"
        "    addi a6, a6, 8\n"
        "    bnez a3, .Lmark\n"
        "    j .Lempty\n"
        ".Lbrace:\n"
        "    addi a11, a8, -1\n"
        "    l8ui a10, a11, 0\n"
        "    sub a11, a8, a15\n"
        "    bbsi a10, 7, .Lleave\n" /* a letter or space that is not ASCII */
        "    addi a10, a10, -1\n"
        "    bltui a10, 32, .Lleave\n"
        "    beq a10, a14, .Lleave\n"
        "    beq a6, a7, .Lleave\n"
        "    addi a6, a6, -8\n"
        "    addi a10, a10, -40\n"
        "    beqz a10, .Lround\n"
        "    movi a10, 125\n" /* } */
        "    s32i a10, a6, 0\n"
        "    s32i a11, a6, 4\n"
        "    j .Lon\n"
        ".Lround:\n" /* The node of the ( is still here, with its `at`. */
        "    movi a10, 125 + 256\n"
        "    s32i a10, a6, 0\n"
        "    j .Lon\n"
        ".Lunbrace:\n"
        "    l8ui a10, a6, 0\n"
        "    addi a10, a10, -125\n"
        "    bnez a10, .Lleave\n"
        "    l32i a10, a2, 24\n"
        "    addi a6, a6, 8\n"
        "    bne a6, a10, .Lon\n"
        "    addi a8, a8, 1\n"
        "    j .Lleave\n"

        ".Lquote:\n" /* If this fails, the walk stays behind the quote. */
        "    s32i a3, a2, 0\n"
        "    s32i a4, a2, 4\n"
        "    s32i a5, a2, 8\n"
        "    s32i a8, a2, 32\n"
        ".Linside:\n"
        "    beqz a3, .Lblank\n"
        ".Lsign:\n"
        "    neg a10, a3\n"
        "    and a10, a3, a10\n"
        "    xor a3, a3, a10\n"
        "    nsau a11, a10\n"
        "    sub a8, a4, a11\n"
        "    l8ui a11, a8, 0\n"
        "    addi a11, a11, -40\n"
        "    beq a11, a9, .Lon\n"
        "    addi a11, a11, -52\n"
        "    bnez a11, .Linside\n"
        "    bbsi a10, 15, .Lstuck\n" /* \\, which makes the next byte mean nothing */
        "    slli a10, a10, 1\n"
        "    or a3, a3, a10\n"
        "    xor a3, a3, a10\n"
        "    j .Linside\n"
        ".Lblank:\n"
        "    beq a5, a12, .Lstuck\n"
        "    l16ui a3, a5, 2\n"
        "    addi a5, a5, 2\n"
        "    addi a4, a4, 16\n"
        "    bnez a3, .Lsign\n"
        "    j .Lblank\n"
        ".Lstuck:\n"
        "    s32i a6, a2, 16\n"
        "    l32i a2, a2, 32\n"
        "    retw\n"
        "    .size js_brackets, .-js_brackets\n");
#else
void js_index(const char *from, uint16_t *masks, unsigned blocks)
{
    js_index_plain(from, masks, blocks);
}

const char *js_find(const char *p, const char *end, const js_set_t *set)
{
    return js_find_plain(p, end, set);
}

const char *js_brackets(js_walk_t *w)
{
    return js_brackets_plain(w);
}
#endif

int js_wide_space(const char *p)
{
    const uint8_t *b = (const uint8_t *)p;
    switch (b[0]) {
    case 0xc2: /* no-break space */
        return b[1] == 0xa0 ? 2 : 0;
    case 0xe1:
        return b[1] == 0x9a && b[2] == 0x80 ? 3 : 0;
    case 0xe2: /* The first of these are the two that end a line. */
        if (b[1] == 0x80)
            return (b[2] & 0xfe) == 0xa8 || (b[2] >= 0x80 && b[2] <= 0x8a) || b[2] == 0xaf ? 3 : 0;
        return b[1] == 0x81 && b[2] == 0x9f ? 3 : 0;
    case 0xe3:
        return b[1] == 0x80 && b[2] == 0x80 ? 3 : 0;
    case 0xef: /* byte order mark */
        return b[1] == 0xbb && b[2] == 0xbf ? 3 : 0;
    default:
        return 0;
    }
}

/* --- Skipping a function --- */

static void fill(js_t *j, const char *p)
{
    j->seen = p - ((uintptr_t)p & 15);
    size_t size = (size_t)(j->end - j->seen), blocks = (size + 15) / 16;
    if (blocks > JS_WINDOW)
        blocks = JS_WINDOW;
    js_index(j->seen, j->mask, (unsigned)blocks);
    if (size < 16 * blocks) /* What lies behind the end is no mark. */
        j->mask[blocks - 1] &= (uint16_t)((1u << (size & 15)) - 1);
    j->blocks = (uint8_t)blocks;
}

/* Only the marks from p on. */
static void seek(js_t *j, js_walk_t *w, const char *p)
{
    w->left = 0;
    w->mask = w->last = j->mask;
    if (p >= j->end)
        return;
    if (!j->seen || p < j->seen || p - j->seen >= 16 * JS_WINDOW)
        fill(j, p);
    size_t at = (size_t)(p - j->seen);
    w->mask += at / 16;
    w->last += j->blocks - 1;
    w->at = j->seen + (at & ~(size_t)15) + 31;
    w->left = *w->mask & ~0u << (at & 15);
}

/* The next window. False behind the last one. */
static bool more(js_t *j, js_walk_t *w)
{
    if (w->last - j->mask != JS_WINDOW - 1 || j->end - j->seen <= 16 * JS_WINDOW)
        return false;
    seek(j, w, j->seen + 16 * JS_WINDOW);
    return true;
}

/* The next mark, NULL behind the last one. */
static const char *mark(js_t *j, js_walk_t *w)
{
    const char *p;
    while (!(p = mark_here(w)))
        if (!more(j, w))
            return NULL;
    return p;
}

typedef struct {
    const char *from, *end;
} note_t; /* The last comment, and those right before it. */

static bool space(char c)
{
    return c == ' ' || (c >= '\t' && c <= '\r');
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

/* Whether a byte before which before() stopped ends a name. */
static bool named(char c)
{
    return js_kinds[(uint8_t)c] & KIND_NAME || (signed char)c < 0;
}

/* The length of the space that is not ASCII and ends at p. */
static int wide_space(const js_t *j, const char *p)
{
    for (int n = 2; n < 4; n++)
        if ((signed char)p[-1] < 0 && p - j->src >= n && js_wide_space(p - n) == n)
            return n;
    return 0;
}

/* Behind the last byte before p that is neither space nor comment, counted from the source. */
static uint32_t before(const js_t *j, const char *p, const note_t *note)
{
    for (int n; p > j->src; p -= n) {
        n = space(p[-1]) ? 1 : wide_space(j, p);
        if (p == note->end)
            n = (int)(p - note->from);
        if (!n)
            break;
    }
    return (uint32_t)(p - j->src);
}

/* Where the word that ends at `at` begins. */
static uint32_t word_from(const js_t *j, uint32_t at)
{
    while (at && named(j->src[at - 1]) && !wide_space(j, j->src + at))
        at--;
    return at;
}

/* Whether the word that ends at `at` is one of `words`, and not the name of a property. */
static bool keyword(const js_t *j, uint32_t at, const char *words)
{
    const char *p = j->src + word_from(j, at);
    size_t n = (size_t)(j->src + at - p);
    if (!n || (p > j->src && p[-1] == '.' && !(p - j->src > 1 && p[-2] == '.')))
        return false;
    for (; *words; words += *words + 1)
        if ((size_t)*words == n && !memcmp(words + 1, p, n))
            return true;
    return false;
}

/* The words before a value, each behind its length, and those before the brackets of an if. */
static const char leads[] = "\6return\6typeof\4case\2do\4else\2in\12instanceof\3new\4void"
                            "\6delete\5throw\2of\5yield\5await";
static const char ends[] = ";{})]\"'`"; /* A value or statement ends with these. */
static const char heads[] = "\2if\5while\3for\4with";

/* Whether the function or class whose { comes behind `at`, or whose ( does, is a value and not a
 * statement. Only what stands before the word can tell. */
static bool made(const js_t *j, uint32_t at, const char *what)
{
    static const note_t none;
    for (int i = 0; i < 2 && !keyword(j, at, what); i++) /* Maybe with a name and a star. */
        at = before(j, j->src + word_from(j, at), &none),
        at = at && j->src[at - 1] == '*' ? before(j, j->src + at - 1, &none) : at;
    if (!keyword(j, at, what))
        return false;
    at = before(j, j->src + word_from(j, at), &none);
    if (keyword(j, at, "\5async"))
        at = before(j, j->src + word_from(j, at), &none);
    if (!at || strchr(ends, j->src[at - 1]))
        return false;
    return !named(j->src[at - 1]) || (keyword(j, at, leads) && !keyword(j, at, "\4else\2do"));
}

/* Whether the : that ends at `at` belongs to a ? or to a property, as far as what stands before it
 * can tell. Otherwise it is that of a label or a case. After a long row it is taken for a case too:
 * nobody divides an object. */
static bool chosen(const js_t *j, uint32_t at)
{
    static const note_t none;
    enum { FAR = 64 };
    uint32_t word = before(j, j->src + --at, &none), from = word_from(j, word);
    if (from < word) {
        uint32_t lead = before(j, j->src + from, &none);
        char c = lead ? j->src[lead - 1] : ';';
        if (c == ',' || strchr(";{})", c))
            return c == ',';
    }
    int inside = 0, others = 0; /* brackets, and : whose ? is still to come */
    for (uint32_t end = at > FAR ? at - FAR : 0; at > end; at--) {
        const char *p = j->src + at - 1;
        if (strchr(")]}", *p))
            inside++;
        else if (strchr("([{", *p) && !inside--)
            return false;
        if (inside)
            continue;
        if (*p == ';' || (*p == 'e' && keyword(j, at, "\4case")))
            return false;
        if (*p == ':')
            others++;
        else if (*p == '?' && p[1] != '.' && p[1] != '?' && (at == 1 || p[-1] != '?') && !others--)
            return true;
    }
    return false;
}

/* Whether what was between braces is a value, so that a slash behind it divides. What is around it
 * lies behind it, up to `base`. */
static bool object(const js_t *j, const js_node_t *brace, const js_node_t *base)
{
    for (int i = 0; i < 4; i++, brace++) {
        uint32_t at = brace->at;
        char c = at ? j->src[at - 1] : ';';
        if (brace->op)
            return made(j, at, "\10function");
        if (named(c)) {
            if (keyword(j, at, "\6return")) {
                const char *p = j->src + at; /* A line that ends here ends the statement. */
                while (*p != '{' && *p != '\n' && *p != '\r')
                    p++;
                return *p == '{';
            }
            return (keyword(j, at, leads) && !keyword(j, at, "\4else\2do")) ||
                   made(j, at, "\5class");
        }
        if (c != ':')
            return !strchr(ends, c) && !(c == '>' && at > 1 && j->src[at - 2] == '=');
        /* {a: {}} is a label in a block and a property in an object. */
        if (chosen(j, at) || brace[1].kind != '}')
            return true;
        if (brace + 2 == base)
            return false;
    }
    return true;
}

/* Behind the slash that ends the regular expression at p, or NULL. Where there was none up to the
 * end of a line, the next ones in that line get only NEAR bytes, or a page could make each slash
 * read the whole line again. */
static const char *regex(js_t *j, const char *p)
{
    enum { NEAR = 256 };
    bool set = false, again = p < j->unclosed;
    const char *end = again && j->end - p > NEAR ? p + NEAR : j->end;
    for (p++; p < end && *p != '\n' && *p != '\r'; p++) {
        if (*p == '\\')
            p++;
        else if (*p == '[')
            set = true;
        else if (*p == ']')
            set = false;
        else if (*p == '/' && !set)
            return p + 1;
    }
    if (!again)
        j->unclosed = p;
    return NULL;
}

static const char *no_room(js_t *j)
{
    j->full = true;
    return NULL;
}

const char *js_skip(js_t *j, const char *p)
{
    static const js_set_t lines = JS_SET('\n', '\r', '\xe2');
    const char *const end = j->end, *low, *value = NULL; /* value: behind a regular expression */
    uint32_t last;
    note_t note = {0};
    js_walk_t w = {.open = j->open, .limit = j->out, .base = j->open, .src = j->src};
    if (w.open == w.limit)
        return no_room(j);
    *--w.open = (js_node_t){.kind = '}', .at = before(j, p, &note)};
    seek(j, &w, p + 1);
    for (;;) {
        p = js_brackets(&w);
        if (!p) {
            if (!more(j, &w))
                return NULL;
            continue;
        }
        if (w.open == w.base)
            return p;
        char c = *p;
        if (c == '}' && w.open->kind == '`') {
            w.open++;
            c = '`';
        }
        switch (c) {
        case '(':
        case '{':
            if (w.open == w.limit)
                return no_room(j);
            last = before(j, p, &note);
            w.open--;
            if (c == '{' && last && j->src[last - 1] == ')') {
                w.open->kind = '}';
                w.open->op = 1;
            } else
                *w.open = (js_node_t){.kind = c == '(' ? ')' : '}', .at = last};
            break;
        case '`':
            for (low = p + 1; (p = mark(j, &w)) && *p != '`';) {
                if (*p == '\\') {
                    low = p + 2;
                    seek(j, &w, low);
                } else if (*p == '{' && p > low && p[-1] == '$') {
                    if (w.open == w.limit)
                        return no_room(j);
                    *--w.open = (js_node_t){.kind = '`'};
                    break;
                }
            }
            if (!p)
                return NULL;
            break;
        case '"':
        case '\'':
            while ((p = mark(j, &w)) && *p != c)
                if (*p == '\\')
                    seek(j, &w, p + 2);
            if (!p)
                return NULL;
            break;
        case '/':
            low = p;
            if (p[1] == '/') {
                do
                    p = js_find(p + 1, end, &lines);
                while (p < end && *p == '\xe2' && (p[1] != '\x80' || (p[2] & 0xfe) != 0xa8));
                seek(j, &w, p);
            } else if (p[1] == '*') {
                while ((p = mark(j, &w)) && !(*p == '/' && p[-1] == '*' && p > low + 2))
                    continue;
                if (!p)
                    return NULL;
                p++;
            } else {
                /* When a bracket closed right before, its node is still below the open ones. */
                last = before(j, p, &note);
                c = last ? j->src[last - 1] : ';';
                bool divides =
                    c == ')'   ? !keyword(j, w.open[-1].at, heads)
                    : c == '}' ? object(j, &w.open[-1], w.base)
                    : named(c) ? !keyword(j, last, leads)
                               : strchr("]\"'`", c) || j->src + last == value ||
                                     (c == '.' && last > 1 && digit(j->src[last - 2])) ||
                                     (last > 1 && (c == '+' || c == '-') && j->src[last - 2] == c);
                p = divides ? NULL : regex(j, p);
                if (p) {
                    value = p;
                    seek(j, &w, p);
                }
                break;
            }
            while (low > note.end && low > j->src && space(low[-1]))
                low--;
            note = (note_t){low == note.end ? note.from : low, p};
            break;
        default: /* ) or } that closes something else */
            return NULL;
        }
    }
}
