/* Makes the steps of the machine from the nodes of one function.
 *
 * It goes down the nodes from the root without calling itself: what is still to do waits as one
 * word each at the far end of the free memory, the next on top. The steps are written over the
 * nodes that are done with, which are about five times larger. */
#include "js_scan.h"
#include "js_small.h"
#include "js_vm.h"
#include <math.h>

/* clang-format off */
const uint8_t js_op_sizes[OPS] = {
#define OP(name, size, named, grows) [OP_##name] = (size) | (named) * OP_NAMED,
#include "js_steps.h"
#undef OP
};
static const int8_t grows[OPS] = {
#define OP(name, size, named, by) [OP_##name] = by,
#include "js_steps.h"
#undef OP
};

/* What can wait. With each goes a number of 24 bits, which for most is a node. */
typedef enum {
    DO_VALUE,     /* puts it on the stack */
    DO_LINK,      /* the same inside of a?.b.c, where a jump leads to the end of it all */
    DO_WITHOUT,   /* runs it and needs no value */
    DO_CALLEE,    /* puts it on the stack above its `this` */
    DO_TEST,      /* a jump to a WAIT_LAND: node, whether it jumps when true << 17, which << 18 */
    DO_STATEMENT,
    DO_STORE,     /* takes the value from the stack into a name, property or pattern */
    DO_FIRST,     /* the same for what is declared there */
    DO_SCOPE,     /* makes the variables of a block */
    DO_FUNCTION, DO_KEY,
    DO_STEP,      /* a step, and its byte << 8 */
    DO_NAMED,     /* a step with a name, which is << 8 */
    DO_SET_NAME, DO_PUT_NAME, DO_FIRST_NAME, DO_HINT,
    DO_JUMP,      /* a step that jumps to a WAIT_LAND, and how many of them to pass << 8 */
    DO_FINALLY,   /* a jump to the WAIT_FINALLY */
    DO_MARK,      /* the next WAIT_LOOP comes back here */
    DO_DEPTH,     /* the stack has so many values here */
    DO_HOLD,      /* nodes up to this one are done with, from now on */
    DO_SUSPEND, DO_RETURN, DO_CASE, DO_CASE_BODY, DO_CASE_END, DO_SWITCH_END, DO_SWITCH_STATE,
    /* From here on they also say what is around something that leaves it. */
    WAIT_LAND,    /* the jumps that end here, as a chain through the places in them */
    WAIT_LOOP, WAIT_LOOP_TRUE,
    WAIT_BREAKS, WAIT_CONTINUES, /* a chain of jumps, and the depth << 16 */
    WAIT_OUT, WAIT_LABEL, /* the same for what has a label, and its name */
    WAIT_LEAVE,   /* how many variables there were, and whether the scope is a cell << 23 */
    WAIT_ITERATOR, WAIT_KEYS, WAIT_TRY, /* the depth with their three words */
    WAIT_FINALLY  /* a chain of jumps, and the depth before << 16 */
} task_t;
/* clang-format on */

typedef struct {
    uint16_t name, next, slot;
    uint8_t level, flags;
} variable_t;
enum { IN_SCOPE = 4 }; /* next to VARIABLE_ */
enum { PLACES = 32, MOST_LOCALS = 250, NODES_MOST = 1 << 17 };

typedef struct {
    js_vm_t *vm;
    js_info_t *info;
    const char *src;
    uint32_t script; /* << 24 */
    js_node_t *node;
    uint32_t count;
    uint8_t *out, *start, *last; /* last: the step before, when no jump leads behind it */
    uint32_t *task, *bottom;
    variable_t *variable;
    uint32_t variables, hold, low; /* low: nodes before it are done with */
    uint16_t place[PLACES];
    val_t scope; /* of the closure */
    uint32_t *constants;
    uint32_t constant, constants_most;
    int depth, most;
    uint16_t parameters, length, locals, locals_most, hint, arguments_slot, fail, fall, other;
    uint8_t level;
    bool heap, many, strict, arrow, global, globals, library, uses_arguments, inner;
    uint8_t stands; /* F_ASYNC or F_GENERATOR */
    enum { WELL, NO_ROOM, NO_SLACK, TOO_LARGE } trouble;
} maker_t;

/* --- Nodes --- */

static bool is_leaf(const js_node_t *n)
{
    return n->kind <= N_WORD || n->kind == N_BODY || !n->kids;
}

/* The first node of everything that belongs to n. link_nodes wrote it down. */
static uint32_t first(const maker_t *c, uint32_t n)
{
    const js_node_t *p = &c->node[n];
    return is_leaf(p) ? n : p->kind == N_FUNC ? n - p->kids : p->at;
}

/* The kid before the one at n. */
static uint32_t before(const maker_t *c, uint32_t n)
{
    return first(c, n) - 1;
}

/* The first `count` kids of n, of at most 4. */
static void kids(const maker_t *c, uint32_t n, uint32_t *kid)
{
    uint32_t i = c->node[n].kids, at = n - 1;
    while (i--) {
        if (i < 4)
            kid[i] = at;
        at = before(c, at);
    }
}

static int kind(const maker_t *c, uint32_t n)
{
    return c->node[n].kind;
}

/* --- Names and texts --- */

static val_t no_name(maker_t *c)
{
    c->trouble = NO_ROOM;
    return NAME(NAME_EMPTY);
}

uint32_t js_hex(const char **p, int n)
{
    uint32_t code = 0;
    for (; n--; ++*p) {
        int d = **p <= '9' ? **p - '0' : (**p | 32) - 'a' + 10;
        if (d < 0 || d > 15)
            break;
        code = code << 4 | (uint32_t)d;
    }
    return code;
}

uint32_t js_escape(const char **p, char *out)
{
    static const char plain[] = "n\nt\tr\rb\bf\fv\v";
    const char *q = *p + 1;
    uint32_t code;
    char c = *q++;
    if (c == 'u') {
        if (*q == '{') {
            q++;
            code = js_hex(&q, 8);
            q += *q == '}';
        } else
            code = js_hex(&q, 4);
        *p = q;
        return js_utf8(code > 0x10ffff ? 0xfffd : code, out);
    }
    if (c == 'x') {
        code = js_hex(&q, 2);
        *p = q;
        return js_utf8(code, out);
    }
    *p = q;
    if (c >= '0' && c <= '7') {
        code = (uint32_t)(c - '0');
        for (int i = 0; i < 2 && *q >= '0' && *q <= '7' && code * 8 + 7 < 256 + 7; i++)
            code = code * 8 + (uint32_t)(*q++ - '0');
        *p = q;
        return js_utf8(code, out);
    }
    if (c == '\r' || c == '\n') {
        *p += c == '\r' && *q == '\n';
        return 0;
    }
    if (c == '\xe2' && *q == '\x80' && (q[1] & 0xfe) == 0xa8) { /* U+2028 and U+2029 */
        *p = q + 2;
        return 0;
    }
    for (const char *i = plain; *i; i += 2)
        if (*i == c)
            c = i[1];
    *out = c;
    return 1;
}

/* The string between p and end with what its backslashes mean. */
static val_t decoded(maker_t *c, const char *p, const char *end, unsigned flags)
{
    js_vm_t *vm = c->vm;
    char *const cell_at = vm->free;
    uint32_t *copy = js_bytes(vm, C_STRING, (uint32_t)(end - p)), n = 0;
    if (!copy)
        return no_name(c);
    char *out = (char *)(copy + 1);
    while (p < end) {
        if (*p == '\\') {
            n = js_join_halves(out, n, js_escape(&p, out + n));
        } else if (*p == '\r') { /* A line of a template ends with \n. */
            out[n++] = '\n';
            p += p[1] == '\n' ? 2 : 1;
        } else
            out[n++] = *p++;
    }
    *copy = HEAD(C_STRING, n);
    vm->free = cell_at + js_cell_bytes(*copy);
    val_t v = js_intern(vm, out, n, from_cell(vm, copy), flags | NAME_CELL);
    return v ? v : no_name(c);
}

static val_t interned(maker_t *c, const char *p, const char *end, unsigned flags)
{
    val_t v = js_intern(c->vm, p, (uint32_t)(end - p), c->script | (uint32_t)(p - c->src), flags);
    return v ? v : no_name(c);
}

static const char *string_end(const char *p, char quote, bool *odd)
{
    for (*odd = false; *p != quote && !(quote == '`' && *p == '$' && p[1] == '{'); p++) {
        if (*p == '\\' || *p == '\r')
            *odd = true;
        p += *p == '\\';
    }
    return p;
}

/* The text of a name, string or piece of a template, as a name. */
static val_t name_of(maker_t *c, uint32_t n)
{
    const js_node_t *node = &c->node[n];
    const char *p = c->src + node->at, *end = p;
    bool odd = false;
    if (node->kind == N_STRING || node->kind == N_TEXT) {
        char quote = '`';
        if (node->kind == N_STRING)
            quote = *p++;
        end = string_end(p, quote, &odd);
        return odd ? decoded(c, p, end, 0) : interned(c, p, end, 0);
    }
    for (end += *p == '#'; *(end = js_name(end));) {
        if (*end == '\\') {
            odd = true;
            end += 2;
            if (*end == '{')
                while (*end != '}')
                    end++;
            else
                continue;
        } else if ((signed char)*end >= 0 || js_wide_space(end))
            break;
        end++;
    }
    unsigned flags = node->kind == N_PRIVATE ? NAME_PRIVATE : 0;
    return odd ? decoded(c, p, end, flags) : interned(c, p, end, flags);
}

static uint32_t id_of(maker_t *c, uint32_t n)
{
    return name_id(name_of(c, n));
}

/* Whether the text of a node in the source is this one. */
static bool is_text(const maker_t *c, uint32_t n, const char *text)
{
    const char *p = c->src + c->node[n].at;
    size_t size = strlen(text);
    return !memcmp(p, text, size) && !(js_kinds[(uint8_t)p[size]] & KIND_NAME) &&
           (signed char)p[size] >= 0 && p[size] != '\\';
}

/* --- Steps --- */

static bool slack(maker_t *c)
{
    if (c->trouble)
        return false;
    /* No step is longer than 8 bytes. */
    if (c->out + 8 <= (uint8_t *)&c->node[c->low] && c->out - c->start < 0xfff0)
        return true;
    c->trouble = c->out - c->start < 0xfff0 ? NO_SLACK : TOO_LARGE;
    return false;
}

static void grow(maker_t *c, int by)
{
    c->depth += by;
    if (c->depth > c->most)
        c->most = c->depth;
}

static void step(maker_t *c, int op)
{
    if (!slack(c))
        return;
    c->last = c->out;
    *c->out++ = (uint8_t)op;
    grow(c, grows[op]);
}

static void step1(maker_t *c, int op, uint32_t a)
{
    step(c, op);
    if (c->trouble)
        return;
    *c->out++ = (uint8_t)a;
    if (op == OP_DROP || op == OP_LEAVE || op == OP_OTHERS || op == OP_CALL || op == OP_NEW ||
        op == OP_SUPER)
        c->depth -= (int)a;
}

static void step2(maker_t *c, int op, uint32_t a)
{
    step(c, op);
    if (c->trouble)
        return;
    *c->out++ = (uint8_t)a;
    *c->out++ = (uint8_t)(a >> 8);
}

static void step_named(maker_t *c, int op, uint32_t id)
{
    step2(c, op, id);
    for (int i = (js_op_sizes[op] & OP_SIZE) - 3; i > 0 && !c->trouble; i--)
        *c->out++ = 0;
}

static void drop_words(maker_t *c, int n)
{
    if (n == 1)
        step(c, OP_POP);
    else if (n > 1)
        step1(c, OP_DROP, (uint32_t)n);
}

static uint32_t here(const maker_t *c)
{
    return (uint32_t)(c->out - c->start);
}

/* A jump to a place that is not known yet, as a new head of the chain in the task. */
static void jump(maker_t *c, int op, uint32_t *task)
{
    uint32_t at = here(c) + 1;
    step2(c, op, *task >> 8 & 0xffff);
    *task = (*task & 0xff0000ff) | at << 8;
}

/* How far it is from a step to a place, in the 16 bits that a jump has for it. */
static uint32_t distance(maker_t *c, uint32_t from, uint32_t to)
{
    int32_t by = (int32_t)to - (int32_t)from;
    if (by != (int16_t)by && !c->trouble)
        c->trouble = TOO_LARGE;
    return (uint32_t)by & 0xffff;
}

static void patch(maker_t *c, uint32_t chain)
{
    while (chain && !c->trouble) {
        uint8_t *p = c->start + chain;
        uint32_t by = distance(c, chain - 1, here(c));
        chain = p[0] | (uint32_t)p[1] << 8;
        p[0] = (uint8_t)by;
        p[1] = (uint8_t)(by >> 8);
    }
    c->last = NULL;
}

/* --- What waits --- */

static void wait(maker_t *c, int what, uint32_t with)
{
    if (c->trouble)
        return;
    if ((char *)(c->task - 1) < (char *)(c->variable + c->variables)) {
        c->trouble = NO_ROOM;
        return;
    }
    *--c->task = (uint32_t)what | with << 8;
}

/* The next one of its kind, behind `pass` others. */
static uint32_t *find(maker_t *c, int what, uint32_t pass)
{
    uint32_t *t = c->task;
    while (t < c->bottom && ((*t & 0xff) != (uint32_t)what || pass--))
        t++;
    return t;
}

/* Two at once, the second of which runs first. Most come in pairs, and a call takes more bytes
 * than what it does. So the next one is a function of its own as well. */
static void wait2(maker_t *c, int what, uint32_t with, int second, uint32_t with_it)
{
    wait(c, what, with);
    wait(c, second, with_it);
}

static __attribute__((noinline)) void wait_step(maker_t *c, int op)
{
    wait(c, DO_STEP, (uint32_t)op);
}
static void wait_step1(maker_t *c, int op, uint32_t a)
{
    wait(c, DO_STEP, (uint32_t)op | a << 8);
}
static void wait_named(maker_t *c, int op, uint32_t id)
{
    wait(c, DO_NAMED, (uint32_t)op | id << 8);
}
static void wait_jump(maker_t *c, int op, uint32_t pass)
{
    wait(c, DO_JUMP, (uint32_t)op | pass << 8);
}

/* The nodes from `n` on are still needed until the task that this leaves behind. */
static void hold(maker_t *c, uint32_t n)
{
    wait(c, DO_HOLD, c->hold);
    if (n < c->hold)
        c->hold = n;
}

/* From here on only what belongs to n is needed, and what something else holds. */
static void reached(maker_t *c, uint32_t n)
{
    c->low = n < c->hold ? n : c->hold;
}

/* --- Variables --- */

static variable_t *variable(maker_t *c, uint32_t name)
{
    for (uint32_t i = c->place[name % PLACES]; i; i = c->variable[i - 1].next)
        if (c->variable[i - 1].name == name)
            return &c->variable[i - 1];
    return NULL;
}

/* A new variable of the scope that is being made. In a cell it goes behind the others. */
static void declare(maker_t *c, uint32_t name, unsigned flags)
{
    if (c->trouble)
        return;
    if (c->globals) { /* Those of a script belong to all scripts. */
        step_named(c, flags & VARIABLE_LATE ? OP_MAKE_LEXICAL : OP_MAKE_GLOBAL, name);
        if (flags & VARIABLE_CONST && !c->trouble)
            c->out[-1] = 1;
        return;
    }
    if ((char *)(c->variable + c->variables + 1) > (char *)c->task || c->variables == 0xfffe) {
        c->trouble = NO_ROOM;
        return;
    }
    variable_t *v = &c->variable[c->variables++];
    uint16_t *place = &c->place[name % PLACES];
    *v = (variable_t){
        .name = (uint16_t)name, .next = *place, .level = c->level, .flags = (uint8_t)flags};
    *place = (uint16_t)c->variables;
    if (flags & IN_SCOPE)
        v->slot = c->variables - 1 && (v - 1)->flags & IN_SCOPE && (v - 1)->level == c->level
                      ? (uint16_t)((v - 1)->slot + 1)
                      : 0;
    else if (!(flags & VARIABLE_SELF)) {
        if (c->locals >= MOST_LOCALS) {
            c->many = true; /* All over again, with the variables in a cell. */
            c->trouble = NO_SLACK;
            return;
        }
        v->slot = c->locals++;
        if (c->locals > c->locals_most)
            c->locals_most = c->locals;
    }
}

static uint32_t constant(maker_t *c, val_t v)
{
    if (c->constant == c->constants_most) {
        c->trouble = TOO_LARGE;
        return 0;
    }
    c->constants[1 + c->constant] = v;
    return c->constant++;
}

/* The scope with the variables from `from` on becomes a cell when the code comes here. */
static void enter(maker_t *c, uint32_t from)
{
    uint32_t n = c->variables - from;
    uint32_t *names = js_bytes(c->vm, C_NAMES, n * sizeof(js_variable_t));
    if (!names) {
        c->trouble = NO_ROOM;
        return;
    }
    js_variable_t *v = (js_variable_t *)(void *)(names + 1);
    for (uint32_t i = 0; i < n; i++)
        v[i] = (js_variable_t){c->variable[from + i].name, c->variable[from + i].flags & ~IN_SCOPE};
    step2(c, OP_ENTER, constant(c, from_cell(c->vm, names)));
}

/* Where a name leads that the function does not declare itself: to the scope of its closure. */
static bool outer(const maker_t *c, uint32_t name, uint32_t *up, uint32_t *slot, unsigned *flags)
{
    val_t scope = c->scope;
    for (*up = c->level; scope; ++*up) {
        const uint32_t *p = cell(c->vm, scope), *names = cell(c->vm, p[SCOPE_NAMES]);
        const js_variable_t *v = (const js_variable_t *)(const void *)(names + 1);
        for (uint32_t i = 0, n = *names >> 10; i < n; i++)
            if (v[i].name == name) {
                *slot = i;
                *flags = v[i].flags;
                return true;
            }
        scope = p[SCOPE_OUTER];
    }
    return false;
}

static void scope_step(maker_t *c, int op, uint32_t up, uint32_t slot)
{
    if (up > 255) {
        c->trouble = TOO_LARGE;
        return;
    }
    if (slot < 256 && !up && (op == OP_GET_SCOPE || op == OP_PUT_SCOPE))
        step1(c, op == OP_GET_SCOPE ? OP_GET_SCOPE0 : OP_PUT_SCOPE0, slot);
    else if (slot < 256 && up == 1 && op == OP_GET_SCOPE)
        step1(c, OP_GET_SCOPE1, slot);
    else {
        step1(c, op, up);
        if (c->trouble)
            return;
        *c->out++ = (uint8_t)slot;
        *c->out++ = (uint8_t)(slot >> 8);
    }
}

/* In the library a name that is not one of its variables says where it is in the table of what only
 * the library has: see internals() in tests/js/tables.py. */
static void get_internal(maker_t *c, uint32_t name)
{
    uint32_t n;
    const js_fixed_t *f = js_fixed(B_INTERNAL, &n);
    const char *p = js_name_text(c->vm, name).p;
    val_t v =
        js_fixed_value(c->vm, f + (*p == '$' ? (p[1] & 31) + (p[1] < 'a' ? 51 : 25) : *p - 'A'));
    if (!v)
        c->trouble = NO_ROOM;
    else
        step2(c, OP_CONSTANT, constant(c, v));
}

static void get_name(maker_t *c, uint32_t name, int global)
{
    const variable_t *v = variable(c, name);
    uint32_t up, slot;
    unsigned flags;
    if (v && v->flags & IN_SCOPE)
        scope_step(c, OP_GET_SCOPE, (uint32_t)(c->level - v->level), v->slot);
    else if (v && v->flags & VARIABLE_SELF)
        step(c, OP_SELF);
    else if (v)
        step1(c, OP_GET_LOCAL, v->slot);
    else if (name == A_arguments && !c->arrow && !c->global && !(c->info->more & INFO_MODULE)) {
        step1(c, OP_ARGUMENTS, c->arguments_slot);
    } else if (outer(c, name, &up, &slot, &flags))
        scope_step(c, OP_GET_SCOPE, up, slot);
    else if (name == A_undefined)
        step(c, OP_UNDEFINED);
    else if (c->library)
        get_internal(c, name);
    else
        step_named(c, global, name);
}

/* Sets a name to what is on the stack, which stays there with `keep`. `new`: for the first time. */
static void set_name(maker_t *c, uint32_t name, bool keep, bool new)
{
    const variable_t *v = variable(c, name);
    uint32_t up = 0, slot = 0;
    unsigned flags = 0;
    bool there = true;
    if (v) {
        up = (uint32_t)(c->level - v->level);
        slot = v->slot;
        flags = v->flags;
    } else if (outer(c, name, &up, &slot, &flags))
        flags |= IN_SCOPE;
    else
        there = false;
    if (!new && (flags & (VARIABLE_CONST | VARIABLE_SELF))) {
        if (!(flags & VARIABLE_SELF)) {
            if (flags & VARIABLE_LATE)
                (flags & IN_SCOPE) ? scope_step(c, OP_LATE_SCOPE, up, slot)
                                   : step1(c, OP_LATE_LOCAL, slot);
            step_named(c, OP_CONSTANT_SET, name);
        }
        if (!keep)
            step(c, OP_POP);
        return;
    }
    if (!there && new) {
        step_named(c, OP_FIRST_GLOBAL, name);
        return;
    }
    if (!there) {
        step_named(c, c->strict ? OP_SET_STRICT : OP_SET_GLOBAL, name);
        if (!keep)
            step(c, OP_POP);
        return;
    }
    bool late = flags & VARIABLE_LATE && !new;
    if (flags & IN_SCOPE) {
        if (late)
            scope_step(c, OP_LATE_SCOPE, up, slot);
        scope_step(c, keep ? OP_SET_SCOPE : OP_PUT_SCOPE, up, slot);
    } else {
        if (late)
            step1(c, OP_LATE_LOCAL, slot);
        step1(c, keep ? OP_SET_LOCAL : OP_PUT_LOCAL, slot);
    }
}

/* Goes over the names that a target declares. `declare` them, or only see whether there are any. */
static void declare_names(maker_t *c, uint32_t n, unsigned flags, uint32_t from)
{
    uint32_t *const bottom = c->task;
    wait(c, DO_FIRST, n);
    while (c->task < bottom && !c->trouble) {
        uint32_t kid[4];
        n = *c->task++ >> 8;
        switch (kind(c, n)) {
        case N_NAME: {
            uint32_t name = id_of(c, n);
            const variable_t *v = variable(c, name);
            if (v && v >= &c->variable[from]) /* var a, or a parameter again */
                break;
            declare(c, name, flags);
            break;
        }
        case N_ARRAY:
        case N_OBJECT:
            for (uint32_t i = c->node[n].kids, k = n - 1; i--; k = before(c, k))
                wait(c, DO_FIRST, k);
            break;
        case N_SPREAD:
            wait(c, DO_FIRST, n - 1);
            break;
        case N_ASSIGN:
            kids(c, n, kid);
            wait(c, DO_FIRST, kid[0]);
            break;
        case N_PROP:
            kids(c, n, kid);
            wait(c, DO_FIRST, c->node[n].op == ':' ? kid[1] : kid[0]);
            break;
        default:
            break;
        }
    }
}

/* All names of a var, let or const. */
static void declare_all(maker_t *c, uint32_t n, unsigned flags, uint32_t from)
{
    for (uint32_t i = c->node[n].kids, k = n - 1, kid[4]; i--; k = before(c, k)) {
        kids(c, k, kid);
        declare_names(c, kid[0], flags, from);
    }
}

/* --- Values --- */

/* A new function as it stands at n, an N_FUNC or the N_BODY of a static block. */
static void function(maker_t *c, uint32_t n, uint32_t name, unsigned more)
{
    const js_node_t *f = &c->node[n], *body = f->kind == N_BODY ? f : f - 1;
    uint32_t behind = body->kind == N_BODY ? body->at + js_body_size(body) : 0;
    unsigned flags = f->kind == N_BODY ? F_METHOD : f->op;
    if (c->strict)
        more |= INFO_STRICT;
    val_t info = js_info(c->vm, c->script | f->at, behind, flags, name, more);
    if (!info) {
        c->trouble = NO_ROOM;
        return;
    }
    step2(c, OP_FUNCTION, constant(c, info));
}

static void number(maker_t *c, double x)
{
    if (x >= -32768 && x < 32768 && x == (int)x && (x != 0 || !signbit(x))) {
        int n = (int)x;
        if (n >= -128 && n < 128)
            step1(c, OP_BYTE, (uint8_t)n);
        else
            step2(c, OP_SHORT, (uint16_t)n);
        return;
    }
    val_t v = js_number(c->vm, x);
    if (!v)
        c->trouble = NO_ROOM;
    else
        step2(c, OP_CONSTANT, constant(c, v));
}

/* 017, but not 019. */
static bool is_octal(const char *p, const char *end)
{
    if (*p != '0' || end - p < 2)
        return false;
    while (p < end && *p >= '0' && *p <= '7')
        p++;
    return p == end;
}

static double number_of(const maker_t *c, uint32_t n)
{
    const char *p = c->src + c->node[n].at, *end = p + 1;
    while (js_kinds[(uint8_t)*end] & KIND_NAME || *end == '.' ||
           ((*end == '+' || *end == '-') && (end[-1] | 32) == 'e'))
        end++;
    double x = 0;
    int mark = *p == '0' ? p[1] | 32 : 0;
    if (mark == 'x' || mark == 'o' || mark == 'b')
        js_read_base(p + 2, end, mark == 'x' ? 16 : mark == 'o' ? 8 : 2, &x);
    else if (is_octal(p, end))
        js_read_base(p + 1, end, 8, &x); /* 017 */
    else
        js_read_digits(p, end, &x);
    return x;
}

static bool is_big(const maker_t *c, uint32_t n)
{
    const char *p = c->src + c->node[n].at;
    return js_name(p + (*p == '.'))[-1] == 'n'; /* Not that of `return.5`. */
}

static void wait_values(maker_t *c, uint32_t n, uint32_t count, int what)
{
    /* All kids but the last without their value. */
    for (uint32_t k = n - 1, i = count; i--; k = before(c, k))
        wait(c, i == count - 1 ? what : DO_WITHOUT, k);
}

/* The name for a function or class that has none, from what it is given to. */
static void wait_named_value(maker_t *c, uint32_t n, uint32_t name)
{
    wait(c, DO_VALUE, n);
    if (kind(c, n) == N_FUNC || kind(c, n) == N_CLASS)
        wait(c, DO_HINT, name);
}

/* `count` arguments up to the last one at n. With ... among them all go through an array. */
static void arguments(maker_t *c, uint32_t n, uint32_t count, int plain, int array)
{
    bool spread = false;
    uint32_t k = n;
    for (uint32_t i = 0; i < count; i++, k = before(c, k))
        spread = spread || kind(c, k) == N_SPREAD;
    if (!spread && count < 256) {
        wait_step1(c, plain, count);
        for (k = n; count--; k = before(c, k))
            wait(c, DO_VALUE, k);
        return;
    }
    wait_step(c, array);
    for (k = n; count--; k = before(c, k)) {
        if (kind(c, k) != N_SPREAD)
            wait_step(c, OP_APPEND);
        wait(c, DO_VALUE, k);
    }
    wait_step(c, OP_ARRAY);
}

static bool in_chain(const maker_t *c, uint32_t n)
{
    int k = kind(c, n);
    return (k == N_MEMBER || k == N_INDEX || k == N_CALL) && c->node[n].op & JS_CHAINED;
}

/* What can be read by a fixed name: a.b and a["b"]. Not what is a place in an array. */
static bool fixed_key(maker_t *c, uint32_t n, uint32_t *id)
{
    int k = kind(c, n);
    if (k != N_NAME && k != N_PRIVATE && k != N_STRING)
        return false;
    val_t v = name_of(c, n);
    *id = name_id(v);
    if (k != N_STRING)
        return true;
    js_text_t t = js_name_text(c->vm, *id);
    return !t.n || t.p[0] < '0' || t.p[0] > '9';
}

/* The same for an N_MEMBER or N_INDEX, whose kids are in `kid`: a[b] says nothing fixed. */
static bool fixed_member(maker_t *c, uint32_t n, const uint32_t *kid, uint32_t *id)
{
    return (kind(c, n) == N_MEMBER || kind(c, kid[1]) == N_STRING) && fixed_key(c, kid[1], id);
}

static bool is_super(const maker_t *c, uint32_t n)
{
    return kind(c, n) == N_WORD && c->node[n].op == JS_SUPER;
}

static uint32_t unwrapped(const maker_t *c, uint32_t n)
{
    while (kind(c, n) == N_PAREN && c->node[n].kids == 1)
        n--;
    return n;
}

static void assign(maker_t *c, uint32_t n, bool keep)
{
    uint32_t kid[4], id;
    int op = c->node[n].op;
    kids(c, n, kid);
    uint32_t to = unwrapped(c, kid[0]), value = kid[1];
    bool logical = op && op <= JS_AND;
    int short_jump = op == JS_AND ? OP_AND : op == JS_OR ? OP_OR : OP_NULLISH;
    switch (kind(c, to)) {
    case N_NAME:
        id = id_of(c, to);
        if (logical) {
            if (!keep)
                wait_step(c, OP_POP);
            wait2(c, WAIT_LAND, 0, DO_SET_NAME, id);
            wait_named_value(c, value, id);
            wait_jump(c, short_jump, 0);
        } else {
            wait(c, keep ? DO_SET_NAME : DO_PUT_NAME, id);
            if (op)
                wait_step(c, OP_BIT_OR + op - JS_BIT_OR);
            wait_named_value(c, value, id);
        }
        if (op)
            wait(c, DO_VALUE, to);
        break;
    case N_MEMBER:
    case N_INDEX: {
        kids(c, to, kid);
        bool fixed = fixed_member(c, to, kid, &id);
        if (logical) { /* The object and the key go away on both ways. */
            if (!keep)
                wait_step(c, OP_POP);
            wait(c, WAIT_LAND, 0);
            if (!fixed)
                wait_step(c, OP_NIP);
            wait2(c, DO_STEP, OP_NIP, DO_DEPTH, (uint32_t)c->depth + (fixed ? 2 : 3));
            wait2(c, WAIT_LAND, 0, DO_JUMP, OP_JUMP | 1u << 8);
        }
        if (fixed)
            wait_named(c, keep || logical ? OP_SET : OP_PUT, id);
        else
            wait_step(c, keep || logical ? OP_SET_AT : OP_PUT_AT);
        if (op && !logical)
            wait_step(c, OP_BIT_OR + op - JS_BIT_OR);
        wait(c, DO_VALUE, value);
        if (logical)
            wait_jump(c, short_jump, 0);
        if (op) {
            if (fixed)
                wait_named(c, OP_GET, id);
            else
                wait_step(c, OP_GET_AT);
            wait_step(c, fixed ? OP_DUP : OP_DUP2);
        }
        if (!fixed) {
            if (op)
                wait_step(c, OP_KEY);
            wait(c, DO_VALUE, kid[1]);
        }
        if (is_super(c, kid[0]))
            wait_step(c, OP_THIS);
        else
            wait(c, DO_VALUE, kid[0]);
        break;
    }
    case N_ARRAY:
    case N_OBJECT:
        hold(c, first(c, n));
        wait(c, DO_STORE, to);
        if (keep)
            wait_step(c, OP_DUP);
        wait(c, DO_VALUE, value);
        break;
    default: /* What a call gives back. */
        if (!keep)
            wait_step(c, OP_POP);
        wait2(c, DO_STEP, OP_FAIL | E_ASSIGN << 8, DO_VALUE, to);
    }
}

/* ++ and --. The value from before is only made when somebody needs it. */
static void update(maker_t *c, uint32_t n, bool keep)
{
    int op = (c->node[n].op & ~JS_AFTER) == JS_ADD ? OP_INCREASE : OP_DECREASE;
    bool old = keep && c->node[n].op & JS_AFTER;
    uint32_t to = unwrapped(c, n - 1), kid[4], id;
    switch (kind(c, to)) {
    case N_NAME: {
        id = id_of(c, to);
        const variable_t *v = variable(c, id);
        if (v && !(v->flags & ~VARIABLE_LATE) && !keep) {
            step2(c, OP_ADD_LOCAL, v->slot | (op == OP_INCREASE ? 1u : 255u) << 8);
            return;
        }
        wait2(c, keep && !old ? DO_SET_NAME : DO_PUT_NAME, id, DO_STEP, op);
        if (old) {
            wait2(c, DO_STEP, OP_DUP, DO_STEP, OP_NUMBER);
        }
        wait(c, DO_VALUE, to);
        break;
    }
    case N_MEMBER:
    case N_INDEX: {
        kids(c, to, kid);
        bool fixed = fixed_member(c, to, kid, &id), stays = keep && !old;
        if (fixed)
            wait_named(c, stays ? OP_SET : OP_PUT, id);
        else
            wait_step(c, stays ? OP_SET_AT : OP_PUT_AT);
        wait_step(c, op);
        if (old) {
            wait2(c, DO_STEP, (uint32_t)(fixed ? OP_TUCK : OP_TUCK2), DO_STEP, OP_NUMBER);
        }
        if (fixed)
            wait_named(c, OP_GET, id);
        else
            wait_step(c, OP_GET_AT);
        wait_step(c, fixed ? OP_DUP : OP_DUP2);
        if (!fixed) {
            wait2(c, DO_STEP, OP_KEY, DO_VALUE, kid[1]);
        }
        if (is_super(c, kid[0]))
            wait_step(c, OP_THIS);
        else
            wait(c, DO_VALUE, kid[0]);
        break;
    }
    default:
        if (!keep)
            wait_step(c, OP_POP);
        wait2(c, DO_STEP, OP_FAIL | E_ASSIGN << 8, DO_VALUE, to);
    }
}

static void unary(maker_t *c, uint32_t n)
{
    uint32_t to = n - 1, kid[4], id;
    int op = c->node[n].op, sign = OP_BIT_OR + op - JS_BIT_OR;
    bool number_follows = kind(c, to) == N_NUMBER && !is_big(c, to);
    switch (op) {
    case JS_NOT:
        if (number_follows) { /* !0 is the short way to write true. */
            step(c, number_of(c, to) != 0 ? OP_FALSE : OP_TRUE);
            return;
        }
        break;
    case JS_SUB:
        if (number_follows) {
            number(c, -number_of(c, to));
            return;
        }
        sign = OP_NEGATE;
        break;
    case JS_ADD:
        sign = OP_NUMBER;
        break;
    case JS_VOID:
        wait2(c, DO_STEP, OP_UNDEFINED, DO_WITHOUT, to);
        return;
    case JS_TYPEOF:
        if (kind(c, to) == N_NAME) {
            get_name(c, id_of(c, to), OP_ASK_GLOBAL);
            step(c, OP_TYPEOF);
            return;
        }
        break;
    case JS_DELETE:
        to = unwrapped(c, to);
        if (kind(c, to) == N_MEMBER || kind(c, to) == N_INDEX) {
            if (in_chain(c, to))
                wait(c, WAIT_LAND, 0);
            kids(c, to, kid);
            if (fixed_member(c, to, kid, &id))
                wait_named(c, OP_DELETE, id);
            else {
                wait2(c, DO_STEP, OP_DELETE_AT, DO_VALUE, kid[1]);
            }
            wait(c, in_chain(c, to) ? DO_LINK : DO_VALUE, kid[0]);
            return;
        }
        if (kind(c, to) == N_NAME) {
            step(c, OP_FALSE);
            return;
        }
        wait2(c, DO_STEP, OP_TRUE, DO_WITHOUT, to);
        return;
    default:
        break;
    }
    wait2(c, DO_STEP, sign, DO_VALUE, to);
}

static void template(maker_t *c, uint32_t n)
{
    /* The texts and values in turn. What is empty adds nothing. */
    uint32_t count = c->node[n].kids, k = n - 1;
    bool begun = false; /* whether something comes before the kid */
    for (uint32_t i = count; i--; k = before(c, k)) {
        if (kind(c, k) == N_TEXT) {
            const char *p = c->src + c->node[k].at;
            if (*p == '`' || (*p == '$' && p[1] == '{')) {
                if (count == 1)
                    wait_named(c, OP_NAME, NAME_EMPTY);
                continue;
            }
            if (i)
                wait_step(c, OP_ADD);
            wait(c, DO_VALUE, k);
            continue;
        }
        const char *p = c->src + c->node[first(c, n)].at;
        begun = i > 1 || !(*p == '`' || (*p == '$' && p[1] == '{'));
        if (begun)
            wait_step(c, OP_ADD);
        wait2(c, DO_STEP, OP_STRING, DO_VALUE, k);
    }
}

/* f`a${b}c` is f(["a", "c"], b). The texts stay the same array for every call. */
static void tagged(maker_t *c, uint32_t n)
{
    uint32_t kid[4];
    kids(c, n, kid);
    uint32_t texts = kid[1], count = c->node[texts].kids, k = texts - 1;
    wait_step1(c, OP_CALL, count / 2 + 1);
    for (uint32_t i = count; i--; k = before(c, k))
        if (i & 1)
            wait(c, DO_VALUE, k);
    val_t array = js_array(c->vm, count + 1), raw = V_NONE;
    if (array)
        raw = js_array(c->vm, count / 2 + 1);
    if (!raw || count / 2 + 1 > 255) {
        c->trouble = raw ? TOO_LARGE : NO_ROOM;
        return;
    }
    for (uint32_t i = 0, at = first(c, texts); i < count && !c->trouble; i++) {
        /* The first kid, then the one that begins behind each. */
        if (i & 1) {
            uint32_t end = texts - 1;
            for (uint32_t j = count - 1; j > i; j--)
                end = before(c, end);
            at = end + 1;
            continue;
        }
        const char *p = c->src + c->node[at].at;
        bool odd;
        const char *end = string_end(p, '`', &odd);
        val_t cooked = name_of(c, at), plain = interned(c, p, end, 0);
        if (c->trouble || !js_append(c->vm, array, cooked) || !js_append(c->vm, raw, plain)) {
            c->trouble = NO_ROOM;
            return;
        }
        at++;
    }
    c->info->more |= INFO_KEEPS;
    if (!js_define(c->vm, array, NAME(A_raw), raw, KEY_HIDDEN)) {
        c->trouble = NO_ROOM;
        return;
    }
    wait2(c, DO_STEP, OP_CONSTANT | constant(c, array) << 8, DO_CALLEE, kid[0]);
}

/* A key of an object or class, as a value. */
static void key(maker_t *c, uint32_t n)
{
    switch (kind(c, n)) {
    case N_COMPUTED:
        wait2(c, DO_STEP, OP_KEY, DO_VALUE, n - 1);
        break;
    case N_NUMBER:
        number(c, number_of(c, n));
        step(c, OP_KEY);
        break;
    default:
        step_named(c, OP_NAME, id_of(c, n));
        if (kind(c, n) == N_STRING)
            step(c, OP_KEY);
    }
}

static void object(maker_t *c, uint32_t n)
{
    uint32_t count = c->node[n].kids, k = n - 1, kid[4], id;
    step1(c, OP_OBJECT, count < 255 ? count : 255);
    for (uint32_t i = count; i--; k = before(c, k)) {
        if (kind(c, k) == N_SPREAD) {
            wait2(c, DO_STEP, OP_COPY, DO_VALUE, k - 1);
            continue;
        }
        int op = c->node[k].op;
        kids(c, k, kid);
        if (op == JS_SHORT) {
            wait2(c, DO_NAMED, OP_DEFINE | (id = id_of(c, kid[0])) << 8, DO_VALUE, kid[0]);
        } else if (op != ':') {
            wait2(c, DO_STEP, OP_DEFINE_METHOD | ((uint32_t)op) << 8, DO_FUNCTION, kid[1]);
            wait(c, DO_KEY, kid[0]);
        } else if (fixed_key(c, kid[0], &id)) {
            if (id == A___proto__)
                wait_step(c, OP_DEFINE_PROTO);
            else
                wait_named(c, OP_DEFINE, id);
            wait_named_value(c, kid[1], id);
        } else {
            wait2(c, DO_STEP, OP_DEFINE_AT, DO_VALUE, kid[1]);
            wait(c, DO_KEY, kid[0]);
        }
    }
}

static void array(maker_t *c, uint32_t n)
{
    uint32_t count = c->node[n].kids, k = n - 1;
    step2(c, OP_ARRAY, count);
    for (uint32_t i = count; i--; k = before(c, k))
        if (kind(c, k) == N_HOLE)
            wait_step(c, OP_HOLE);
        else {
            if (kind(c, k) != N_SPREAD)
                wait_step(c, OP_APPEND);
            wait(c, DO_VALUE, k);
        }
}

/* ...a for the array below it. */
static void spread(maker_t *c, uint32_t n)
{
    wait2(c, WAIT_LAND, 0, DO_DEPTH, (uint32_t)c->depth);
    wait2(c, DO_STEP, OP_DROP | 3u << 8, WAIT_LAND, 0);
    wait2(c, WAIT_LOOP, 0, DO_STEP, OP_APPEND_BELOW);
    wait2(c, DO_JUMP, OP_RESULT, DO_JUMP, OP_NEXT);
    wait2(c, DO_MARK, 0, DO_STEP, OP_ITERATOR);
    wait2(c, DO_STEP, OP_ITERATE, DO_JUMP, OP_SPREAD | 1u << 8);
    wait(c, DO_VALUE, n - 1);
}

/* a ? b : c, with what its two sides are wanted for. */
/* A regular expression, whose text begins at p. The machine makes an object of the first constant
 * when it comes here for the first time. */
static void regex(maker_t *c, const char *p)
{
    const char *end = p;
    for (bool set = false; *end != '/' || set; end++)
        if (*end == '\\')
            end++;
        else if (*end == '[' || *end == ']')
            set = *end == '[';
    step2(c, OP_REGEX, constant(c, interned(c, p, end, 0)));
    constant(c, interned(c, end + 1, js_name_plain(end + 1), 0));
}

static void either(maker_t *c, uint32_t n, int what)
{
    uint32_t kid[4];
    kids(c, n, kid);
    wait2(c, WAIT_LAND, 0, what, kid[2]);
    wait2(c, DO_DEPTH, (uint32_t)c->depth, WAIT_LAND, 0);
    wait2(c, DO_JUMP, OP_JUMP | 1u << 8, what, kid[1]);
    wait(c, DO_TEST, kid[0]);
}

static void call(maker_t *c, uint32_t n, uint32_t callee)
{
    uint32_t count = c->node[n].kids - 1u;
    if (is_super(c, callee)) {
        wait_step(c, OP_FIELDS);
        arguments(c, n - 1, count, OP_SUPER, OP_SUPER_ARRAY);
        return;
    }
    arguments(c, n - 1, count, OP_CALL, OP_CALL_ARRAY);
    wait(c, DO_CALLEE, callee);
}

static void class(maker_t *c, uint32_t n);

/* `linked`: n is inside of a?.b.c and not the end of it. */
/* The start of a loop over values, whose WAIT_LOOP is there: -> i n d v */
static void over_values(maker_t *c, uint32_t of)
{
    wait_jump(c, OP_RESULT, 0);
    wait2(c, DO_JUMP, OP_NEXT, DO_MARK, 0);
    wait2(c, DO_STEP, OP_ITERATOR, DO_STEP, OP_ITERATE);
    wait(c, DO_VALUE, of);
}

static void value(maker_t *c, uint32_t n, bool linked)
{
    const js_node_t *node = &c->node[n];
    uint32_t kid[4], id;
    int op = node->op;
    if (!linked && in_chain(c, n))
        wait(c, WAIT_LAND, 0);
    bool chained = in_chain(c, n);
    switch (node->kind) {
    case N_NAME:
        get_name(c, id_of(c, n), OP_GET_GLOBAL);
        break;
    case N_PRIVATE:
    case N_STRING:
    case N_TEXT:
        step_named(c, OP_NAME, id_of(c, n));
        break;
    case N_NUMBER:
        if (is_big(c, n)) {
            step1(c, OP_FAIL, E_BIG);
            step(c, OP_UNDEFINED);
        } else
            number(c, number_of(c, n));
        break;
    case N_REGEX:
        regex(c, c->src + c->node[n].at + 1);
        break;
    case N_WORD:
        if (op == JS_SUPER || op == JS_IMPORT_META)
            step1(c, OP_FAIL, op == JS_SUPER ? E_SUPER : E_MODULE);
        step(c, op == JS_THIS         ? OP_THIS
                : op == JS_NULL       ? OP_NULL
                : op == JS_TRUE       ? OP_TRUE
                : op == JS_FALSE      ? OP_FALSE
                : op == JS_NEW_TARGET ? OP_TARGET
                                      : OP_UNDEFINED);
        break;
    case N_TEMPLATE:
        template(c, n);
        break;
    case N_TAGGED:
        tagged(c, n);
        break;
    case N_ARRAY:
        array(c, n);
        break;
    case N_OBJECT:
        object(c, n);
        break;
    case N_SPREAD:
        spread(c, n);
        break;
    case N_PAREN:
    case N_LIST:
        wait_values(c, n, node->kids, DO_VALUE);
        break;
    case N_UNARY:
        unary(c, n);
        break;
    case N_UPDATE:
        update(c, n, true);
        break;
    case N_ASSIGN:
        assign(c, n, true);
        break;
    case N_COND:
        either(c, n, DO_VALUE);
        break;
    case N_BINARY:
        kids(c, n, kid);
        if (op <= JS_AND) {
            wait2(c, WAIT_LAND, 0, DO_VALUE, kid[1]);
            wait_jump(c, op == JS_AND ? OP_AND : op == JS_OR ? OP_OR : OP_NULLISH, 0);
        } else {
            wait2(c, DO_STEP, (uint32_t)(OP_BIT_OR + op - JS_BIT_OR), DO_VALUE, kid[1]);
        }
        wait(c, DO_VALUE, kid[0]);
        break;
    case N_NEW:
        kids(c, n, kid);
        arguments(c, n - 1, node->kids - 1u, OP_NEW, OP_NEW_ARRAY);
        wait2(c, DO_VALUE, kid[0], DO_STEP, OP_UNDEFINED);
        break;
    case N_CALL:
        kids(c, n, kid);
        call(c, n, kid[0]);
        break;
    case N_CHAIN:
        wait2(c, DO_JUMP, OP_CHAIN, DO_LINK, n - 1);
        break;
    case N_MEMBER:
    case N_INDEX:
        kids(c, n, kid);
        if (is_super(c, kid[0])) {
            if (fixed_member(c, n, kid, &id))
                step_named(c, OP_GET_SUPER, id);
            else {
                step1(c, OP_FAIL, E_SUPER);
                step(c, OP_UNDEFINED);
            }
            break;
        }
        if (fixed_member(c, n, kid, &id))
            wait_named(c, OP_GET, id);
        else {
            wait2(c, DO_STEP, OP_GET_AT, DO_VALUE, kid[1]);
        }
        wait(c, chained ? DO_LINK : DO_VALUE, kid[0]);
        break;
    case N_FUNC:
        function(c, n, c->hint, 0);
        break;
    case N_DECL: /* A function with a name of its own. */
        id = id_of(c, first(c, n));
        function(c, n - 1, id, INFO_NAMED);
        break;
    case N_CLASS:
        class(c, n);
        break;
    case N_AWAIT:
    case N_YIELD:
        if (!c->stands) { /* await in a module */
            step1(c, OP_FAIL, E_LATER);
            step(c, OP_UNDEFINED);
            break;
        }
        if (op) { /* yield* */
            wait_named(c, OP_GET, A_value);
            wait2(c, WAIT_ITERATOR, 1u << 23 | (uint32_t)(c->depth + 3), WAIT_LAND, 0);
            wait2(c, WAIT_LOOP, 0, DO_STEP, OP_POP);
            wait(c, DO_SUSPEND, 0);
            over_values(c, n - 1);
            break;
        }
        wait(c, DO_SUSPEND, 0);
        if (node->kids)
            wait(c, DO_VALUE, n - 1);
        else
            step(c, OP_UNDEFINED);
        break;
    default: /* import() */
        step1(c, OP_FAIL, E_MODULE);
        step(c, OP_UNDEFINED);
    }
}

static void callee(maker_t *c, uint32_t n)
{
    uint32_t kid[4], id;
    switch (kind(c, n)) {
    case N_MEMBER:
    case N_INDEX:
        kids(c, n, kid);
        if (is_super(c, kid[0])) {
            wait2(c, DO_VALUE, n, DO_STEP, OP_THIS);
            return;
        }
        if (fixed_member(c, n, kid, &id))
            wait_named(c, OP_GET_METHOD, id);
        else {
            wait2(c, DO_STEP, OP_GET_METHOD_AT, DO_VALUE, kid[1]);
        }
        wait(c, in_chain(c, n) ? DO_LINK : DO_VALUE, kid[0]);
        return;
    case N_CHAIN:
        wait2(c, DO_JUMP, OP_CHAIN_METHOD, DO_CALLEE, n - 1);
        return;
    case N_PAREN:
        if (c->node[n].kids == 1 && !in_chain(c, unwrapped(c, n))) {
            wait(c, DO_CALLEE, unwrapped(c, n));
            return;
        }
        break;
    default:
        break;
    }
    wait2(c, in_chain(c, n) ? DO_LINK : DO_VALUE, n, DO_STEP, OP_UNDEFINED);
}

static void without(maker_t *c, uint32_t n)
{
    const js_node_t *node = &c->node[n];
    uint32_t kid[4];
    switch (node->kind) {
    case N_ASSIGN:
        assign(c, n, false);
        return;
    case N_UPDATE:
        update(c, n, false);
        return;
    case N_COND:
        either(c, n, DO_WITHOUT);
        return;
    case N_PAREN:
    case N_LIST:
        wait_values(c, n, node->kids, DO_WITHOUT);
        return;
    case N_BINARY:
        if (node->op == JS_AND || node->op == JS_OR) {
            kids(c, n, kid);
            wait2(c, WAIT_LAND, 0, DO_WITHOUT, kid[1]);
            wait(c, DO_TEST, kid[0] | (node->op == JS_OR) << 17);
            return;
        }
        break;
    case N_UNARY:
        if (node->op == JS_NOT || node->op == JS_VOID) {
            wait(c, DO_WITHOUT, n - 1);
            return;
        }
        break;
    case N_EMPTY:
    case N_NUMBER:
    case N_STRING:
    case N_WORD:
    case N_FUNC:
        return;
    default:
        break;
    }
    wait2(c, DO_STEP, OP_POP, DO_VALUE, n);
}

static void test(maker_t *c, uint32_t what)
{
    uint32_t n = unwrapped(c, what & (NODES_MOST - 1)), pass = what >> 18, kid[4];
    bool when = what >> 17 & 1;
    const js_node_t *node = &c->node[n];
#define TEST(n, when, pass) wait(c, DO_TEST, (n) | (uint32_t)(when) << 17 | (pass) << 18)
    if (node->kind == N_UNARY && node->op == JS_NOT) {
        TEST(n - 1, !when, pass);
        return;
    }
    if (node->kind == N_BINARY && (node->op == JS_AND || node->op == JS_OR) && pass < 60) {
        bool stops = node->op == JS_OR; /* The left side decides alone when it is this. */
        kids(c, n, kid);
        if (when == stops) {
            TEST(kid[1], when, pass);
            TEST(kid[0], when, pass);
        } else {
            wait(c, WAIT_LAND, 0);
            TEST(kid[1], when, pass + 1);
            TEST(kid[0], !when, 0);
        }
        return;
    }
#undef TEST
    wait2(c, DO_JUMP, (uint32_t)(when ? OP_JUMP_TRUE : OP_JUMP_FALSE) | pass << 8, DO_VALUE, n);
}

/* Takes the value on the stack into a name, property or pattern. */
static void store(maker_t *c, uint32_t n, bool new)
{
    int what = new ? DO_FIRST : DO_STORE;
    uint32_t kid[4], id, count = c->node[n].kids, k = n - 1;
    n = unwrapped(c, n);
    switch (kind(c, n)) {
    case N_NAME:
        set_name(c, id_of(c, n), false, new);
        break;
    case N_MEMBER:
    case N_INDEX:
        kids(c, n, kid);
        if (fixed_member(c, n, kid, &id)) {
            wait2(c, DO_NAMED, OP_PUT | id << 8, DO_STEP, OP_SWAP);
        } else {
            wait2(c, DO_STEP, OP_PUT_AT, DO_STEP, OP_ROLL);
            wait(c, DO_VALUE, kid[1]);
        }
        if (is_super(c, kid[0]))
            wait_step(c, OP_THIS);
        else
            wait(c, DO_VALUE, kid[0]);
        break;
    case N_ASSIGN:
        kids(c, n, kid);
        wait2(c, what, kid[0], WAIT_LAND, 0);
        if (kind(c, kid[0]) == N_NAME)
            wait_named_value(c, kid[1], id_of(c, kid[0]));
        else
            wait(c, DO_VALUE, kid[1]);
        wait_jump(c, OP_GIVEN, 0);
        break;
    case N_ARRAY:
        wait2(c, DO_STEP, OP_DROP | 3u << 8, DO_STEP, OP_CLOSE);
        for (; count--; k = before(c, k)) {
            if (kind(c, k) == N_SPREAD) {
                wait2(c, what, k - 1, DO_STEP, OP_GATHER);
                continue;
            }
            if (kind(c, k) == N_HOLE)
                wait_step(c, OP_POP);
            else
                wait(c, what, k);
            wait2(c, DO_STEP, OP_PULLED, DO_STEP, OP_PULL);
        }
        wait2(c, DO_STEP, OP_ITERATOR, DO_STEP, OP_ITERATE);
        break;
    case N_OBJECT:
        wait_step(c, OP_POP);
        for (uint32_t i = count; i--; k = before(c, k)) {
            if (kind(c, k) == N_SPREAD) { /* What the others did not take. */
                uint32_t taken = 0;
                wait(c, what, k - 1);
                uint32_t *others = c->task;
                wait_step1(c, OP_OTHERS, 0);
                for (uint32_t j = i, o = before(c, k); j-- && taken < 200; o = before(c, o)) {
                    kids(c, o, kid);
                    if (kind(c, kid[0]) != N_COMPUTED) {
                        wait(c, DO_KEY, kid[0]);
                        taken++;
                    }
                }
                if (!c->trouble)
                    others[-1] |= taken << 16;
                wait_step(c, OP_DUP);
                continue;
            }
            kids(c, k, kid);
            int op = c->node[k].op;
            if (op == ':')
                wait(c, what, kid[1]);
            else
                wait(c, what, kid[0]);
            if (op == '=') { /* {a = 1} */
                wait(c, WAIT_LAND, 0);
                wait_named_value(c, kid[1], id_of(c, kid[0]));
                wait_jump(c, OP_GIVEN, 0);
            }
            if (fixed_key(c, kid[0], &id))
                wait_named(c, OP_GET, id);
            else {
                wait2(c, DO_STEP, OP_GET_AT, DO_KEY, kid[0]);
            }
            wait_step(c, OP_DUP);
        }
        wait_step(c, OP_THING);
        break;
    default:
        wait2(c, DO_STEP, OP_POP, DO_STEP, OP_FAIL | E_ASSIGN << 8);
    }
}

/* --- Statements --- */

/* A depth for a WAIT_ that also holds a chain of jumps. */
static uint32_t at_depth(maker_t *c, int depth)
{
    if (depth > 255)
        c->trouble = TOO_LARGE;
    return (uint32_t)depth << 16;
}
static uint32_t waits_here(maker_t *c)
{
    return at_depth(c, c->depth);
}

/* Whether something between two nodes is a function, which could see the variables around it. */
static bool has_function(const maker_t *c, uint32_t from, uint32_t to)
{
    for (; from < to; from++)
        if (kind(c, from) == N_FUNC || kind(c, from) == N_BODY)
            return true;
    return false;
}

/* The statement itself, when `export` stands before it. */
static uint32_t exported(const maker_t *c, uint32_t n)
{
    return kind(c, n) == N_EXPORT && c->node[n].op ? n - 1 : n;
}

typedef enum { ASK, DECLARE, HOIST } pass_t;

/* What the statements between `low` and n declare for themselves: let, const, classes and
 * functions. ASK says whether there is any. HOIST makes the functions, which are there from the
 * start. */
static bool lexicals(maker_t *c, uint32_t low, uint32_t n, pass_t pass, unsigned flags,
                     uint32_t from)
{
    for (uint32_t k = n - 1; n > low && k >= low && k != ~0u && !c->trouble; k = before(c, k)) {
        uint32_t s = exported(c, k), kid[4];
        const js_node_t *node = &c->node[s];
        if (node->kind == N_VAR && node->op != 'v') {
            if (pass == ASK)
                return true;
            if (pass == DECLARE)
                declare_all(c, s, flags | VARIABLE_LATE | (node->op == 'c' ? VARIABLE_CONST : 0),
                            from);
        } else if (node->kind == N_CLASS) {
            if (pass == ASK)
                return true;
            if (pass == DECLARE) {
                kids(c, s, kid);
                if (kind(c, first(c, s)) == N_NAME)
                    declare_names(c, first(c, s), flags | VARIABLE_LATE, from);
            }
        } else if (node->kind == N_DECL && node->op == JS_FUNCTION) {
            if (pass == ASK)
                return true;
            uint32_t name = first(c, s);
            /* In sloppy code a function in a block belongs to the whole function. */
            if (pass == DECLARE && (c->strict || !c->inner))
                declare_names(c, name, flags, from);
            if (pass == HOIST) {
                uint32_t id = id_of(c, name);
                function(c, s - 1, id, 0);
                set_name(c, id, false, false);
            }
        }
    }
    return false;
}

/* The statements of a block, and those of all cases of a switch. */
static bool block_lexicals(maker_t *c, uint32_t n, pass_t pass, unsigned flags, uint32_t from)
{
    c->inner = true;
    if (kind(c, n) != N_SWITCH)
        return lexicals(c, first(c, n), n, pass, flags, from);
    for (uint32_t i = c->node[n].kids - 1u, k = n - 1, kid[4]; i--; k = before(c, k)) {
        uint32_t low = first(c, k);
        if (!c->node[k].op) { /* Behind the value of the case. */
            kids(c, k, kid);
            low = kid[0] + 1;
        }
        if (lexicals(c, low, k, pass, flags, from))
            return true;
    }
    return false;
}

/* Whether a statement has a scope of its own. */
static bool has_scope(maker_t *c, uint32_t n)
{
    uint32_t low = first(c, n), kid[4];
    switch (kind(c, n)) {
    case N_FOR:
    case N_FOR_IN:
    case N_FOR_OF:
        kids(c, n, kid);
        return kind(c, kid[0]) == N_VAR && c->node[kid[0]].op != 'v';
    case N_TRY:
        return c->node[n].op & 2;
    case N_CLASS:
        return kind(c, low) == N_NAME;
    default:
        return c->node[n].kids && block_lexicals(c, n, ASK, 0, 0);
    }
}

/* The first node that the scope of a statement is about. What is before it may be gone. */
static uint32_t scope_start(const maker_t *c, uint32_t n)
{
    uint32_t kid[4];
    kids(c, n, kid);
    return kind(c, n) == N_TRY      ? first(c, kid[1])
           : kind(c, n) == N_SWITCH ? kid[0] + 1
                                    : first(c, n);
}

static bool scope_has_function(const maker_t *c, uint32_t n)
{
    return has_function(c, scope_start(c, n), n);
}

static void scope(maker_t *c, uint32_t n)
{
    uint32_t from = c->variables, kid[4], *leave = find(c, WAIT_LEAVE, 0);
    bool in_cell = scope_has_function(c, n);
    unsigned flags = in_cell ? IN_SCOPE : 0;
    c->level += in_cell;
    if (in_cell && !c->level)
        c->trouble = TOO_LARGE;
    switch (kind(c, n)) {
    case N_FOR:
    case N_FOR_IN:
    case N_FOR_OF:
        kids(c, n, kid);
        flags |= VARIABLE_LATE | (c->node[kid[0]].op == 'c' ? VARIABLE_CONST : 0);
        declare_all(c, kid[0], flags, from);
        break;
    case N_TRY:
        kids(c, n, kid);
        declare_names(c, kid[1], flags, from);
        break;
    case N_CLASS:
        declare_names(c, first(c, n), flags | VARIABLE_LATE | VARIABLE_CONST, from);
        break;
    default:
        block_lexicals(c, n, DECLARE, flags, from);
    }
    uint32_t count = c->variables - from;
    if (!count) {
        c->level -= in_cell;
        in_cell = false;
    } else if (in_cell)
        enter(c, from);
    else if (kind(c, n) != N_TRY) {
        step1(c, OP_CLEAR, c->variable[from].slot);
        if (!c->trouble)
            *c->out++ = (uint8_t)count;
    }
    if (leave < c->bottom)
        *leave = WAIT_LEAVE | from << 8 | (uint32_t)in_cell << 31;
    if (kind(c, n) == N_BLOCK || kind(c, n) == N_SWITCH)
        block_lexicals(c, n, HOIST, 0, 0);
}

static void leave(maker_t *c, uint32_t arg)
{
    uint32_t from = arg & 0x7fffff;
    if (arg >> 23) {
        step(c, OP_EXIT);
        c->level--;
    }
    while (c->variables > from) {
        const variable_t *v = &c->variable[--c->variables];
        c->place[v->name % PLACES] = v->next;
        if (!(v->flags & (IN_SCOPE | VARIABLE_SELF)) && v->slot < c->locals)
            c->locals = v->slot;
    }
}

static void finally(maker_t *c, uint32_t *task)
{
    jump(c, OP_FINALLY, task);
    c->depth--; /* The place to come back to goes away with the jump back. */
}

/* Leaves everything between here and a task below: loops over values, try and scopes. With
 * `value` the one on top of the stack stays there. */
static void leave_up_to(maker_t *c, const uint32_t *to, bool value)
{
    for (uint32_t *t = c->task; t < to && !c->trouble; t++) {
        uint32_t with = *t >> 8;
        int depth = (int)(with & 0xffff);
        switch (*t & 0xff) {
        case WAIT_LEAVE:
            if (with >> 23)
                step(c, OP_EXIT);
            break;
        case WAIT_ITERATOR:
        case WAIT_KEYS:
        case WAIT_TRY:
            if (!value)
                drop_words(c, c->depth - depth);
            if ((*t & 0xff) == WAIT_ITERATOR)
                step1(c, OP_CLOSE, (uint32_t)(c->depth - depth));
            else if ((*t & 0xff) == WAIT_TRY)
                step(c, OP_UNTRY);
            if (!value)
                drop_words(c, 3);
            break;
        case WAIT_FINALLY:
            depth = (int)(with >> 16);
            if (!value) {
                drop_words(c, c->depth - depth);
                step(c, OP_UNDEFINED);
            } else if (c->depth - 1 > depth)
                step1(c, OP_LEAVE, (uint32_t)(c->depth - 1 - depth));
            finally(c, t);
            if (!value)
                step(c, OP_POP);
            break;
        default:
            break;
        }
    }
}

/* break and continue. */
static void go_out(maker_t *c, uint32_t n)
{
    const int depth = c->depth;
    bool stop = kind(c, n) == N_BREAK, named = c->node[n].kids;
    uint32_t id = named ? id_of(c, n - 1) : 0, *t = c->task, *to = NULL;
    for (; t < c->bottom; t++) {
        int what = (int)(*t & 0xff);
        if (!named && what == (stop ? WAIT_BREAKS : WAIT_CONTINUES)) {
            to = t;
            break;
        }
        if (named && what == (stop ? WAIT_OUT : WAIT_CONTINUES))
            to = t;
        if (named && what == WAIT_LABEL && *t >> 8 == id)
            break;
    }
    if (t == c->bottom || !to) {
        step1(c, OP_FAIL, E_JUMP);
        return;
    }
    leave_up_to(c, to, false);
    drop_words(c, c->depth - (int)(*to >> 24));
    jump(c, OP_JUMP, to);
    c->depth = depth;
}

/* Something that loops: what runs first of all, the jump to the test, the statement, what comes
 * behind each turn, the test. So a turn takes one jump and not two. */
static void loop(maker_t *c, uint32_t n)
{
    uint32_t kid[4], start = ~0u, turn = ~0u, condition, body;
    kids(c, n, kid);
    bool scoped = has_scope(c, n);
    if (kind(c, n) == N_FOR) {
        start = kid[0];
        condition = kid[1];
        turn = kid[2];
        body = kid[3];
    } else {
        condition = kid[0];
        body = kid[1];
    }
    bool endless = kind(c, condition) == N_EMPTY;
    if (scoped)
        wait(c, WAIT_LEAVE, c->variables);
    wait2(c, WAIT_BREAKS, waits_here(c), endless ? WAIT_LOOP : WAIT_LOOP_TRUE, 0);
    hold(c, first(c, condition)); /* It comes behind the statement. */
    if (!endless) {
        wait2(c, DO_VALUE, condition, WAIT_LAND, 0);
    }
    if (turn != ~0u)
        wait(c, DO_WITHOUT, turn);
    if (scoped && scope_has_function(c, n))
        wait_step(c, OP_AGAIN);
    wait2(c, WAIT_CONTINUES, waits_here(c), DO_STATEMENT, body);
    wait(c, DO_MARK, 0);
    if (!endless)
        wait_jump(c, OP_JUMP, 0);
    if (start != ~0u)
        wait(c, kind(c, start) == N_VAR ? DO_STATEMENT : DO_WITHOUT, start);
    if (scoped)
        wait(c, DO_SCOPE, n);
}

/* for (a of b), for (a in b) */
static void loop_over(maker_t *c, uint32_t n)
{
    uint32_t kid[4];
    kids(c, n, kid);
    uint32_t to = kid[0];
    bool keys = kind(c, n) == N_FOR_IN, scoped = has_scope(c, n), new = kind(c, to) == N_VAR;
    if (c->node[n].op)
        step1(c, OP_FAIL, E_LATER);
    if (new) {
        uint32_t of[4];
        new = c->node[to].op != 'v';
        kids(c, to - 1, of); /* Of its only N_DECL. */
        to = of[0];
    }
    wait2(c, WAIT_BREAKS, waits_here(c), keys ? WAIT_KEYS : WAIT_ITERATOR, (uint32_t)c->depth + 3);
    wait2(c, WAIT_LAND, 0, WAIT_LOOP, 0);
    wait(c, WAIT_CONTINUES, at_depth(c, c->depth + 3));
    if (scoped)
        wait(c, WAIT_LEAVE, c->variables);
    wait(c, DO_STATEMENT, kid[2]);
    hold(c, first(c, n));
    wait(c, new ? DO_FIRST : DO_STORE, to);
    if (scoped)
        wait(c, DO_SCOPE, n);
    if (!keys) {
        over_values(c, kid[1]);
        return;
    }
    wait2(c, DO_JUMP, OP_NEXT_KEY, DO_MARK, 0);
    wait2(c, DO_STEP, OP_KEYS, DO_VALUE, kid[1]);
}

static void trying(maker_t *c, uint32_t n)
{
    uint32_t kid[4], depth = (uint32_t)c->depth, op = c->node[n].op;
    kids(c, n, kid);
    wait2(c, DO_DEPTH, depth, WAIT_LAND, 0);
    if (op & 4) {
        wait2(c, DO_STEP, OP_BACK, DO_STATEMENT, n - 1);
        wait2(c, WAIT_FINALLY, at_depth(c, c->depth), DO_STEP, OP_THROW);
        wait2(c, DO_FINALLY, 0, DO_DEPTH, depth + 1);
        wait2(c, WAIT_LAND, 0, DO_JUMP, OP_JUMP | 1u << 8);
        wait2(c, DO_STEP, OP_POP, DO_FINALLY, 0);
        wait2(c, DO_STEP, OP_UNDEFINED, WAIT_TRY, depth + 3);
    }
    if (op & 1) {
        bool scoped = has_scope(c, n);
        if (op & 4) { /* Otherwise the WAIT_LAND from above is this one. */
            wait2(c, DO_DEPTH, depth + 3, WAIT_LAND, 0);
        }
        if (scoped)
            wait(c, WAIT_LEAVE, c->variables);
        wait(c, DO_STATEMENT, op & 2 ? kid[2] : kid[1]);
        if (op & 2) {
            hold(c, first(c, kid[1]));
            wait2(c, DO_FIRST, kid[1], DO_SCOPE, n);
        } else
            wait_step(c, OP_POP);
        wait2(c, DO_DEPTH, depth + (op & 4 ? 4 : 1), WAIT_LAND, 0);
        wait2(c, DO_JUMP, OP_JUMP | 1u << 8, WAIT_TRY, depth + (op & 4 ? 6 : 3));
    }
    wait(c, DO_STATEMENT, kid[0]);
    if (op & 1)
        wait_jump(c, OP_TRY, 0);
    if (op & 4)
        wait_jump(c, OP_TRY, op & 1 ? 2 : 0);
}

static void switching(maker_t *c, uint32_t n)
{
    uint32_t count = c->node[n].kids - 1u, k = n - 1;
    wait2(c, DO_SWITCH_STATE, c->fail, DO_SWITCH_STATE, c->fall | 1u << 16);
    wait(c, DO_SWITCH_STATE, c->other | 2u << 16);
    c->fail = c->fall = c->other = 0;
    wait_step(c, OP_POP);
    wait(c, WAIT_BREAKS, at_depth(c, c->depth + 1));
    bool scoped = has_scope(c, n);
    if (scoped)
        wait(c, WAIT_LEAVE, c->variables);
    wait(c, DO_SWITCH_END, 0);
    for (uint32_t i = count; i--; k = before(c, k))
        wait(c, DO_CASE, k);
    if (scoped)
        wait(c, DO_SCOPE, n);
    wait(c, DO_VALUE, k);
}

static void jump_short(maker_t *c, int op, uint16_t *chain)
{
    uint32_t task = (uint32_t)*chain << 8;
    jump(c, op, &task);
    *chain = (uint16_t)(task >> 8);
}

/* Each case tests its value and goes on to the test of the next, while a statement in front of it
 * that did not break comes in behind the test. */
static void one_case(maker_t *c, uint32_t n, bool tested)
{
    uint32_t count = c->node[n].kids, k = n - 1, kid[4];
    if (!tested && !c->node[n].op) {
        patch(c, c->fail);
        c->fail = 0;
        kids(c, n, kid);
        wait2(c, DO_CASE_BODY, n, DO_STEP, OP_SAME);
        wait2(c, DO_VALUE, kid[0], DO_STEP, OP_DUP);
        return;
    }
    if (tested) {
        jump_short(c, OP_JUMP_FALSE, &c->fail);
        count--;
    } else {
        if (!c->fail)
            jump_short(c, OP_JUMP, &c->fail);
        c->other = (uint16_t)here(c);
    }
    patch(c, c->fall);
    c->fall = 0;
    wait(c, DO_CASE_END, 0);
    for (; count--; k = before(c, k))
        wait(c, DO_STATEMENT, k);
}

static void switch_end(maker_t *c)
{
    patch(c, c->fail);
    if (c->other)
        step2(c, OP_JUMP, distance(c, here(c), c->other));
    patch(c, c->fall);
}

static void class(maker_t *c, uint32_t n)
{
    uint32_t count = c->node[n].kids, kid[4], k = n - 1, constructor = ~0u;
    uint32_t hint = c->hint;
    bool derived = c->node[n].op;
    kids(c, n, kid);
    bool named = kind(c, kid[0]) == N_NAME;
    count -= 1u + derived;
    if (named)
        hint = id_of(c, kid[0]);
    if (named)
        wait(c, WAIT_LEAVE, c->variables);
    wait_step(c, OP_POP);
    for (uint32_t i = count; i--; k = before(c, k)) {
        const js_node_t *m = &c->node[k];
        bool is_static = m->op & JS_STATIC;
        if (m->kind == N_FIELD && m->op == JS_BLOCK) {
            wait2(c, DO_STEP, OP_POP, DO_STEP, OP_CALL);
            wait2(c, DO_FUNCTION, k - 1, DO_STEP, OP_PICK | 1u << 8);
            continue;
        }
        kids(c, k, kid);
        if (m->kind == N_FIELD) {
            wait_step(c, is_static ? OP_STATIC_FIELD : OP_FIELD);
            if (m->kids > 1) {
                if (is_static)
                    wait_step1(c, OP_CALL, 0);
                wait(c, DO_FUNCTION, kid[1]);
                if (is_static)
                    wait_step1(c, OP_PICK, 2);
            } else
                wait_step(c, OP_UNDEFINED);
        } else if (!m->op && kind(c, kid[0]) == N_NAME && is_text(c, kid[0], "constructor")) {
            constructor = kid[1];
            continue;
        } else {
            wait2(c, DO_STEP, OP_CLASS_METHOD | m->op << 8, DO_FUNCTION, kid[1]);
        }
        wait(c, DO_KEY, kid[0]);
    }
    /* The class is made with the function that `constructor` is, or with one from the library. */
    unsigned more = INFO_STRICT | INFO_CLASS | (derived ? INFO_DERIVED : 0);
    val_t info = V_NONE;
    if (constructor != ~0u) {
        const js_node_t *f = &c->node[constructor];
        info =
            js_info(c->vm, c->script | f->at, f[-1].at + js_body_size(&f[-1]), f->op, hint, more);
    } else
        info = js_default_constructor(c->vm, derived, hint, more);
    if (!info) {
        c->trouble = NO_ROOM;
        return;
    }
    if (named) { /* What is static can already use the name. */
        wait2(c, DO_FIRST_NAME, hint, DO_STEP, OP_PICK | 1u << 8);
    }
    wait(c, DO_STEP, OP_CLASS | constant(c, info) << 8);
    kids(c, n, kid);
    if (derived)
        wait(c, DO_VALUE, kid[1]);
    else
        wait_step(c, OP_NONE);
    if (named)
        wait(c, DO_SCOPE, n);
}

static void declaration(maker_t *c, uint32_t n)
{
    int op = c->node[n].op;
    for (uint32_t i = c->node[n].kids, k = n - 1, kid[4]; i--; k = before(c, k)) {
        kids(c, k, kid);
        uint32_t to = kid[0];
        bool name = kind(c, to) == N_NAME, has_value = c->node[k].kids > 1;
        if (!has_value && op == 'v')
            continue;
        if (name)
            wait(c, op == 'v' ? DO_PUT_NAME : DO_FIRST_NAME, id_of(c, to));
        else {
            hold(c, first(c, k));
            wait(c, op == 'v' ? DO_STORE : DO_FIRST, to);
        }
        if (!has_value)
            wait_step(c, OP_UNDEFINED);
        else if (name)
            wait_named_value(c, kid[1], id_of(c, to));
        else
            wait(c, DO_VALUE, kid[1]);
    }
}

/* if (a) function b() {} is old, and the same as with {} around it. */
static void branch(maker_t *c, uint32_t n)
{
    if (kind(c, n) == N_DECL && c->node[n].op == JS_FUNCTION) {
        uint32_t id = id_of(c, first(c, n));
        wait(c, DO_PUT_NAME, id);
        wait_named_value(c, n - 1, id);
    } else
        wait(c, DO_STATEMENT, n);
}

static void statement(maker_t *c, uint32_t n)
{
    const js_node_t *node = &c->node[n];
    uint32_t kid[4], k = n - 1;
    switch (node->kind) {
    case N_EXPR:
        wait(c, DO_WITHOUT, n - 1);
        break;
    case N_VAR:
        declaration(c, n);
        break;
    case N_CLASS:
        wait2(c, DO_FIRST_NAME, id_of(c, first(c, n)), DO_VALUE, n);
        break;
    case N_BLOCK: {
        bool scoped = has_scope(c, n);
        if (scoped)
            wait(c, WAIT_LEAVE, c->variables);
        for (uint32_t i = node->kids; i--; k = before(c, k))
            wait(c, DO_STATEMENT, k);
        if (scoped)
            wait(c, DO_SCOPE, n);
        break;
    }
    case N_IF:
        kids(c, n, kid);
        wait(c, WAIT_LAND, 0);
        if (node->kids > 2) {
            branch(c, kid[2]);
            wait2(c, WAIT_LAND, 0, DO_JUMP, OP_JUMP | 1u << 8);
        }
        branch(c, kid[1]);
        wait(c, DO_TEST, kid[0]);
        break;
    case N_DO:
        kids(c, n, kid);
        wait2(c, WAIT_BREAKS, waits_here(c), WAIT_LOOP_TRUE, 0);
        wait(c, DO_VALUE, kid[1]);
        wait2(c, WAIT_CONTINUES, waits_here(c), DO_STATEMENT, kid[0]);
        wait(c, DO_MARK, 0);
        break;
    case N_WHILE:
    case N_FOR:
        loop(c, n);
        break;
    case N_FOR_IN:
    case N_FOR_OF:
        loop_over(c, n);
        break;
    case N_RETURN:
        wait(c, DO_RETURN, node->kids);
        if (node->kids)
            wait(c, DO_VALUE, n - 1);
        break;
    case N_THROW:
        wait2(c, DO_STEP, OP_THROW, DO_VALUE, n - 1);
        break;
    case N_BREAK:
    case N_CONTINUE:
        go_out(c, n);
        break;
    case N_LABEL:
        kids(c, n, kid);
        wait(c, WAIT_LABEL, id_of(c, kid[0]));
        wait2(c, WAIT_OUT, waits_here(c), DO_STATEMENT, kid[1]);
        break;
    case N_TRY:
        trying(c, n);
        break;
    case N_SWITCH:
        switching(c, n);
        break;
    case N_WITH:
        step1(c, OP_FAIL, E_WITH);
        break;
    case N_IMPORT:
        step1(c, OP_FAIL, E_MODULE);
        break;
    case N_EXPORT:
        if (node->op == 2 && kind(c, n - 1) != N_DECL && kind(c, n - 1) != N_CLASS)
            wait(c, DO_WITHOUT, n - 1);
        else if (node->op)
            wait(c, DO_STATEMENT, n - 1);
        break;
    default: /* A function that was made at the start, or nothing. */
        break;
    }
}

/* return, with a value on the stack or none. */
static void returning(maker_t *c, bool value)
{
    const int depth = c->depth;
    bool around = false;
    for (const uint32_t *t = c->task; t < c->bottom; t++)
        around = around || ((*t & 0xff) >= WAIT_ITERATOR);
    if (!around) {
        step(c, value ? OP_RETURN : OP_END);
        return;
    }
    if (!value)
        step(c, OP_UNDEFINED);
    leave_up_to(c, c->bottom, true);
    if (c->stands)
        step1(c, c->stands & F_ASYNC ? OP_TELL : OP_ITEM, 1);
    step(c, OP_RETURN);
    c->depth = depth - value;
}

/* The call stands still with a value on the stack, and goes on with another one there. */
static void suspend(maker_t *c)
{
    uint32_t land = 0;
    jump(c, OP_SUSPEND, &land);
    if (c->stands & F_GENERATOR) {
        returning(c, true);
        c->depth++;
    }
    patch(c, land >> 8);
}

/* --- Everything that waits, one after the other --- */

static void run_tasks(maker_t *c)
{
    while (c->task < c->bottom && !c->trouble) {
        uint32_t task = *c->task++, with = task >> 8, *t;
        task &= 0xff;
        if (task <= DO_KEY)
            reached(c, task == DO_SCOPE  ? scope_start(c, with)
                       : task == DO_TEST ? first(c, with & (NODES_MOST - 1))
                                         : first(c, with));
        switch ((task_t)task) {
        case DO_VALUE:
        case DO_LINK:
            value(c, with, task == DO_LINK);
            c->hint = NAME_EMPTY;
            break;
        case DO_WITHOUT:
            without(c, with);
            break;
        case DO_CALLEE:
            callee(c, with);
            break;
        case DO_TEST:
            test(c, with);
            break;
        case DO_STATEMENT:
            statement(c, with);
            break;
        case DO_STORE:
        case DO_FIRST:
            store(c, with, task == DO_FIRST);
            break;
        case DO_SCOPE:
            scope(c, with);
            break;
        case DO_FUNCTION:
            function(c, with, NAME_EMPTY, 0);
            break;
        case DO_KEY:
            key(c, with);
            break;
        case DO_STEP:
            switch (js_op_sizes[with & 0xff]) {
            case 1:
                step(c, (int)with);
                break;
            case 2:
                step1(c, with & 0xff, with >> 8);
                break;
            default:
                step2(c, with & 0xff, with >> 8);
            }
            break;
        case DO_NAMED:
            step_named(c, with & 0xff, with >> 8);
            break;
        case DO_SET_NAME:
            set_name(c, with, true, false);
            break;
        case DO_PUT_NAME:
            set_name(c, with, false, false);
            break;
        case DO_FIRST_NAME:
            set_name(c, with, false, true);
            break;
        case DO_HINT:
            c->hint = (uint16_t)with;
            break;
        case DO_JUMP:
            t = find(c, WAIT_LAND, with >> 8);
            jump(c, with & 0xff, t);
            break;
        case DO_FINALLY:
            finally(c, find(c, WAIT_FINALLY, 0));
            break;
        case DO_MARK:
            for (t = c->task; (*t & 0xff) != WAIT_LOOP && (*t & 0xff) != WAIT_LOOP_TRUE;)
                t++;
            *t |= here(c) << 8;
            c->last = NULL;
            break;
        case DO_DEPTH:
            c->depth = (int)with;
            break;
        case DO_HOLD:
            c->hold = with;
            break;
        case DO_RETURN:
            returning(c, with);
            break;
        case DO_SUSPEND:
            step1(c, c->stands & F_ASYNC ? OP_TELL : OP_ITEM, 0);
            suspend(c);
            break;
        case DO_CASE:
        case DO_CASE_BODY:
            one_case(c, with, task == DO_CASE_BODY);
            break;
        case DO_CASE_END:
            if (!c->last || *c->last != OP_JUMP)
                jump_short(c, OP_JUMP, &c->fall);
            break;
        case DO_SWITCH_END:
            switch_end(c);
            break;
        case DO_SWITCH_STATE:
            *(with >> 16 == 0 ? &c->fail : with >> 16 == 1 ? &c->fall : &c->other) = (uint16_t)with;
            break;
        case WAIT_LOOP:
        case WAIT_LOOP_TRUE:
            step2(c, task == WAIT_LOOP ? OP_LOOP : OP_LOOP_TRUE, distance(c, here(c), with));
            break;
        case WAIT_LAND:
        case WAIT_BREAKS:
        case WAIT_CONTINUES:
        case WAIT_OUT:
            if (with & 0xffff)
                patch(c, with & 0xffff);
            break;
        case WAIT_LABEL:
            break;
        case WAIT_LEAVE:
            leave(c, with);
            break;
        case WAIT_TRY:
            step(c, OP_UNTRY);
            /* fall through */
        case WAIT_ITERATOR:
        case WAIT_KEYS:
            step1(c, OP_DROP, 3 - (with >> 23)); /* yield* needs the first of them. */
            break;
        case WAIT_FINALLY:
            patch(c, with & 0xffff);
            c->depth = (int)(with >> 16) + 2;
            break;
        }
    }
}

/* --- A whole function --- */

/* Whether `arguments` may stand in a piece of source. */
static bool has_word(const char *p, uint32_t size)
{
    static const char word[] = "arguments";
    const char *end = p + size;
    while ((p = memchr(p, 'a', (size_t)(end - p))) && (size_t)(end - p) >= sizeof word) {
        if (!memcmp(p, word, sizeof word - 1))
            return true;
        p++;
    }
    return false;
}

/* Notes for each node where what belongs to it begins, and what there is to prepare for. */
static void link_nodes(maker_t *c)
{
    uint32_t most = 1; /* for the scope of the function */
    for (uint32_t i = 0; i < c->count; i++) {
        js_node_t *n = &c->node[i];
        if (n->kind == N_NUMBER) {
            /* Up to four digits stand in the code itself, but for -0. */
            const char *p = c->src + n->at;
            uint32_t size = 0;
            while (size < 5 && p[size] >= '0' && p[size] <= '9')
                size++;
            most += size > 4 || *p == '0' || *p == '.' || p[size] == '.' ||
                    js_kinds[(uint8_t)p[size]] & KIND_NAME;
        } else if (n->kind == N_NAME) {
            c->uses_arguments = c->uses_arguments || is_text(c, i, "arguments");
            most += c->library;
        }
        if (is_leaf(n)) {
            most += n->kind == N_BODY ? 1 : n->kind == N_REGEX ? 2 : 0;
            c->heap = c->heap || n->kind == N_BODY;
            continue;
        }
        uint32_t from = i;
        for (uint32_t k = n->kids; k--;)
            from = first(c, from - 1);
        switch (n->kind) {
        case N_FUNC:
            c->heap = true;
            most++;
            if (i - from > UINT16_MAX) {
                c->trouble = TOO_LARGE;
                return;
            }
            n->kids = (uint16_t)(i - from);
            if (n->op & F_ARROW && n[-1].kind == N_BODY && !c->uses_arguments)
                c->uses_arguments = has_word(c->src + n[-1].at, js_body_size(&n[-1]));
            continue;
        case N_BLOCK:
        case N_FOR:
        case N_FOR_IN:
        case N_FOR_OF:
        case N_SWITCH:
        case N_TRY:
        case N_TAGGED:
            most++;
            break;
        case N_CLASS:
            most += 2;
            break;
        default:
            break;
        }
        n->at = from;
    }
    if (most > 0xffff) {
        c->trouble = TOO_LARGE;
        return;
    }
    c->constants = js_cell(c->vm, C_VALUES, most);
    c->constants_most = most;
    if (!c->constants)
        c->trouble = NO_ROOM;
}

static bool is_strict(const maker_t *c, uint32_t n)
{
    /* "use strict" among the strings that a function begins with. */
    uint32_t count = c->node[n].kids, k = first(c, n);
    bool parameters = !c->global && !(c->info->more & INFO_MODULE);
    if (parameters) {
        for (k = n - 1; count > 1; count--)
            k = before(c, k);
        k++;
    }
    for (; k + 1 < n && kind(c, k) == N_STRING && kind(c, k + 1) == N_EXPR; k += 2)
        if (!memcmp(c->src + c->node[k].at + 1, "use strict", 10))
            return true;
    return false;
}

/* The one at i of the parameters that end before `end`. */
static uint32_t parameter(const maker_t *c, uint32_t end, uint32_t count, uint32_t i)
{
    uint32_t k = end;
    while (--count > i)
        k = before(c, k);
    return k;
}

static uint32_t prologue(maker_t *c, uint32_t n)
{
    const unsigned more = c->info->more, flags = c->heap && !c->global ? IN_SCOPE : 0;
    uint32_t count = 0, last = 0, low = 0, length = ~0u;
    if (!c->global && !(more & INFO_MODULE)) { /* What stands before the body is the first kid. */
        uint32_t k = n - 1;
        for (uint32_t i = c->node[n].kids; i > 1; i--)
            k = before(c, k);
        low = k + 1;
        if (kind(c, k) == N_NAME) { /* a => */
            count = 1;
            last = k;
        } else {
            count = c->node[k].kids - (kind(c, k) == N_CALL ? 1u : 0);
            last = k - 1;
        }
    }
    if (count > MOST_LOCALS / 2) {
        c->trouble = TOO_LARGE;
        return 0;
    }
    c->globals = c->global;
    c->level = !!flags;
    for (uint32_t i = 0; i < count; i++) { /* By their place, which they already have. */
        uint32_t k = parameter(c, last, count, i);
        if (kind(c, k) == N_NAME)
            declare(c, id_of(c, k), flags);
        if (kind(c, k) != N_NAME || flags)
            c->locals++;
        if (length == ~0u && (kind(c, k) == N_ASSIGN || kind(c, k) == N_SPREAD))
            length = i;
    }
    c->length = (uint16_t)(length == ~0u ? count : length);
    if (c->locals_most < c->locals)
        c->locals_most = c->locals;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t k = parameter(c, last, count, i);
        if (kind(c, k) != N_NAME)
            declare_names(c, k, flags, 0);
    }
    /* var, wherever it stands, and in sloppy code the functions in blocks. */
    for (uint32_t i = low; i < n && !c->trouble; i++) {
        const js_node_t *node = &c->node[i];
        if (node->kind == N_VAR && node->op == 'v')
            declare_all(c, i, flags, 0);
        else if (!c->strict &&
                 (node->kind == N_BLOCK || node->kind == N_CASE || node->kind == N_IF))
            for (uint32_t j = node->kids, k = i - 1; j--; k = before(c, k))
                if (kind(c, k) == N_DECL && c->node[k].op == JS_FUNCTION)
                    declare_names(c, first(c, k), flags, 0);
    }
    uint32_t from = c->variables;
    c->inner = false;
    lexicals(c, low, n, DECLARE, flags, 0);
    uint32_t late = c->variables - from;
    bool has_arguments = c->uses_arguments && !c->arrow && !variable(c, A_arguments) &&
                         !(more & (INFO_SCRIPT | INFO_MODULE));
    if (has_arguments && flags)
        declare(c, A_arguments, flags);
    bool named = more & INFO_NAMED && !variable(c, c->info->name);
    if (named)
        declare(c, c->info->name, flags | VARIABLE_SELF);
    c->globals = false;
    if (flags)
        enter(c, 0);
    else if (late) {
        /* A function that stands there as well takes a place too, and has its value at once. */
        step1(c, OP_CLEAR, c->variable[from].slot);
        if (!c->trouble)
            *c->out++ = (uint8_t)late;
    }
    if (named && flags) {
        step(c, OP_SELF);
        set_name(c, c->info->name, false, true);
    }
    if (has_arguments) { /* Made when it is first needed, or at once for the functions inside. */
        c->arguments_slot = c->locals++;
        if (c->locals > c->locals_most)
            c->locals_most = c->locals;
        step1(c, OP_CLEAR, c->arguments_slot);
        if (!c->trouble)
            *c->out++ = 1;
        if (flags || c->stands) { /* Or before the arguments are gone. */
            step1(c, OP_ARGUMENTS, c->arguments_slot);
            if (flags)
                set_name(c, A_arguments, false, true);
            else
                step(c, OP_POP);
        }
    }
    if ((more & (INFO_CLASS | INFO_DERIVED)) == INFO_CLASS)
        step(c, OP_FIELDS);
    if (count)
        hold(c, 0);
    for (uint32_t i = count, k = last; i--; k = before(c, k)) {
        if (kind(c, k) == N_NAME) {
            if (flags) {
                wait2(c, DO_FIRST_NAME, id_of(c, k), DO_STEP, OP_GET_LOCAL | i << 8);
            }
            continue;
        }
        bool rest = kind(c, k) == N_SPREAD;
        wait2(c, DO_FIRST, rest ? k - 1 : k, DO_STEP,
              (uint32_t)(rest ? OP_REST : OP_GET_LOCAL) | i << 8);
    }
    run_tasks(c);
    c->parameters = (uint16_t)count;
    c->inner = false;
    reached(c, low);
    if (!c->trouble)
        lexicals(c, low, n, HOIST, 0, 0);
    return low;
}

static void whole(maker_t *c)
{
    uint32_t n = c->count - 1;
    link_nodes(c);
    if (c->trouble)
        return;
    c->strict = c->strict || is_strict(c, n);
    uint32_t land = 0;
    if (c->stands) {
        step(c, OP_STATE);
        jump(c, OP_TRY, &land);
    }
    uint32_t low = prologue(c, n);
    if (c->stands) {
        wait2(c, WAIT_TRY, 4, DO_RETURN, 0);
        if (c->stands & F_GENERATOR) { /* The generator itself is the first that the caller gets. */
            step1(c, OP_PICK, 3);
            suspend(c);
            step(c, OP_POP);
        }
    }
    for (uint32_t k = n - 1; n > low && k >= low && k != ~0u; k = before(c, k))
        wait(c, DO_STATEMENT, k);
    run_tasks(c);
    if (!c->stands) {
        step(c, OP_END);
        return;
    }
    patch(c, land >> 8);
    c->depth = 2;
    if (c->stands & F_ASYNC) {
        step1(c, OP_TELL, 2);
        step(c, OP_RETURN);
    } else
        step(c, OP_THROW);
}

/* The code goes to the end of the cells, and the constants lose the places that nobody took. */
static void keep(maker_t *c)
{
    js_vm_t *vm = c->vm;
    uint32_t size = here(c), *tail = c->constants + 1 + c->constant;
    js_code_t *code = (js_code_t *)(void *)vm->free;
    memmove(code->byte, c->start, size);
    *code = (js_code_t){.head = HEAD(C_CODE, size + offsetof(js_code_t, byte) - 4),
                        .parameters = c->parameters,
                        .locals = c->locals_most,
                        .stack = (uint16_t)(c->most + 8), /* A step can call something. */
                        .length = c->length};
    while (size & 3)
        code->byte[size++] = 0;
    vm->free = (char *)&code->byte[size];
    if (c->constant < c->constants_most)
        *tail = HEAD(C_VALUES, c->constants_most - c->constant - 1);
    *c->constants = HEAD(C_VALUES, c->constant);
    if (c->strict)
        c->info->more |= INFO_STRICT;
    c->info->code = from_cell(vm, code);
    c->info->constants = from_cell(vm, c->constants);
    vm->made++;
}

bool js_compile(js_vm_t *vm, val_t info_cell, val_t scope_cell)
{
    js_info_t *const info = (js_info_t *)(void *)cell(vm, info_cell);
    const js_source_t *source = &vm->source[info->at >> 24];
    char *const limit = vm->limit;
    uint32_t gap = (uint32_t)(limit - vm->free), slack_more = 1;
    const uint32_t whole_gap = gap;
    unsigned more = info->more;
    bool heap = false;
    /* In front of the nodes there has to be room for the cells that the function needs: names,
     * numbers and the functions inside of it. What a try that failed has made stays there until the
     * next collection, as the table of names can point to it. */
    for (uint32_t reserve = gap / 6; gap > 2048 && reserve < gap - gap / 4;
         gap = (uint32_t)(limit - vm->free)) {
        char *const begin = vm->free;
        js_node_t *nodes = (js_node_t *)(void *)(begin + ((reserve + 7) & ~7u));
        uint32_t room = (uint32_t)((js_node_t *)(void *)limit - nodes), at = info->at & 0xffffff;
        const uint8_t stands = info->behind >> 24 & (F_ASYNC | F_GENERATOR);
        if (stands == (F_ASYNC | F_GENERATOR))
            return js_throw(vm, E_LATER, V_NONE);
        js_t j;
        bool ok = more & (INFO_SCRIPT | INFO_MODULE)
                      ? js_parse(&j, source->src, source->size, nodes, room, source->module)
                      : js_function(&j, source->src, source->size, at, info->behind & 0xffffff,
                                    (int)(info->behind >> 24), nodes, room, source->module);
        if (!ok && !j.full) {
            return js_throw_text(vm, B_SYNTAX_ERROR, j.error, V_NONE);
        }
        /* The steps begin before the nodes, as the first ones can take more than they give. */
        uint32_t ahead = (256 + j.count * 2 * slack_more + 3) & ~3u;
        if (!ok || (room - j.count) * sizeof *nodes < ahead + 512 + j.count)
            break;
        memmove((char *)nodes + ahead, nodes, j.count * sizeof *nodes);
        maker_t c = {.vm = vm,
                     .info = info,
                     .src = source->src,
                     .script = info->at & 0xff000000,
                     .node = (js_node_t *)(void *)((char *)nodes + ahead),
                     .count = j.count,
                     .out = (uint8_t *)nodes,
                     .start = (uint8_t *)nodes,
                     .task = (uint32_t *)(void *)limit,
                     .bottom = (uint32_t *)(void *)limit,
                     .hold = j.count,
                     .scope = scope_cell,
                     .hint = NAME_EMPTY,
                     .heap = heap,
                     .strict = more & (INFO_STRICT | INFO_MODULE | INFO_CLASS),
                     .arrow = info->behind >> 24 & F_ARROW,
                     .global = more & INFO_SCRIPT,
                     .library = !(info->at >> 24),
                     .stands = stands};
        c.variable = (variable_t *)(void *)(c.node + c.count);
        vm->limit = (char *)nodes - 16;
        if (c.count > NODES_MOST)
            c.trouble = TOO_LARGE;
        else
            whole(&c);
        vm->limit = limit;
        if (!c.trouble) {
            keep(&c);
            return true;
        }
        if (vm->step == STEP_ROOM)
            vm->step = STEP_ON;
        if (vm->step != STEP_ON)
            return false;
        if (c.trouble == TOO_LARGE)
            return js_throw(vm, E_LARGE, V_NONE);
        if (c.many)
            heap = true;
        else if (c.trouble == NO_SLACK)
            slack_more *= 4;
        else
            reserve *= 2;
    }
    return js_room(vm, whole_gap + 64); /* Any more than there was is worth a try. */
}

val_t js_info(js_vm_t *vm, uint32_t at, uint32_t behind, unsigned flags, uint32_t name,
              unsigned more)
{
    if (!js_room(vm, 4 * INFO_WORDS))
        return V_NONE;
    js_info_t *info = (js_info_t *)(void *)vm->free;
    vm->free += 4 * INFO_WORDS;
    *info = (js_info_t){.head = HEAD(C_INFO, 0),
                        .at = at,
                        .behind = behind | flags << 24,
                        .name = (uint16_t)name,
                        .more = (uint16_t)more};
    return from_cell(vm, info);
}
