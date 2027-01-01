/* A JavaScript parser of our own, ES2022, for the scripts of a page. js.md describes it.
 *
 * It makes no tree of objects. Nodes come out in postfix order, 8 bytes each, children before
 * their parent, which is the order a stack machine runs them in. The body of a function is not
 * parsed until somebody calls it: js_skip finds its end through an index of the source that
 * vector instructions make, 16 bytes at a time. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A source starts at a multiple of 16, and JS_PAD zero bytes follow it. */
enum { JS_PAD = 32, JS_SIZE_MAX = (1 << 24) - 1 };

/* clang-format off */
/* What the kids are, from the first to the last, and `op`. A * stands for any number of them. */
typedef enum {
    N_NAME, N_PRIVATE, N_NUMBER, N_STRING, /* No kids, read the source at `at`. */
    N_REGEX, N_TEXT, /* N_TEXT: a part of a template, from `at` to ` or ${. */
    N_WORD, /* js_op_t, from JS_THIS to JS_IMPORT_META */
    N_TEMPLATE, /* N_TEXT, then a value and N_TEXT for each ${} */
    N_TAGGED, /* the function, N_TEMPLATE */
    N_ARRAY, N_OBJECT, /* values, N_HOLE and N_SPREAD, or N_PROP and N_SPREAD */
    N_HOLE, N_SPREAD,
    N_PROP, /* a name, a value. op: ':', JS_SHORT with no value, '=' for {a = 1}, 0 for a method,
             * JS_GET, JS_SET, and JS_STATIC with these three in a class */
    N_COMPUTED, /* the value between [ and ] in the place of a name */
    N_PAREN, N_LIST, /* values. N_LIST had no brackets around its commas. */
    N_UNARY, N_AWAIT, N_UPDATE, N_BINARY, N_NEW, /* These five in this order. N_UPDATE: JS_ADD or
             * JS_SUB, and JS_AFTER when the sign comes second. N_NEW: the class, arguments */
    N_ASSIGN, N_COND, N_YIELD, /* N_ASSIGN: 0 or what = does first. N_YIELD: op 1 for yield* */
    N_MEMBER, N_INDEX, N_CALL, N_CHAIN, /* op JS_CHAINED behind a ?. of the same chain, whose place
             * is at the N_CHAIN that wraps the value before it */
    N_IMPORT, /* arguments of import(). op 1: the statement, with no kids */
    N_FUNC, /* parameters*, N_BODY, op F_, and `at` where js_function begins. An arrow has one kid
             * before its body or value: a name, N_PAREN or, for async (a) => b, the N_CALL of
             * `async` that it looked like. */
    N_BODY, /* Not parsed yet. See js_body_size. */
    N_CLASS, /* a name or N_EMPTY, with op 1 what it extends, then N_PROP and N_FIELD */
    N_FIELD, /* a name and maybe an N_FUNC that holds just a value, as it is made for each object.
              * op 0 or JS_STATIC. JS_BLOCK: an N_BODY */
    N_DECL, /* a name or pattern and maybe a value. op 'v', 'l', 'c' or JS_FUNCTION */
    N_VAR, N_EXPR, N_BLOCK, N_EMPTY, N_IF, N_WHILE, N_DO, N_WITH,
    N_FOR, /* three values, where N_EMPTY stands for none, and the statement */
    N_FOR_IN, N_FOR_OF, /* N_VAR or a target, the values, the statement. op 1: for await */
    N_RETURN, N_THROW, N_BREAK, N_CONTINUE, N_LABEL, /* a name, a statement */
    N_TRY, /* the block, op & 1: catch and its block, op & 2: with a name before, op & 4: finally */
    N_SWITCH, N_CASE, /* N_CASE: a value and statements, op 1: default and no value */
    N_EXPORT, N_SCRIPT
} js_kind_t;
/* clang-format on */

enum { F_ASYNC = 1, F_GENERATOR = 2, F_ARROW = 4, F_METHOD = 8, F_VALUE = 16 };
enum { JS_CHAINED = 16, JS_AFTER = 128, JS_STATIC = 128 };
enum { JS_SHORT = ',', JS_GET = 'g', JS_SET = 's', JS_BLOCK = 'b' | JS_STATIC, JS_FUNCTION = 'f' };

/* clang-format off */
typedef enum {
    JS_NULLISH = 1, JS_OR, JS_AND, JS_BIT_OR, JS_XOR, JS_BIT_AND, JS_SAME, JS_DIFFERENT, JS_EQUAL,
    JS_UNEQUAL, JS_LESS, JS_MORE, JS_LESS_EQUAL, JS_MORE_EQUAL, JS_IN, JS_INSTANCEOF, JS_LEFT,
    JS_RIGHT, JS_RIGHT_ZERO, JS_ADD, JS_SUB, JS_MUL, JS_DIV, JS_MOD, JS_POWER, JS_NOT, JS_INVERT,
    JS_TYPEOF, JS_VOID, JS_DELETE, JS_THIS, JS_NULL, JS_TRUE, JS_FALSE, JS_SUPER, JS_NEW_TARGET,
    JS_IMPORT_META
} js_op_t;
/* clang-format on */

typedef struct {
    union {
        struct {
            uint8_t kind, op;
            uint16_t kids;
        };
        uint32_t head; /* The three of them, to write at once. */
    };
    uint32_t at; /* In the source. */
} js_node_t;

enum { JS_WINDOW = 32 }; /* Blocks of 16 bytes that one index covers. */

typedef struct {
    const char *src, *end, *p; /* p: behind the current token */
    const char *tok;
    const char *stop;             /* the end of this body, or `end` */
    js_node_t *node, *out, *open; /* Nodes grow from the start. What is open waits at the end. */
    const char *error;
    uint32_t error_at, count, functions;
    uint16_t depth, deepest;
    uint8_t t, op, prec, flags, blocks; /* blocks: in the masks below */
    bool line;                          /* a line ended before the token */
    bool module;
    bool full;        /* The error is that there were not enough nodes. */
    const char *seen; /* The first byte that the masks are about. */
    uint16_t mask[JS_WINDOW];
    const char *unclosed; /* Up to here a line has no end of a regular expression. */
} js_t;

/* The nodes of a whole script, with N_SCRIPT last. False with `error` and `error_at`. */
bool js_parse(js_t *j, const char *src, size_t size, js_node_t *nodes, uint32_t room, bool module);
/* The same for one N_BODY of that source. `flags` is the op of its N_FUNC, 0 for a static block. */
bool js_body(js_t *j, const char *src, size_t size, const js_node_t *body, int flags,
             js_node_t *nodes, uint32_t room, bool module);

/* The same for a whole function, to run it: what stands before the body, then the statements, all
 * kids of N_SCRIPT. An arrow with a value has an N_RETURN. `at` is that of N_FUNC, `behind` the end
 * of its N_BODY, if it has one. */
bool js_function(js_t *j, const char *src, size_t size, uint32_t at, uint32_t behind, int flags,
                 js_node_t *nodes, uint32_t room, bool module);

/* Bytes of the body at `at`, with both braces. */
static inline uint32_t js_body_size(const js_node_t *body)
{
    return body->kids | (uint32_t)body->op << 16;
}
