/* The loops of the parser that see every byte. Each one in assembly has a twin in C, named _plain,
 * that gives the same result: tests/device/js_ram compares them. */
#pragma once
#include "js.h"

/* What a byte is to js.c: a token of its own below KIND_SPACE, or how to go on. */
/* clang-format off */
enum {
    KIND_BAD, KIND_LBRACE, KIND_RBRACE, KIND_LPAREN, KIND_RPAREN, KIND_LBRACK, KIND_RBRACK,
    KIND_SEMI, KIND_COMMA, KIND_COLON, KIND_TILDE, KIND_TEMPLATE, KIND_SPACE, KIND_LINE, KIND_QUOTE,
    KIND_DOT, KIND_EQUAL, KIND_NOT, KIND_PLUS, KIND_MINUS, KIND_STAR, KIND_SLASH, KIND_PERCENT,
    KIND_AND, KIND_OR, KIND_XOR, KIND_LESS, KIND_MORE, KIND_QUESTION, KIND_HASH, KIND_BACKSLASH,
    KIND_HIGH, KIND_ZERO, KIND_NAME = 128, KIND_DIGIT = 192
};
/* clang-format on */
extern const uint8_t js_kinds[256];

/* Three bytes to look for, each 16 times. */
typedef struct {
    _Alignas(16) char a[16], b[16], c[16];
} js_set_t;
#define JS_X16(c)       {c, c, c, c, c, c, c, c, c, c, c, c, c, c, c, c}
#define JS_SET(a, b, c) {JS_X16(a), JS_X16(b), JS_X16(c)}

/* The first byte from `p` on that is in the set, or `end`. Whole blocks of 16 that hold a byte of
 * [p, end) are read, and nothing else. `p` may be behind `end`. */
const char *js_find(const char *p, const char *end, const js_set_t *set);
const char *js_find_plain(const char *p, const char *end, const js_set_t *set);

/* Bit n of a mask stands for byte n of 16: one of " ' ( ) / \ ` { | } ~ DEL. `from` is a multiple
 * of 16 and 16 * blocks bytes are read. */
void js_index(const char *from, uint16_t *masks, unsigned blocks);
void js_index_plain(const char *from, uint16_t *masks, unsigned blocks);

/* A walk over the marks of js_index. The assembly knows where each field is. */
typedef struct {
    unsigned left;  /* marks of this block that are still to come */
    const char *at; /* 31 bytes behind the start of the block: the chip counts zeros from there */
    const uint16_t *mask, *last;
    js_node_t *open, *limit, *base; /* Brackets that are open, from `base` down to `limit`. */
    const char *src, *quote;
} js_walk_t;

/* Go on over brackets and plain strings. Each bracket that opens leaves a node with the sign that
 * closes it as `kind`, and in `at` how much of the source stands before it. For a { right behind (
 * ) that is what stands before these, and op is 1.
 *
 * Ends at a mark that takes more thought, with the walk behind it, or with NULL when the masks are
 * used up, or behind the } that brings `open` back to `base`. */
const char *js_brackets(js_walk_t *w);
const char *js_brackets_plain(js_walk_t *w);

/* Behind the brace that closes the one at `p`. NULL when there is none, or with j->full when there
 * are not enough nodes to find it. */
const char *js_skip(js_t *j, const char *p);

/* The length of the space at `p` when it is one of those that are not ASCII, or 0. */
int js_wide_space(const char *p);

static inline const char *js_name_plain(const char *p)
{
    while (js_kinds[(uint8_t)*p] & KIND_NAME)
        p++;
    return p;
}

/* The first byte from `p` on that does not go on a name. Zero does not, so this ends at JS_PAD. */
static inline const char *js_name(const char *p)
{
#ifdef __XTENSA__
    unsigned a, b;
    const uint8_t *table = js_kinds;
    /* Two bytes a turn. Each is looked up while the next one loads, so nothing waits for a load. */
    __asm__("    l8ui %1, %0, 0\n"
            "1:  add %1, %1, %3\n"
            "    l8ui %2, %0, 1\n"
            "    l8ui %1, %1, 0\n"
            "    add %2, %2, %3\n"
            "    bbci %1, 7, 2f\n"
            "    l8ui %1, %0, 2\n"
            "    l8ui %2, %2, 0\n"
            "    addi %0, %0, 2\n"
            "    bbsi %2, 7, 1b\n"
            "    addi %0, %0, -1\n"
            "2:\n"
            : "+&a"(p), "=&a"(a), "=&a"(b)
            : "a"(table)
            : "memory");
    return p;
#else
    return js_name_plain(p);
#endif
}
