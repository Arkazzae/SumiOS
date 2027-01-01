/* What the parts of the JavaScript machine share. js_run.h is what a caller needs.
 *
 * Everything lies in the one block that the caller gives: this structure, then cells one behind the
 * other up to `free`, then nothing, and from the end down the stack. js_collect slides the cells
 * together, so a cell has no fixed place: it runs only between two steps of the machine, and a
 * step that finds no room gives up, so that it can begin again behind a collection. */
#pragma once
#include "js.h"
#include "js_run.h"
#include <string.h>

/* --- Values --- */

/* 32 bits. ...1 is a whole number of 31 bits. ..00 is a cell, by its address on the chip and by its
 * distance from the block on a computer. ..10 is one of these:
 *
 *   id << 8 | 2       a name: a string or, with V_SYMBOL, a symbol that the table of names holds
 *   n << 8 | what     what is one of V_UNDEFINED up to V_INDEX
 *
 * A name is also the key of a property. Then the bits from 3 to 7 say what is special about it. */
typedef js_value_t val_t;
enum {
    V_NONE = 0, /* a hole in an array, or a variable before its declaration ran */
    V_NAME = 2,
    V_UNDEFINED = 0x06,
    V_NULL = 0x0e,
    V_FALSE = 0x16,
    V_TRUE = 0x1e,
    V_NATIVE = 0x26,  /* a function in C, by its number */
    V_LIBRARY = 0x2e, /* a function of the library in JavaScript, by its number */
    V_INDEX = 0x86,   /* as a key: a whole number of 24 bits. The bits of KEY_FLAGS are 0. */
    V_SYMBOL = 1 << 24,
    V_ATTRIBUTE = 1 << 25 /* in the key of an attribute, which no script can name */
};
enum { KEY_FIXED = 1 << 3, KEY_HIDDEN = 2 << 3, KEY_CONST = 4 << 3, KEY_PAIR = 8 << 3 };
#define KEY_FLAGS  0x78u
#define NAME(id)   ((val_t)(id) << 8 | V_NAME)
#define NATIVE(id) ((val_t)(id) << 8 | V_NATIVE)
/* A function that stands for many has more in its value: reflect() the name of an attribute. */
enum { NATIVE_ID = 0x3ff, REFLECT_SHIFT = 18 };
#define BOOL(x) ((val_t)((x) ? V_TRUE : V_FALSE))

static inline bool is_int(val_t v)
{
    return v & 1;
}
static inline val_t from_int(int32_t n)
{
    return (val_t)n << 1 | 1;
}
static inline int32_t to_int(val_t v)
{
    return (int32_t)v >> 1;
}
static inline bool is_cell(val_t v)
{
    return v && !(v & 3);
}
static inline bool is_name(val_t v)
{
    return (v & 0xff) == V_NAME;
}
static inline bool is_symbol(val_t v)
{
    return is_name(v) && v >= V_SYMBOL;
}
static inline bool is_nullish(val_t v)
{
    return (v & ~8u) == V_UNDEFINED;
}
static inline uint32_t name_id(val_t v)
{
    return v >> 8 & 0xffff;
}

/* --- Cells --- */

/* A cell begins with a word: 1, whether the collector saw it, a bit of its own, 5 bits for the
 * kind, and 24 for the size: bytes of what holds no values, words of the others. An object has 8
 * bits for its words and 16 for how many properties it has. */
/* clang-format off */
typedef enum {
    C_CODE, C_NAMES, C_INDEX, C_TABLE, C_STRING, C_NUMBER, /* no values in these */
    C_INFO,   /* js_info_t */
    C_VALUES, /* just a row of values, as an array or the constants of a function have them */
    C_ROPE,   /* two strings that are still to be put together, and how long they are */
    C_PAIR,   /* what reads and what sets a property */
    C_SCOPE,  /* the scope around it, the names in it, then the variables */
    C_PROPS,  /* a key and a value for each property, and the C_INDEX of many */
    C_OBJECT, C_ARRAY, C_FUNCTION, C_BUILTIN, C_ERROR, C_WRAPPER, C_ARGUMENTS, C_CURSOR, C_REGEX,
    C_NODE,   /* of the document: an element, a text and so on */
    C_VIEW,   /* `style` and the like of an element */
    C_STATE,  /* a generator, or the promise of an async function */
    C_KINDS
} js_cell_t;
/* clang-format on */
enum { HEAD_SEEN = 2, HEAD_BIT = 4 };
#define HEAD(kind, size) ((uint32_t)(size) << 8 | (uint32_t)(kind) << 3 | 1)

/* Where the fields of a cell are, in words. */
/* clang-format off */
enum {
    O_PROTO = 1, O_PROPS, O_WORDS, /* every object. What more one has comes behind these. */
    ARRAY_ITEMS = O_WORDS, ARRAY_LENGTH, ARRAY_WORDS,
    FUNCTION_INFO = O_WORDS, FUNCTION_SCOPE, FUNCTION_HOME, FUNCTION_WORDS,
    FUNCTION_THIS = FUNCTION_WORDS, ARROW_WORDS, /* An arrow keeps `this` from where it was made. */
    BUILTIN_ID = O_WORDS, BUILTIN_WORDS, /* whose table of fixed properties it has */
    WRAPPER_VALUE = O_WORDS, WRAPPER_WORDS,
    CURSOR_OF = O_WORDS, CURSOR_AT, CURSOR_WHAT, CURSOR_WORDS,
    REGEX_PATTERN = O_WORDS, REGEX_FLAGS, REGEX_WORDS,
    ROPE_LEFT = 1, ROPE_RIGHT, ROPE_SIZE, ROPE_WORDS,
    PAIR_GET = 1, PAIR_SET, PAIR_WORDS,
    SCOPE_OUTER = 1, SCOPE_NAMES, SCOPE_SLOTS,
    /* The call that stands still: C_VALUES with its stack, the function and `this`. V_NONE while it
     * runs and when it is over. */
    STATE_KEPT = O_WORDS, STATE_WORDS,
    NODE_TAG = O_PROTO,  /* See node_tag(). What it inherits from follows from it: js_above(). */
    NODE_TEXT = O_PROPS, /* of a text, as long as it has no properties */
    NODE_PARENT = O_WORDS, NODE_NEXT, TEXT_WORDS, NODE_LAST = TEXT_WORDS, NODE_WORDS,
    /* The element, whose table it has, and the key that own_special() last saw. */
    VIEW_OF = O_WORDS, VIEW_WHAT, VIEW_KEY, VIEW_WORDS
};
/* clang-format on */

/* A function as it stands in the source. Every closure of it points here. */
typedef struct {
    uint32_t head;
    uint32_t at;         /* where js_function begins, and the script << 24 */
    uint32_t behind;     /* the end of the body, and F_ flags << 24 */
    uint16_t name, more; /* its name, INFO_ */
    val_t code;          /* V_NONE until it is called, or when the collector dropped it */
    val_t constants;
} js_info_t;
enum {
    INFO_STRICT = 1,
    INFO_CLASS = 2,   /* the constructor of a class */
    INFO_DERIVED = 4, /* of one that extends another */
    INFO_NAMED = 8,   /* it knows itself by its name */
    INFO_SCRIPT = 16, /* a whole source */
    INFO_MODULE = 32,
    INFO_KEEPS = 64 /* Its code stays, as it holds the texts of a tagged template. */
};
enum { INFO_RAW_WORDS = 4, INFO_WORDS = 6 };

/* A variable of a C_SCOPE, for the functions that are parsed later. */
typedef struct {
    uint16_t name, flags;
} js_variable_t;
/* Late: it can be used before it has a value. Self: the name of the function itself, which keeps
 * its value whatever a script does. */
enum { VARIABLE_CONST = 1, VARIABLE_LATE = 2, VARIABLE_SELF = 32 };

typedef struct {
    uint32_t head;
    uint16_t parameters, locals, stack, length; /* length: as the script sees it */
    uint8_t byte[];
} js_code_t;

/* --- Names --- */

/* A name that is not in js_names.h. Its text stays in the source, or lies in a cell. */
typedef struct {
    uint32_t at;   /* C_STRING, or a place in a source and the script << 24 */
    uint32_t size; /* bytes << 8 | NAME_ */
} js_name_t;
enum {
    NAME_USED = 1,
    NAME_SEEN = 2,
    NAME_CELL = 4,
    NAME_WIDE = 8,
    NAME_PRIVATE = 16,
    NAME_IS_SYMBOL = 32,
    NAME_SHARED = 64 /* of Symbol.for() */
};

typedef struct {
    uint32_t head;
    uint32_t room, used, free, buckets; /* free: the first id to use again, by js_name_t.size */
    js_name_t name[]; /* then the next in the same bucket for each, and the buckets, 2 bytes each */
} js_names_t;

/* The ids below NAMES_FIXED never change: 0 to 127 are the strings of one letter. */
enum {
    NAME_LAST_LETTER = 127, /* clang-format off */
    NAME_EMPTY,
#define A(text) A_##text,
#define W(name, text) A_##name,
#define S(name, text) A_##name,
#include "js_names.h"
#undef A
#undef W
#undef S
    NAMES_FIXED, NAMES_WORDS = A_symbol_fields /* clang-format on */
};
_Static_assert(NAMES_FIXED < 1 << 10, "a js_fixed_t has 10 bits for a name");

typedef struct {
    const char *p;
    uint32_t n;
    bool wide; /* not only ASCII */
} js_text_t;

/* --- The machine --- */

/* What is there from the start. Behind each constructor comes its prototype. */
/* clang-format off */
enum {
    B_GLOBAL, B_INTERNAL, B_MATH, B_JSON, B_ITERATOR_PROTO, B_CURSOR_PROTO, B_GENERATOR_PROTO,
    B_OBJECT, B_OBJECT_PROTO, B_FUNCTION, B_FUNCTION_PROTO, B_ARRAY, B_ARRAY_PROTO,
    B_STRING, B_STRING_PROTO, B_NUMBER, B_NUMBER_PROTO, B_BOOLEAN, B_BOOLEAN_PROTO,
    B_SYMBOL, B_SYMBOL_PROTO, B_REGEXP, B_REGEXP_PROTO, B_MAP, B_MAP_PROTO, B_SET, B_SET_PROTO, B_WEAK_MAP, B_WEAK_MAP_PROTO, B_WEAK_SET, B_WEAK_SET_PROTO, B_PROMISE, B_PROMISE_PROTO, B_DATE, B_DATE_PROTO, B_ERROR, B_ERROR_PROTO, B_TYPE_ERROR, B_TYPE_ERROR_PROTO,
    B_RANGE_ERROR, B_RANGE_ERROR_PROTO, B_REFERENCE_ERROR, B_REFERENCE_ERROR_PROTO,
    B_SYNTAX_ERROR, B_SYNTAX_ERROR_PROTO, B_NODE, B_NODE_PROTO, B_ELEMENT, B_ELEMENT_PROTO,
    B_DOCUMENT, B_DOCUMENT_PROTO, B_STYLE_PROTO, B_CLASSES_PROTO,
    B_EVENT, B_EVENT_PROTO, B_OBSERVER, B_OBSERVER_PROTO, B_BROWSER, B_STORAGE, B_URL,
    B_URL_PROTO, B_PARAMS, B_PARAMS_PROTO, B_REQUEST, B_REQUEST_PROTO, B_LOCATION, B_PAGE, JS_BUILTINS
};
/* clang-format on */

/* A call on the stack, in words from `fp`. Below come its variables, the first one lowest, and then
 * what it works on. */
enum {
    F_SCOPE,
    F_CODE,  /* C_CODE of the function that runs */
    F_PC,    /* where the caller goes on, in bytes from the start of its code */
    F_PREV,  /* fp of the caller, counted from `top`, << 4, and DO_ */
    F_COUNT, /* how many arguments, and for DO_REPLACE the distance << 16 */
    F_ARGS   /* the last argument, up to the first. Then the function and `this`. */
};
/* F_COUNT: the word above `this` is new.target, as super() has one that is not the function. */
enum { F_TARGET = 1 << 16 };
enum { /* What happens with what a function returns. */
       DO_PUSH,
       DO_DROP,
       DO_NEW,     /* DO_NEW: `this`, when it returns no object */
       DO_REPLACE, /* goes to a place on the stack, and the step begins again */
       DO_STOP     /* ends js_run */
};

/* clang-format off */
enum { /* What the machine always holds on to. */
    ROOT_NAMES, ROOT_GLOBAL, ROOT_LEXICAL, ROOT_LIBRARY, ROOT_THROWN, ROOT_RESULT, ROOT_TARGET,
    ROOT_JOINS, /* the arrays that join() is in the middle of */
    ROOT_JOBS, /* functions for when the script is over */
    ROOT_KEEP, /* for a step that asks for a collection halfway */
    ROOT_READER,  /* of its HTML */
    ROOT_ADDRESS, /* a string */
    ROOT_SCRIPTS, /* those that wait for their turn */
    ROOT_SCRIPT,  /* the one that runs */
    ROOT_TIMERS,  /* TIMER_WORDS for each */
    ROOT_EVENT, ROOT_TYPE, /* of js_event(): an element or V_NONE, and a name */
    ROOT_BUILTIN, ROOTS = ROOT_BUILTIN + JS_BUILTINS,
    ROOT_DOCUMENT = ROOT_BUILTIN + B_PAGE
};
/* clang-format on */

typedef enum {
    STEP_ON,     /* all is well */
    STEP_THROW,  /* ROOT_THROWN holds what was thrown */
    STEP_ROOM,   /* begin again when there are `wanted` bytes */
    STEP_CALLED, /* a function runs first, and then this again */
    STEP_DEAD    /* no more of this script */
} js_step_t;

enum { /* clang-format off */
#define E(name, kind, text) E_##name,
#include "js_errors.h"
#undef E
    ERRORS /* clang-format on */
};

typedef struct {
    const char *src; /* NULL: free */
    uint32_t size;
    val_t cell;        /* the string that holds it, when it lies in the block */
    bool module, used; /* used: the collector came by something that points into it */
} js_source_t;

/* How far the page is. */
enum { PAGE_NONE, PAGE_READING, PAGE_READ, PAGE_READY, PAGE_DONE };

struct js_vm {
    uint32_t size;
    char *free, *limit; /* behind the last cell, and where the stack can come to */
    const val_t *floor; /* A call that needs the stack below this is one too deep. */
    val_t *sp, *fp, *top;
    val_t *local;      /* the variables of the call at fp */
    const uint8_t *pc; /* While a step runs it stands at its start. */
    js_code_t *code;   /* of the call at fp */
    uint32_t handler;  /* the last try, counted from `top`. 0: none */
    uint32_t wanted;
    int32_t steps;   /* what is left. It counts only what really went on, so that make_room() sees
                        a step that comes to nothing again and again. */
    int32_t charge;  /* what long work costs besides. The machine stops when steps are below it. */
    int32_t in_call; /* What call() in js_run.c needs to go on, when a function in C runs. Or 0. */
    bool jump;       /* The step before the next ends with a jump. */
    js_step_t step;
    const char *dead;
    const js_host_t *host;
    void *of_host;
    uint32_t collections, collected_at, made; /* made: functions that were compiled */
    uint32_t most;                            /* bytes that lived behind a collection, at most */
    uint32_t failed_pc, failed_sp; /* The step that last found no room, and when that was. */
    int32_t failed_steps;
    uint32_t failed_turn,
        turn;        /* turn: how often js_run was called, as each begins with new steps */
    uint32_t failed; /* how often in a row */
    uint32_t random;
    uint8_t next;          /* the source to run next, or 0 */
    uint8_t page;          /* PAGE_ */
    bool missing;          /* There was no source for the script in ROOT_SCRIPT. */
    bool asked, prevented; /* An event of js_event() is on its way, and how the last one ended. */
    int32_t clock, timers; /* milliseconds of js_forward(), and how many timers there were */
    double began;          /* when the page did */
    /* The last string with more than ASCII that was indexed, and a place in it in both counts. And
     * the last one whose length was asked for. Only of use until something moves. */
    val_t near_of, length_of;
    uint32_t near_unit, near_byte, length;
    js_source_t source[JS_SOURCES];
    val_t root[ROOTS];
};

static inline bool is_key(val_t at, val_t key)
{
    return !((at ^ key) & ~KEY_FLAGS);
}

/* Aligned for everything that a cell can hold. */
static inline char *js_first_cell(const js_vm_t *vm)
{
    return (char *)(uintptr_t)vm + sizeof *vm;
}
static inline uint32_t *cell(const js_vm_t *vm, val_t v)
{
#if UINTPTR_MAX == UINT32_MAX
    (void)vm;
    return (uint32_t *)v;
#else
    return (uint32_t *)(void *)((char *)(uintptr_t)vm + v);
#endif
}
static inline val_t from_cell(const js_vm_t *vm, const void *p)
{
#if UINTPTR_MAX == UINT32_MAX
    (void)vm;
    return (val_t)p;
#else
    return (val_t)((const char *)p - (const char *)vm);
#endif
}
static inline unsigned kind_of(const uint32_t *p)
{
    return *p >> 3 & 31;
}
static inline bool is_kind(const js_vm_t *vm, val_t v, unsigned kind)
{
    return is_cell(v) && kind_of(cell(vm, v)) == kind;
}
static inline bool is_object(const js_vm_t *vm, val_t v)
{
    return is_cell(v) && kind_of(cell(vm, v)) >= C_OBJECT;
}
/* An object, or a function that is no cell. */
static inline bool is_thing(const js_vm_t *vm, val_t v)
{
    return is_object(vm, v) || (v & 0xf7) == (V_NATIVE & 0xf7);
}
static inline bool is_string(const js_vm_t *vm, val_t v)
{
    if (!is_cell(v))
        return is_name(v) && v < V_SYMBOL;
    unsigned kind = kind_of(cell(vm, v));
    return kind == C_STRING || kind == C_ROPE;
}
static inline bool is_number(const js_vm_t *vm, val_t v)
{
    return is_int(v) || is_kind(vm, v, C_NUMBER);
}
static inline uint32_t props_of(const uint32_t *object)
{
    return *object >> 16;
}

/* The function that runs in a call, and the call it came from. */
static inline js_info_t *js_frame_info(const js_vm_t *vm, const val_t *fp)
{
    val_t f = fp[F_ARGS + (to_int(fp[F_COUNT]) & 0xffff)];
    if (!is_cell(f))
        f = cell(vm, vm->root[ROOT_LIBRARY])[1 + (f >> 8)];
    else if (kind_of(cell(vm, f)) == C_FUNCTION)
        f = cell(vm, f)[FUNCTION_INFO];
    return (js_info_t *)(void *)cell(vm, f);
}
static inline val_t *js_caller(const js_vm_t *vm, const val_t *fp)
{
    uint32_t back = (uint32_t)to_int(fp[F_PREV]) >> 4;
    return back ? vm->top - back : NULL;
}

/* --- js_heap.c --- */

/* A cell of `words` values after its first word, all V_NONE, or NULL with STEP_ROOM. */
uint32_t *js_cell(js_vm_t *vm, unsigned kind, uint32_t words);
/* A cell of bytes, which are not cleared but for the last word. */
void *js_bytes(js_vm_t *vm, unsigned kind, uint32_t bytes);
/* Whether so many bytes are free. Otherwise STEP_ROOM. */
bool js_room(js_vm_t *vm, uint32_t bytes);
/* Slides together what lives. `drop` forgets the code of functions that do not run. */
void js_collect(js_vm_t *vm, bool drop);
bool js_check(const js_vm_t *vm); /* for tests: whether every cell is well formed */
uint32_t js_cell_bytes(uint32_t head);
void js_set_limit(js_vm_t *vm);
bool js_names_start(js_vm_t *vm);
/* Room for one more name. False with a step. */
bool js_names_room(js_vm_t *vm);
#ifdef JS_STRESS /* A test collects between any two steps, and says now and then that there is no  \
                    room. */
void js_stress(js_vm_t *vm);
bool js_stress_room(const js_vm_t *vm, uint32_t bytes);
#endif

/* A name for the text: a fixed one, one that is there, or a new one. V_NONE with STEP_ROOM. `at`
 * is where the text stands in a source, with the script << 24, or ~0u for a copy. */
val_t js_intern(js_vm_t *vm, const char *p, uint32_t n, uint32_t at, unsigned flags);
val_t js_symbol(js_vm_t *vm, val_t description);
js_text_t js_name_text(const js_vm_t *vm, uint32_t id);
/* The text of a string. Of a rope only its size is right: js_flat first. */
js_text_t js_text(const js_vm_t *vm, val_t v);
/* A string with these bytes. */
val_t js_string(js_vm_t *vm, const char *p, uint32_t n);
/* The same when they lie in the last cell, of which only they stay. */
val_t js_cut(js_vm_t *vm, uint32_t *last, const char *p, uint32_t n);
/* Makes one piece of the string in `*at`. False with STEP_ROOM. */
bool js_flat(js_vm_t *vm, val_t *at);
val_t js_concat(js_vm_t *vm, val_t a, val_t b);
uint32_t js_length(js_vm_t *vm, val_t v); /* in units of UTF-16 */
/* The units from `from` to `to` of a string in one piece. */
val_t js_slice(js_vm_t *vm, val_t v, uint32_t from, uint32_t to);
int js_unit(js_vm_t *vm, val_t v, uint32_t at);
/* Units in front of a byte, and the other way round. */
uint32_t js_byte_of(js_vm_t *vm, val_t v, uint32_t unit); /* where it is in the text */
uint32_t js_units(js_vm_t *vm, val_t v, uint32_t byte);
int js_compare(const js_text_t *a, const js_text_t *b);
bool js_same_text(const js_vm_t *vm, val_t a, val_t b);
bool js_is_private(const js_vm_t *vm, val_t key);

val_t js_number(js_vm_t *vm, double x);
double js_double(const js_vm_t *vm, val_t v);
uint32_t js_print_number(double x, char *out); /* at most 32 bytes */
double js_read_number(js_text_t text);         /* as Number(text) */
const char *js_read_digits(const char *p, const char *end, double *x);
const char *js_read_base(const char *p, const char *end, int base, double *x);
static inline bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}
const char *js_skip_space(const char *p, const char *end);
const char *js_space_before(const char *p, const char *end);
uint32_t js_utf8(uint32_t code, char *out);
/* `more` bytes stand behind n at `out`. The halves of a pair become one letter there. Returns how
 * many bytes there are now. */
uint32_t js_join_halves(char *out, uint32_t n, uint32_t more);
uint32_t js_letter_at(const char **p); /* the code point at *p, which goes on behind it */
uint32_t js_case(uint32_t letter, bool up);

/* --- js_object.c --- */

/* What a key is in a table of properties: a name or V_INDEX. V_NONE with STEP_ROOM. */
val_t js_key(js_vm_t *vm, val_t string);
/* The place of an own property, or NULL. What a builtin always has is not among these. */
val_t *js_find_own(const js_vm_t *vm, const uint32_t *object, val_t key);
typedef struct {
    val_t value; /* or a C_PAIR, with KEY_PAIR in `flags` */
    unsigned flags;
} js_found_t;
/* Looks for a property in a value and all that it inherits from. */
bool js_lookup(js_vm_t *vm, val_t of, val_t key, js_found_t *found);
bool js_own(js_vm_t *vm, val_t of, val_t key, js_found_t *found);
/* Sets an own property, new or not. False with a step. */
bool js_define(js_vm_t *vm, val_t object, val_t key, val_t value, unsigned flags);
bool js_delete(js_vm_t *vm, val_t object, val_t key);
val_t js_object(js_vm_t *vm, unsigned kind, unsigned words, val_t proto);
val_t js_array(js_vm_t *vm, uint32_t room);
bool js_append(js_vm_t *vm, val_t array, val_t value);
bool js_array_set(js_vm_t *vm, val_t array, uint32_t at, val_t value);
val_t js_builtin(js_vm_t *vm, unsigned id);               /* makes it when it is not there yet */
bool js_expect(js_vm_t *vm, val_t object, uint32_t room); /* so many properties will come */
val_t js_item(const js_vm_t *vm, const uint32_t *array, uint32_t at); /* V_NONE for a hole */
uint32_t js_used(const js_vm_t *vm, const uint32_t *array);
val_t *js_item_place(const js_vm_t *vm, const uint32_t *array, uint32_t at); /* or NULL */
bool js_set_length(js_vm_t *vm, val_t array, uint32_t length);
val_t js_key_string(js_vm_t *vm, val_t key);
bool js_makes(const js_info_t *info);
enum { KEYS_ALL = 1, KEYS_HIDDEN = 2, KEYS_SYMBOLS = 4 };
val_t js_keys(js_vm_t *vm, val_t of, unsigned what);
val_t js_proto_of(js_vm_t *vm, val_t v);

/* What an object inherits from, or V_NONE. */
val_t js_node_proto(const js_vm_t *vm, val_t tag);
static inline val_t js_above(const js_vm_t *vm, const uint32_t *object)
{
    val_t v = object[O_PROTO];
    return v & 2 ? js_node_proto(vm, v) : v;
}

/* --- js_node.c --- */

/* The word with the tag of a node is the name of it, `#text` or `#comment`, with what the reader
 * wants to know about open elements from bit 24 on, and these. */
enum {
    NODE_STARTED = 1 << 3, /* a script that ran, waits for its turn or is not to run */
    NODE_LATER = 2 << 3,   /* a script that waits until the page was read */
    NODE_SOON = 4 << 3     /* one that comes whenever there is time */
};
static inline unsigned node_tag(const js_vm_t *vm, val_t node)
{
    return name_id(cell(vm, node)[NODE_TAG]);
}
static inline bool is_element_tag(unsigned tag)
{
    return tag < A_n_comment || tag > A_n_text;
}
static inline bool is_element(const js_vm_t *vm, val_t v)
{
    return is_kind(vm, v, C_NODE) && is_element_tag(node_tag(vm, v));
}
#define JS_TEXT_KEY (NAME(A_n_text) | V_ATTRIBUTE)
static inline val_t js_parent(const js_vm_t *vm, val_t node)
{
    return cell(vm, node)[NODE_PARENT];
}
static inline bool js_is_space(char c)
{
    return (uint8_t)c <= ' ';
}
enum { LONG_NAME = 128 }; /* of a tag or an attribute. The rest is cut off. */
/* The number in front of a word in a list, or 0. */
unsigned js_look_up(const char *list, js_text_t t);
bool js_is_raw(const js_vm_t *vm, val_t node); /* It has text and no elements. */
/* A node without a parent. `tag` is a name. A template comes with the fragment that it holds. */
val_t js_node(js_vm_t *vm, val_t tag);
val_t js_text_node(js_vm_t *vm, unsigned tag, val_t text);
val_t js_first(const js_vm_t *vm, val_t node); /* its first child, or V_NONE, as the others */
val_t js_last(const js_vm_t *vm, val_t node);
val_t js_next(const js_vm_t *vm, val_t node);
val_t js_before(js_vm_t *vm, val_t node);
/* The node behind `v` in the order of the page, in the tree below `top`. With `deep` its children
 * come first. */
val_t js_following(const js_vm_t *vm, val_t top, val_t v, bool deep);
/* Puts a node that has no parent in front of a child of `parent`, or behind all with V_NONE. */
void js_link(js_vm_t *vm, val_t parent, val_t node, val_t before);
void js_unlink(js_vm_t *vm, val_t node);
static inline bool js_has_children(const js_vm_t *vm, val_t node) /* or could have some */
{
    return (*cell(vm, node) >> 8 & 0xff) == NODE_WORDS - 1;
}
/* The first child with this tag. */
val_t js_child(const js_vm_t *vm, val_t node, unsigned tag);
/* Where the value of an attribute is, or NULL. It can be a C_PAIR: see js_piece(). */
val_t *js_attribute(const js_vm_t *vm, val_t node, val_t name);
val_t js_address(js_vm_t *vm, val_t node, val_t name); /* of an attribute, whole */
bool js_set_attribute(js_vm_t *vm, val_t node, val_t name, val_t value);
/* The place of the text of a text or a comment. */
val_t *js_text_place(const js_vm_t *vm, val_t node);
/* A string, and the empty one for what is not in the block. */
static inline val_t js_piece(const js_vm_t *vm, val_t v)
{
    return is_kind(vm, v, C_PAIR) ? NAME(NAME_EMPTY) : v;
}

/* A name from text, in small letters, as tags and attributes have. V_NONE with STEP_ROOM. */
val_t js_lower_name(js_vm_t *vm, const char *p, uint32_t n);
/* A reader that puts what it reads into an open node, or V_NONE. The one in ROOT_READER is that of
 * the page. */
val_t js_reader(js_vm_t *vm, val_t open);
/* Reads text that is not of the page, and returns how much: less than `n` only with a step. */
uint32_t js_read_text(js_vm_t *vm, val_t reader, const char *p, uint32_t n);
/* There is no more. False with a step, and then it has to come again. */
bool js_read_over(js_vm_t *vm, val_t reader);
/* What is in a node as HTML, or with `whole` the node itself, and its text. V_NONE with a step. */
val_t js_html(js_vm_t *vm, val_t node, bool whole);
val_t js_content(js_vm_t *vm, val_t node);
/* The element with a number in what js_write() writes, and the number, or ~0u. */
val_t js_element(const js_vm_t *vm, uint32_t n);
uint32_t js_number_of(const js_vm_t *vm, val_t node);

/* --- js_page.c --- */

/* Where a script comes from: the page, a script, or innerHTML, from where none runs. */
enum { QUEUE_PAGE, QUEUE_ADDED, QUEUE_NEVER };
/* Lets a script wait for its turn, if it is one. False with a step. */
bool js_queue(js_vm_t *vm, val_t script, unsigned from);
bool js_holds_up(const js_vm_t *vm, val_t script); /* The page waits for it. */
enum { TIMER_DUE, TIMER_ID, TIMER_EVERY, TIMER_CALL, TIMER_WITH, TIMER_WORDS, MOST_TIMERS = 200 };
/* Begins what the page does next. False with a step, or when there is nothing. */
bool js_turn(js_vm_t *vm);

/* --- js_regex.c --- */

/* The flags of a regular expression, by the alphabet. */
#define JS_RE_LETTERS "dgimsuvy"
enum {
    JS_RE_ALL_OF_TEXT = 2, /* g */
    JS_RE_FOLD = 4,
    JS_RE_LINES = 8,
    JS_RE_ALL = 16,
    JS_RE_UNICODE = 32 | 64,
    JS_RE_HERE = 128 /* y */
};
/* V_NONE with a step. */
val_t js_regex(js_vm_t *vm, val_t pattern, js_text_t flags);
val_t js_copy_regex(js_vm_t *vm, val_t regex);
/* Its flags, and how many groups it has << 8. The first is the whole match. */
static inline uint32_t js_regex_flags(const js_vm_t *vm, val_t regex)
{
    return (uint32_t)to_int(cell(vm, regex)[REGEX_FLAGS]);
}
/* Looks for a match from a byte of the text on. Gives where it and its groups begin and end, in
 * bytes, or ~0u. They lie in the free memory, and vm->limit keeps them until js_set_limit(). NULL
 * when there is none, or with a step. */
const uint32_t *js_search(js_vm_t *vm, val_t regex, val_t text, uint32_t at);

/* --- js_code.c --- */

/* One letter that begins with a backslash, at *p. Returns its bytes in `out`, at most 4. */
uint32_t js_escape(const char **p, char *out);
uint32_t js_hex(const char **p, int n); /* of at most n digits, over which *p goes */

/* The steps of the machine, in js_steps.h. Each has a fixed size. */
/* clang-format off */
typedef enum {
#define OP(name, size, named, grows) OP_##name,
#include "js_steps.h"
#undef OP
    OPS
} js_op_code_t;
/* clang-format on */
enum { OP_SIZE = 15, OP_NAMED = 128 }; /* The two bytes behind such a step are a name. */
extern const uint8_t js_op_sizes[OPS];
static inline uint32_t js_code_size(const js_code_t *code)
{
    return (code->head >> 8) + 4 - (uint32_t)offsetof(js_code_t, byte);
}

/* Makes the code of a function. False with a step. */
bool js_compile(js_vm_t *vm, val_t info, val_t scope);
val_t js_info(js_vm_t *vm, uint32_t at, uint32_t behind, unsigned flags, uint32_t name,
              unsigned more);
val_t js_default_constructor(js_vm_t *vm, bool derived, uint32_t name, unsigned more);

/* --- js_run.c --- */

/* Throws an error of js_errors.h about `what`, or of any kind with any text. Always false. */
bool js_throw(js_vm_t *vm, int error, val_t what);
val_t js_refuse(js_vm_t *vm, int error, val_t what); /* The same, but V_NONE. */
bool js_throw_text(js_vm_t *vm, unsigned builtin, const char *text, val_t what);
bool js_dead(js_vm_t *vm, const char *why);
/* Collects for the step that found no room. False when there is no use in it. */
bool js_make_room(js_vm_t *vm);
/* Begins a call with two arguments when nothing runs. */
bool js_begin(js_vm_t *vm, val_t f, val_t a, val_t b);
/* A place for a source, or NULL. Collects when all are taken. vm->next is the one to run then. */
js_source_t *js_free_source(js_vm_t *vm);
typedef enum { HINT_DEFAULT, HINT_NUMBER, HINT_STRING } js_hint_t;
/* Makes the value at a place of the stack a simple one, a string, a key. False with a step, as an
 * object can have its own idea of that: then its function runs first, and what was asked for begins
 * again with the value in its place. */
bool js_simple(js_vm_t *vm, val_t *at, js_hint_t hint);
bool js_to_string(js_vm_t *vm, val_t *at); /* in one piece */
bool js_to_number(js_vm_t *vm, val_t *at, double *x);
bool js_to_key(js_vm_t *vm, val_t *at, val_t *key);
/* The same with a function of the library, by its number. */
bool js_replace(js_vm_t *vm, val_t *at, unsigned library, val_t with);
bool js_truth(const js_vm_t *vm, val_t v);
bool js_same(js_vm_t *vm, val_t *a, val_t *b, bool *same); /* ===. False with a step. */
val_t js_type(const js_vm_t *vm, val_t v);
bool js_callable(const js_vm_t *vm, val_t v);
int32_t js_bits(double x);
double js_power(double x, double y);

/* --- js_lib.c --- */

/* A function in C gets its arguments on the stack, the first at args[0], the second at args[-1],
 * itself at args[1] and `this` at args[2]. Three are always there, undefined when the script gave
 * less. V_NONE: see vm->step. It can be called again with the
 * same arguments, so it changes nothing before it is sure to end well. With new, ROOT_TARGET is
 * what stands behind it, and otherwise V_UNDEFINED. */
typedef val_t (*js_native_t)(js_vm_t *vm, val_t *args, int count);
#define FUNCTION(name)                                                                             \
    val_t js_n_##name(__attribute__((unused)) js_vm_t *vm, __attribute__((unused)) val_t *args,    \
                      __attribute__((unused)) int count)
typedef struct {
    uint32_t name : 10, length : 3, flags : 11, call : 8; /* call: its place in js_calls */
} js_native_info_t;
extern const js_native_info_t js_natives[];
extern const js_native_t js_calls[];
#define F(id, name, length, flags) FUNCTION(id);
#define G(id, name, length, flags)
#include "js_natives.h"
#undef F
#undef G
enum {
    NATIVE_NEW = 1,
    NATIVE_ONLY_NEW = 2, /* can be used with new, and only so */
    /* What `this` is. js_native() sees to it. */
    THIS_TEXT = 4, /* anything, but it becomes a string */
    THIS_ARRAY = 8,
    THIS_CHANGES = 16, /* an array that is not frozen */
    THIS_KIND = 32     /* times a js_cell_t */
};
/* Calls a function in C with the arguments at `args`. Three more places below them have to be
 * free. */
val_t js_native(js_vm_t *vm, unsigned id, val_t *args, int count);
/* clang-format off */
enum {
#define F(id, name, length, flags) FN_##id,
#define G F
#include "js_natives.h"
#undef F
#undef G
    FNS
};
enum {
#define L(id, name, length, text) LIB_##id,
#include "js_library.h"
#undef L
    LIBS
};
/* clang-format on */

/* What a builtin has from the start, by rising names. */
typedef struct {
    uint32_t name : 10, what : 3, flags : 7, value : 12;
} js_fixed_t;
enum {
    FIXED_NATIVE,
    FIXED_LIBRARY,
    FIXED_BUILTIN,
    FIXED_INT,
    FIXED_DOUBLE,
    FIXED_NAME,
    FIXED_SYMBOL,
    FIXED_ATTRIBUTE /* a property that stands for it: see reflect() in js_dom.c */
};
enum { FIXED_CLASS = 1 << 11 }; /* More of FIXED_ATTRIBUTE: the class of the nodes with a name. */
const js_fixed_t *js_fixed(unsigned builtin, uint32_t *count);
const js_fixed_t *js_find_fixed(unsigned builtin, val_t key); /* or NULL */
int js_builtin_proto(unsigned builtin);                       /* -1: none */
int js_builtin_call(unsigned builtin); /* the number of its function, or -1 */
val_t js_fixed_value(js_vm_t *vm, const js_fixed_t *f);
js_source_t js_library(void); /* the texts, which are the first source */
val_t js_library_info(js_vm_t *vm, uint32_t id);
uint32_t js_library_name(uint32_t id);
/* The next value of a C_CURSOR. V_NONE behind the last one, or with a step. */
val_t js_cursor_next(js_vm_t *vm, uint32_t *cursor);
val_t js_result(js_vm_t *vm, val_t v, bool end); /* {value: v, done: end} */
