/* The machine: it does one step of a function after the other. Calls, errors and what a value is
 * turned into are here as well. */
#include "js_vm.h"
#include <math.h>
#pragma GCC push_options /* The steps themselves further down are not built for size. */
#include "js_small.h"

/* A step that cannot end leaves the stack as it was and says why in vm->step. So a collection, or a
 * function that it needs, can run before it begins again. */

bool js_dead(js_vm_t *vm, const char *why)
{
    vm->step = STEP_DEAD;
    vm->dead = why;
    return false;
}

/* --- Errors --- */

static uint32_t copy_text(char *out, uint32_t n, const char *from, uint32_t size)
{
    if (size > n)
        for (size = n; size && (from[size] & 0xc0) == 0x80; size--)
            ; /* not in the middle of a letter */
    memcpy(out, from, size);
    return size;
}

/* A few words about a value, for the text of an error. */
static uint32_t describe(js_vm_t *vm, val_t v, char *out, uint32_t n)
{
    char number[32];
    if (is_symbol(v) || is_string(vm, v)) {
        js_text_t t = js_text(vm, v);
        return t.p ? copy_text(out, n, t.p, t.n) : copy_text(out, n, "a string", 8);
    }
    if (is_number(vm, v))
        return copy_text(out, n, number, js_print_number(js_double(vm, v), number));
    js_text_t t = js_text(vm, v == V_NULL    ? NAME(A_null)
                              : v == V_TRUE  ? NAME(A_true)
                              : v == V_FALSE ? NAME(A_false)
                                             : js_type(vm, v));
    return copy_text(out, n, t.p, t.n);
}

bool js_throw_text(js_vm_t *vm, unsigned builtin, const char *text, val_t what)
{
    char out[160];
    uint32_t n = 0;
    if (vm->step != STEP_ON) /* Something before it comes first. */
        return false;
    for (; *text && n < sizeof out; text++)
        if (*text == '%' && text[1] == 's') {
            uint32_t room = (uint32_t)sizeof out - n;
            n += describe(vm, what, out + n, room < 80 ? room : 80);
            text++;
        } else
            out[n++] = *text;
    val_t message = js_string(vm, out, n), proto = js_builtin(vm, builtin + 1), error = V_NONE;
    if (message && proto)
        error = js_object(vm, C_ERROR, O_WORDS, proto);
    if (!error || !js_define(vm, error, NAME(A_message), message, KEY_HIDDEN))
        return false;
    vm->root[ROOT_THROWN] = error;
    vm->step = STEP_THROW;
    return false;
}

bool js_throw(js_vm_t *vm, int error, val_t what)
{
/* The kind stands in front of each text. */
#define KIND_TYPE      "0"
#define KIND_RANGE     "1"
#define KIND_REFERENCE "2"
#define KIND_SYNTAX    "3"
    static const char texts[] =
#define E(name, kind, text) KIND_##kind text "\0"
#include "js_errors.h"
#undef E
        ;
    const char *text = texts;
    while (error--)
        text += strlen(text) + 1;
    return js_throw_text(vm, B_TYPE_ERROR + 2 * (unsigned)(*text - '0'), text + 1, what);
}

val_t js_refuse(js_vm_t *vm, int error, val_t what)
{
    js_throw(vm, error, what);
    return V_NONE;
}

static bool is_strict(const js_vm_t *vm)
{
    return js_frame_info(vm, vm->fp)->more & INFO_STRICT;
}

/* --- What a value is --- */

bool js_truth(const js_vm_t *vm, val_t v)
{
    if (is_int(v))
        return v != from_int(0);
    if (!is_cell(v))
        return v != V_FALSE && !is_nullish(v) && v != NAME(NAME_EMPTY) && v;
    unsigned kind = kind_of(cell(vm, v));
    if (kind == C_STRING || kind == C_ROPE)
        return js_text(vm, v).n;
    double x = kind == C_NUMBER ? js_double(vm, v) : 1;
    return x != 0 && !isnan(x);
}

bool js_callable(const js_vm_t *vm, val_t v)
{
    if (!is_cell(v))
        return is_thing(vm, v);
    const uint32_t *p = cell(vm, v);
    return kind_of(p) == C_FUNCTION ||
           (kind_of(p) == C_BUILTIN && js_builtin_call((unsigned)to_int(p[BUILTIN_ID])) >= 0);
}

val_t js_type(const js_vm_t *vm, val_t v)
{
    unsigned name = is_number(vm, v)                  ? A_number
                    : is_symbol(v)                    ? A_symbol
                    : is_string(vm, v)                ? A_string
                    : v == V_TRUE || v == V_FALSE     ? A_boolean
                    : js_callable(vm, v)              ? A_function
                    : v == V_UNDEFINED || v == V_NONE ? A_undefined
                                                      : A_object;
    return NAME(name);
}

int32_t js_bits(double x)
{
    if (x >= -2147483648.0 && x <= 2147483647.0)
        return (int32_t)x;
    if (!isfinite(x))
        return 0;
    x = fmod(trunc(x), 4294967296.0);
    return (int32_t)(uint32_t)(x < 0 ? x + 4294967296.0 : x);
}

bool js_simple(js_vm_t *vm, val_t *at, js_hint_t hint)
{
    static const uint16_t name[] = {A_default, A_number, A_string};
    return !is_thing(vm, *at) || js_replace(vm, at, LIB_primitive, NAME(name[hint]));
}

bool js_to_string(js_vm_t *vm, val_t *at)
{
    char text[32];
    val_t v = *at;
    if (is_name(v) && !is_symbol(v))
        return true;
    if (is_string(vm, v))
        return js_flat(vm, at);
    if (is_symbol(v))
        return js_throw(vm, E_SYMBOL, NAME(A_string));
    if (is_thing(vm, v))
        return js_simple(vm, at, HINT_STRING);
    if (is_number(vm, v))
        v = js_string(vm, text, js_print_number(js_double(vm, v), text));
    else
        v = NAME(v == V_NULL    ? A_null
                 : v == V_TRUE  ? A_true
                 : v == V_FALSE ? A_false
                                : A_undefined);
    if (v)
        *at = v;
    return v;
}

bool js_to_number(js_vm_t *vm, val_t *at, double *x)
{
    val_t v = *at;
    if (is_number(vm, v))
        *x = js_double(vm, v);
    else if (is_symbol(v))
        return js_throw(vm, E_SYMBOL, NAME(A_number));
    else if (is_string(vm, v)) {
        if (!js_flat(vm, at))
            return false;
        *x = js_read_number(js_text(vm, *at));
    } else if (is_thing(vm, v))
        return js_simple(vm, at, HINT_NUMBER);
    else
        *x = v == V_TRUE ? 1 : v == V_UNDEFINED || !v ? (double)NAN : 0;
    return true;
}

bool js_to_key(js_vm_t *vm, val_t *at, val_t *key)
{
    val_t v = *at;
    if (is_int(v) && to_int(v) >= 0 && to_int(v) < 1 << 24) {
        *key = (val_t)to_int(v) << 8 | V_INDEX;
        return true;
    }
    if (!is_symbol(v) && !js_to_string(vm, at))
        return false;
    return (*key = js_key(vm, *at));
}

/* Both strings in one piece, when they have to be looked at. */
bool js_same(js_vm_t *vm, val_t *a, val_t *b, bool *same)
{
    val_t x = *a, y = *b;
    *same = x == y;
    if (x == y) /* NaN is not the same as itself. */
        *same = !is_kind(vm, x, C_NUMBER) || !isnan(js_double(vm, x));
    else if (is_cell(x) || is_cell(y)) {
        if (is_string(vm, x) && is_string(vm, y)) {
            if (js_text(vm, x).n != js_text(vm, y).n)
                return true;
            if (!js_flat(vm, a) || !js_flat(vm, b))
                return false;
            *same = js_same_text(vm, *a, *b);
        } else if (is_number(vm, x) && is_number(vm, y)) /* 0 is the same as -0. */
            *same = js_double(vm, x) == js_double(vm, y);
    }
    return true;
}

/* --- Calls --- */

static val_t *frame_function(val_t *fp)
{
    return &fp[F_ARGS + (to_int(fp[F_COUNT]) & 0xffff)];
}

static inline js_code_t *code_of(const js_vm_t *vm, const js_info_t *info)
{
    return (js_code_t *)(void *)cell(vm, info->code);
}

/* Where the machine is, in bytes from the start of the code. */
static uint32_t place(const js_vm_t *vm)
{
    return vm->fp ? (uint32_t)(vm->pc - vm->code->byte) : 0;
}

/* The function of a closure, of the library, or of a whole script. */
static val_t info_of(js_vm_t *vm, val_t f)
{
    if (!is_cell(f))
        return js_library_info(vm, f >> 8);
    return kind_of(cell(vm, f)) == C_FUNCTION ? cell(vm, f)[FUNCTION_INFO] : f;
}

/* Everything that a call of f needs, so that enter() cannot fail. `more`: words that the caller
 * puts on the stack before it. */
static bool ready(js_vm_t *vm, val_t f, uint32_t more)
{
    val_t at = info_of(vm, f);
    if (!at)
        return false;
    js_info_t *info = (js_info_t *)(void *)cell(vm, at);
    if (!info->code) {
        if (!js_compile(vm, at, is_kind(vm, f, C_FUNCTION) ? cell(vm, f)[FUNCTION_SCOPE] : V_NONE))
            return false;
        vm->charge += 1 + (int32_t)((info->behind & 0xffffff) - (info->at & 0xffffff)) / 64;
    }
    const js_code_t *code = code_of(vm, info);
    uint32_t bytes = 4 * (F_ARGS + code->locals + code->stack + more);
    if (vm->sp - bytes / 4 < vm->floor)
        return js_throw(vm, E_STACK, V_NONE);
    if (bytes <= (size_t)((char *)vm->sp - vm->free))
        return true;
    vm->step = STEP_ROOM;
    vm->wanted = bytes;
    return false;
}

/* Puts a call on the stack. Everything for it is there. */
static inline void begin_call(js_vm_t *vm, uint32_t count, uint32_t more, unsigned action,
                              uint32_t resume, val_t scope, js_code_t *code)
{
    val_t *fp = vm->sp - F_ARGS, *caller = vm->fp;
    uint32_t i = 0, n = code->parameters < count ? code->parameters : count;
    fp[F_COUNT] = from_int((int32_t)(count | more << 16));
    fp[F_PREV] = from_int((int32_t)((caller ? vm->top - caller : 0) << 4 | action));
    fp[F_PC] = from_int((int32_t)resume);
    fp[F_CODE] = from_cell(vm, code);
    fp[F_SCOPE] = scope;
    val_t *local = fp - code->locals;
    for (const val_t *from = fp + F_ARGS + count; i < n; i++)
        local[i] = *--from;
    for (n = code->locals; i < n; i++)
        local[i] = V_UNDEFINED;
    vm->fp = fp;
    vm->local = vm->sp = local;
    vm->code = code;
    vm->pc = code->byte;
    vm->limit = (char *)(local - code->stack);
}

/* Begins the function that stands above its `count` arguments on the stack, for which ready() said
 * yes. The caller goes on at `resume`. */
static void enter(js_vm_t *vm, uint32_t count, uint32_t more, unsigned action, uint32_t resume)
{
    val_t *sp = vm->sp, f = sp[count], scope = V_NONE;
    if (is_cell(f) && kind_of(cell(vm, f)) == C_FUNCTION) {
        const uint32_t *p = cell(vm, f);
        scope = p[FUNCTION_SCOPE];
        if ((*p >> 8 & 0xff) == ARROW_WORDS - 1)
            sp[count + 1] = p[FUNCTION_THIS];
    }
    const js_info_t *info = (const js_info_t *)(const void *)cell(vm, info_of(vm, f));
    if (!(info->more & INFO_STRICT) && is_nullish(sp[count + 1]))
        sp[count + 1] = vm->root[ROOT_GLOBAL];
    begin_call(vm, count, more, action, resume, scope, code_of(vm, info));
}

/* The most frequent call: a closure that has run before, without new. False when it is another. */
static inline bool call_closure(js_vm_t *vm, uint32_t count, uint32_t size)
{
    val_t *sp = vm->sp, f = sp[count];
    const uint32_t *p;
    if (!is_cell(f) || kind_of(p = cell(vm, f)) != C_FUNCTION)
        return false;
    const js_info_t *info = (const js_info_t *)(const void *)cell(vm, p[FUNCTION_INFO]);
    if (!info->code || info->more & INFO_CLASS)
        return false;
    js_code_t *code = code_of(vm, info);
    const val_t *low = sp - F_ARGS - code->locals - code->stack;
    if (low < vm->floor || (const char *)low < vm->free)
        return false;
    if ((*p >> 8 & 0xff) == ARROW_WORDS - 1)
        sp[count + 1] = p[FUNCTION_THIS];
    else if (!(info->more & INFO_STRICT) && is_nullish(sp[count + 1]))
        sp[count + 1] = vm->root[ROOT_GLOBAL];
    begin_call(vm, count, 0, DO_PUSH, (uint32_t)(vm->pc - vm->code->byte) + size, p[FUNCTION_SCOPE],
               code);
    return true;
}

/* The machine is in the call at fp again. What ran in between may have needed less of the stack
 * than this call can, and then there can be cells now where its stack would go. */
static inline void back_in(js_vm_t *vm, val_t *fp, uint32_t at)
{
    js_code_t *code = (js_code_t *)(void *)cell(vm, fp[F_CODE]);
    vm->fp = fp;
    vm->code = code;
    vm->pc = code->byte + at;
    vm->local = fp - code->locals;
    vm->limit = (char *)(vm->local - code->stack);
    if (vm->limit < vm->free) {
        vm->step = STEP_ROOM;
        vm->wanted = 0;
    }
}

bool js_replace(js_vm_t *vm, val_t *at, unsigned library, val_t with)
{
    val_t f = (val_t)library << 8 | V_LIBRARY;
    size_t distance = (size_t)(at - vm->sp);
    if (!ready(vm, f, 5))
        return false;
    if (distance > 0x3fff)
        return js_dead(vm, "out of memory");
    vm->sp -= 5;
    vm->sp[4] = V_UNDEFINED;
    vm->sp[3] = f;
    vm->sp[2] = *at;
    vm->sp[1] = with;
    vm->sp[0] = from_int(vm->in_call); /* for when it comes back to a call */
    enter(vm, 3, (uint32_t)distance, DO_REPLACE, place(vm));
    vm->in_call = 0;
    vm->step = STEP_CALLED;
    return false;
}

typedef enum { WENT_ON, CALL_AGAIN, ALL_DONE } went_t;

static inline uint32_t two(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8;
}

/* Goes back to the caller with what the function returns. */
static went_t leave(js_vm_t *vm, val_t v)
{
    val_t *fp = vm->fp, *to = js_caller(vm, fp);
    uint32_t word = (uint32_t)to_int(fp[F_COUNT]), action = (uint32_t)to_int(fp[F_PREV]) & 15;
    uint32_t count = word & 0xffff, resume = (uint32_t)to_int(fp[F_PC]);
    val_t *sp = fp + F_ARGS + count + 2;
    went_t went = WENT_ON;
    if (action == DO_NEW) {
        v = is_thing(vm, v) ? v : sp[-1];
        sp += word >> 16;
        if (!v) {
            js_throw(vm, E_NO_THIS, V_NONE);
            return WENT_ON;
        }
    }
    if (!to) {
        vm->fp = to;
        vm->sp = sp;
        vm->root[ROOT_RESULT] = v;
        return ALL_DONE;
    }
    if (action == DO_REPLACE) {
        sp[word >> 16] = v;
        vm->in_call = to_int(fp[F_ARGS]);
        went = vm->in_call ? CALL_AGAIN : WENT_ON;
    } else if (action != DO_DROP)
        *--sp = v;
    vm->sp = sp;
    back_in(vm, to, resume);
    return went;
}

/* Finds the last try for what was thrown. False when nobody catches it. */
static bool caught(js_vm_t *vm)
{
    if (!vm->handler)
        return false;
    val_t *h = vm->top - vm->handler, *fp = vm->fp;
    while (fp < h)
        fp = js_caller(vm, fp);
    fp[F_SCOPE] = h[0];
    vm->handler -= (uint32_t)to_int(h[1]);
    vm->step = STEP_ON;
    back_in(vm, fp, (uint32_t)to_int(h[2]));
    h += 2;
    *h = vm->root[ROOT_THROWN];
    vm->root[ROOT_THROWN] = V_UNDEFINED;
    vm->sp = h;
    vm->in_call = 0;
    return true;
}

#ifdef JS_STRESS
enum { MOST_TRIES = 50 };
#else
enum { MOST_TRIES = 2 };
#endif

bool js_make_room(js_vm_t *vm)
{
    uint32_t pc = place(vm), sp = (uint32_t)(vm->top - vm->sp), wanted = vm->wanted;
    bool same = vm->failed_pc == pc && vm->failed_sp == sp && vm->failed_steps == vm->steps &&
                vm->failed_turn == vm->turn;
    vm->failed = same ? vm->failed + 1 : 0;
    vm->step = STEP_ON;
    js_collect(vm, vm->failed);
    uint32_t room = (uint32_t)(vm->limit - vm->free);
    /* With little room the next collection would come soon, so code goes as well. */
    if (!vm->failed && (room < wanted || room < vm->size / 8)) {
        js_collect(vm, true);
        room = (uint32_t)(vm->limit - vm->free);
    }
    /* A collection goes over everything that lives, so it counts as so many steps. */
    vm->charge += 1 + (int32_t)((vm->size - room) / 256);
    if (room < wanted || room < vm->size / 64 || vm->failed > MOST_TRIES)
        return js_dead(vm, "out of memory");
    vm->failed_pc = pc;
    vm->failed_sp = sp;
    vm->failed_steps = vm->steps;
    vm->failed_turn = vm->turn;
    return true;
}

/* What a class or function gives to the objects that it makes. */
static bool proto_for_new(js_vm_t *vm, val_t target, val_t *proto)
{
    js_found_t found = {V_NONE, 0};
    js_lookup(vm, target, NAME(A_prototype), &found);
    *proto = is_object(vm, found.value) ? found.value : js_builtin(vm, B_OBJECT_PROTO);
    return !vm->step && *proto;
}

/* Puts the values of an array in the place of it on the stack. */
static bool expand(js_vm_t *vm, uint32_t *count)
{
    const uint32_t *array = cell(vm, *vm->sp);
    uint32_t n = (uint32_t)to_int(array[ARRAY_LENGTH]);
    if (n > 0x7fff || 4 * n > vm->size / 4)
        return js_throw(vm, E_ARGUMENTS, V_NONE);
    /* What a native does with them may need some words below. */
    if ((size_t)((char *)vm->sp - vm->free) < 4 * n + 64) {
        vm->step = STEP_ROOM;
        vm->wanted = 4 * n + 64;
        return false;
    }
    vm->sp++;
    for (uint32_t i = 0; i < n; i++) {
        val_t v = js_item(vm, array, i);
        *--vm->sp = v ? v : V_UNDEFINED;
    }
    if (vm->limit > (char *)(vm->sp - 8))
        vm->limit = (char *)(vm->sp - 8);
    *count += n;
    return true;
}

static bool is_array(const js_vm_t *vm, val_t v)
{
    return is_kind(vm, v, C_ARRAY) || is_kind(vm, v, C_ARGUMENTS);
}

/* f.call(o, ...), f.apply(o, all) and $call(f, o, ...) become the call that they stand for. */
static bool unwrap(js_vm_t *vm, unsigned id, uint32_t *count)
{
    val_t *sp = vm->sp;
    uint32_t n = *count;
    if (id == FN_apply) { /* f apply o all -> o f all* */
        val_t f = sp[n + 1], o = n ? sp[n - 1] : V_UNDEFINED, all = n > 1 ? sp[n - 2] : V_UNDEFINED;
        if (!is_nullish(all) && !is_array(vm, all))
            return is_thing(vm, all) ? js_replace(vm, &sp[n - 2], LIB_list, V_UNDEFINED)
                                     : js_throw(vm, E_NOT_OBJECT, all);
        val_t *at = &sp[n + 1];
        if (is_nullish(all)) {
            at[0] = o;
            at[-1] = f;
            vm->sp = at - 1;
            *count = 0;
            return true;
        }
        /* The array stays where it is until there is room for what it holds. */
        uint32_t values = 0;
        vm->sp = &sp[n - 2];
        if (!expand(vm, &values)) {
            vm->sp = sp;
            return false;
        }
        *count = values;
        /* The values stand one place too low, as the array and `this` had one each. */
        for (val_t *v = &sp[n - 2], *end = vm->sp; v >= end; v--)
            v[1] = *v;
        vm->sp++;
        at[0] = o;
        at[-1] = f;
        return true;
    }
    if (id == FN_call) { /* f call o a* -> o f a* */
        sp[n] = sp[n + 1];
        sp[n + 1] = n ? sp[n - 1] : V_UNDEFINED;
        if (!n)
            return true;
        for (uint32_t i = n - 1; i; i--)
            sp[i] = sp[i - 1];
        vm->sp++;
        *count = n - 1;
        return true;
    }
    /* x $call f o a* -> o f a* */
    sp[n + 1] = sp[n - 2];
    sp[n] = sp[n - 1];
    for (uint32_t i = n - 1; i > 1; i--)
        sp[i] = sp[i - 2];
    vm->sp += 2;
    *count = n - 2;
    return true;
}

/* Whether `this` is what a function in C works on, or can become that. */
static bool fits(js_vm_t *vm, unsigned flags, val_t *this)
{
    if (flags >= THIS_KIND)
        return is_kind(vm, *this, flags / THIS_KIND) || js_throw(vm, E_NOT_THIS, *this);
    if (!(flags & THIS_ARRAY))
        return is_nullish(*this) ? js_throw(vm, E_NOT_THIS, *this) : js_to_string(vm, this);
    if (flags & THIS_TEXT && is_string(vm, *this)) /* js_replace put the result there. */
        return true;
    if (!is_array(vm, *this)) { /* What is only like an array is copied first. */
        if (is_thing(vm, *this) && !(flags & THIS_CHANGES))
            return js_replace(vm, this, LIB_list, V_UNDEFINED);
        if (!is_thing(vm, *this) || this[-1] != NATIVE(FN_push))
            return js_throw(vm, E_NOT_THIS, *this);
        this[-1] = (val_t)LIB_push_on << 8 | V_LIBRARY; /* as jQuery does, see become() */
        return false;
    }
    return !(flags & THIS_CHANGES && *cell(vm, *this) & HEAD_BIT) ||
           js_throw(vm, E_NOT_EXTENSIBLE, V_UNDEFINED);
}

static bool not_callable(js_vm_t *vm, val_t f, bool new)
{
    return js_throw(vm, new ? E_NOT_CONSTRUCTOR : E_NOT_FUNCTION, f);
}

/* Calls the function above the `count` arguments on the stack. This is the one thing that collects
 * in the middle of a step, as the arguments may not be what stands in the code any more. `target`:
 * 1 when new.target is above `this`. */
static bool call(js_vm_t *vm, uint32_t count, unsigned action, uint32_t target, uint32_t size)
{
    for (;;) {
        val_t *sp = vm->sp, f = sp[count], to = target ? sp[count + 2] : f, proto;
        const bool new = action == DO_NEW;
        int id = (f & 0xff) == V_NATIVE ? (int)(f >> 8 & NATIVE_ID)
                 : is_kind(vm, f, C_BUILTIN)
                     ? js_builtin_call((unsigned)to_int(cell(vm, f)[BUILTIN_ID]))
                     : -1;
        bool well = true;
        vm->in_call = (int32_t)(1 | target << 1 | action << 2 | size << 5 | count << 8);
        if (id >= 0) {
            if (new && !(js_natives[id].flags & NATIVE_NEW))
                well = not_callable(vm, f, new);
            else if (!new && js_natives[id].flags &NATIVE_ONLY_NEW)
                well = js_throw(vm, E_NEEDS_NEW, NAME(js_natives[id].name));
            else if (id <= FN_invoke) {
                well = unwrap(vm, (unsigned)id, &count);
                if (well && action == DO_PUSH && !target && call_closure(vm, count, size)) {
                    vm->in_call = 0;
                    return true;
                }
                if (well)
                    continue;
            } else {
                if (new)
                    well = proto_for_new(vm, to, &proto);
                vm->root[ROOT_TARGET] = new ? to : V_UNDEFINED;
                val_t v = well ? js_native(vm, (unsigned)id, sp + count - 1, (int)count) : V_NONE;
                if (v) {
                    if (new && to != f &&is_object(vm, v) && !is_kind(vm, v, C_NODE))
                        cell(vm, v)[O_PROTO] = proto;
                    vm->sp = sp + count + 2 + target;
                    if (action != DO_DROP)
                        *--vm->sp = v;
                    vm->pc += size;
                    vm->in_call = 0;
                    js_set_limit(vm);
                    return true;
                }
                well = false;
            }
        } else if (!js_callable(vm, f))
            well = not_callable(vm, f, new);
        else {
            const js_info_t *info = NULL;
            if (is_cell(f))
                info = (const js_info_t *)(const void *)cell(vm, cell(vm, f)[FUNCTION_INFO]);
            if (new && !info) /* `this` is there when a function in C left it to this one. */
                well = is_object(vm, sp[count + 1]) || not_callable(vm, f, new);
            else if (new && !js_makes(info))
                well = not_callable(vm, f, new);
            else if (!new && info && info->more &INFO_CLASS)
                well = js_throw(vm, E_NEEDS_NEW, NAME(info->name));
            else if (new && info->more &INFO_DERIVED)
                sp[count + 1] = V_NONE; /* until super() */
            else if (new) {
                well = proto_for_new(vm, to, &proto);
                val_t this = well ? js_object(vm, C_OBJECT, O_WORDS, proto) : V_NONE;
                if (this)
                    sp[count + 1] = this;
                well = this;
            }
            if (well && ready(vm, f, 0)) {
                vm->in_call = 0;
                enter(vm, count, target, action, place(vm) + size);
                return true;
            }
        }
        /* A function in C can leave it to one of the library: see become() in js_lib.c. */
        if (vm->step == STEP_ON && sp[count] != f) {
            if (new)
                cell(vm, sp[count + 1])[O_PROTO] = proto;
        } else if (vm->step != STEP_ROOM || !js_make_room(vm))
            return false;
    }
}

/* Calls a function of the library with what stands on the stack from `sp` on: undefined, a place
 * for the function, then `count` arguments. */
static bool call_library(js_vm_t *vm, unsigned id, uint32_t count, unsigned action, uint32_t size)
{
    vm->sp[count] = (val_t)id << 8 | V_LIBRARY;
    return call(vm, count, action, 0, size);
}

/* --- Properties --- */

/* The step is over: `n` values go, and v comes. */
static bool done(js_vm_t *vm, uint32_t n, val_t v, uint32_t size)
{
    vm->sp += n;
    if (v)
        *--vm->sp = v;
    vm->pc += size;
    return true;
}

static val_t pair_part(const js_vm_t *vm, val_t pair, unsigned part)
{
    return is_cell(pair) ? cell(vm, pair)[part] : pair; /* A function in C does both. */
}

/* Puts what a property of `this` holds on the stack in the place of `n` values. */
static bool give(js_vm_t *vm, const js_found_t *found, val_t this, uint32_t n, uint32_t size)
{
    if (!(found->flags & KEY_PAIR))
        return done(vm, n, found->value ? found->value : V_UNDEFINED, size);
    val_t f = pair_part(vm, found->value, PAIR_GET);
    if (!f)
        return done(vm, n, V_UNDEFINED, size);
    if ((f & 0xff) == V_NATIVE) {
        vm->sp -= 2;
        vm->sp[1] = this;
        vm->sp[0] = f;
        val_t v = js_native(vm, f >> 8, vm->sp - 1, 0);
        vm->sp += 2;
        return v && done(vm, n, v, size);
    }
    if (!js_callable(vm, f))
        return not_callable(vm, f, false);
    if (!ready(vm, f, 2))
        return false;
    vm->sp += n;
    *--vm->sp = this;
    *--vm->sp = f;
    enter(vm, 0, 0, DO_PUSH, place(vm) + size);
    return true;
}

static bool no_properties(js_vm_t *vm, val_t of, val_t key)
{
    return js_throw(vm, of == V_NULL ? E_READ_NULL : E_READ_UNDEFINED, key);
}

static bool get(js_vm_t *vm, val_t of, val_t key, uint32_t n, uint32_t size)
{
    js_found_t found = {V_NONE, 0};
    if (is_nullish(of) || !of)
        return no_properties(vm, of, (key & 7) == V_NAME ? key : from_int((int32_t)(key >> 8)));
    if (!js_lookup(vm, of, key, &found) && vm->step)
        return false;
    return give(vm, &found, of, n, size);
}

/* A value that cannot be set. Only strict code hears of it. */
static bool refused(js_vm_t *vm, val_t key, uint32_t n, val_t left, uint32_t size)
{
    if (is_strict(vm))
        return js_throw(vm, E_READ_ONLY,
                        (key & 7) == V_NAME ? key & ~KEY_FLAGS : from_int((int32_t)(key >> 8)));
    return done(vm, n, left, size);
}

static bool set_length(js_vm_t *vm, val_t of, val_t v)
{
    double x;
    if (is_int(v))
        x = to_int(v);
    else if (is_kind(vm, v, C_NUMBER))
        x = js_double(vm, v);
    else
        x = -1;
    if (x < 0 || x != floor(x) || x >= 1 << 30)
        return js_throw(vm, E_LENGTH, V_NONE);
    return js_set_length(vm, of, (uint32_t)x);
}

/* of[key] = v. Then `n` values go from the stack, and `left` comes, if it is a value. */
static bool set(js_vm_t *vm, val_t of, val_t key, val_t v, uint32_t n, val_t left, uint32_t size)
{
    js_found_t found = {V_NONE, 0};
    if (is_nullish(of) || !of)
        return js_throw(vm, E_SET_OF, of);
    uint32_t *p = is_object(vm, of) ? cell(vm, of) : NULL;
    if (p) {
        val_t *at = js_find_own(vm, p, key);
        unsigned kind = kind_of(p);
        if (at && !(*at & (KEY_CONST | KEY_PAIR)) && !(*p & HEAD_BIT) && at[1]) {
            at[1] = v;
            return done(vm, n, left, size);
        }
        if (!at && (kind == C_ARRAY || kind == C_ARGUMENTS) && !(*p & HEAD_BIT)) {
            if ((key & 0xff) == V_INDEX)
                return js_array_set(vm, of, key >> 8, v) && done(vm, n, left, size);
            if (key == NAME(A_length))
                return set_length(vm, of, v) && done(vm, n, left, size);
        }
    }
    bool there = js_lookup(vm, of, key, &found);
    if (vm->step)
        return false;
    if (there && found.flags & KEY_PAIR) {
        val_t f = pair_part(vm, found.value, PAIR_SET);
        if (!f || (!is_cell(f) && found.flags & KEY_CONST)) /* one of a builtin */
            return refused(vm, key, n, left, size);
        if ((f & 0xff) == V_NATIVE) {
            /* What a node gets is text, and making that can take a function of the script. */
            if (is_object(vm, v) && !is_kind(vm, of, C_OBJECT) && f != NATIVE(FN_proto) &&
                !js_to_string(vm, vm->sp))
                return false;
            vm->sp -= 3;
            vm->sp[2] = of;
            vm->sp[1] = f;
            vm->sp[0] = v;
            val_t well = js_native(vm, f >> 8, vm->sp, 1);
            vm->sp += 3;
            return well && done(vm, n, left, size);
        }
        if (!js_callable(vm, f))
            return not_callable(vm, f, false);
        if (!ready(vm, f, 4))
            return false;
        vm->sp += n;
        if (left)
            *--vm->sp = left;
        *--vm->sp = of;
        *--vm->sp = f;
        *--vm->sp = v;
        enter(vm, 1, 0, DO_DROP, place(vm) + size);
        return true;
    }
    if (!p || *p & HEAD_BIT || (there && found.flags & KEY_CONST))
        return refused(vm, key, n, left, size);
    /* An own one keeps what is special about it, as the prototype of a function does. */
    js_found_t own;
    bool mine = there && js_own(vm, of, key, &own);
    if (vm->step || !js_define(vm, of, key, v, mine ? own.flags : 0))
        return false;
    return done(vm, n, left, size);
}

static bool remove_property(js_vm_t *vm, val_t of, val_t key, uint32_t n, uint32_t size)
{
    bool gone = true;
    if (is_nullish(of))
        return js_throw(vm, E_NO_OBJECT, of);
    if (is_object(vm, of))
        gone = !(*cell(vm, of) & HEAD_BIT) && js_delete(vm, of, key);
    if (vm->step)
        return false;
    if (!gone && is_strict(vm))
        return js_throw(vm, E_DELETE, (key & 7) == V_NAME ? key : from_int((int32_t)(key >> 8)));
    return done(vm, n, BOOL(gone), size);
}

/* A function that gets a place in an object knows that place, for super, and its name. */
static void settle(js_vm_t *vm, val_t f, val_t home, val_t key)
{
    if (!is_kind(vm, f, C_FUNCTION))
        return;
    uint32_t *p = cell(vm, f);
    js_info_t *info = (js_info_t *)(void *)cell(vm, p[FUNCTION_INFO]);
    p[FUNCTION_HOME] = home;
    if (info->name == NAME_EMPTY && is_name(key) && !is_symbol(key))
        info->name = (uint16_t)name_id(key);
}

/* A method, or half of a pair that reads and sets. */
static bool define_method(js_vm_t *vm, val_t of, val_t key, val_t f, unsigned what, unsigned flags)
{
    if (what != JS_GET && what != JS_SET)
        return js_define(vm, of, key, f, flags);
    val_t *at = js_find_own(vm, cell(vm, of), key), pair = V_NONE;
    if (at && *at & KEY_PAIR && is_cell(at[1]))
        pair = at[1];
    else {
        pair = js_object(vm, C_PAIR, PAIR_WORDS, V_NONE);
        if (!pair || !js_define(vm, of, key, pair, flags | KEY_PAIR))
            return false;
    }
    cell(vm, pair)[what == JS_GET ? PAIR_GET : PAIR_SET] = f;
    return true;
}

/* {...v} without calling anything. False without a step when it would have to. */
static bool copy_plain(js_vm_t *vm, val_t to, val_t from)
{
    const uint32_t *p = cell(vm, from);
    if (kind_of(p) != C_OBJECT)
        return false;
    uint32_t n = props_of(p);
    for (uint32_t i = 0; i < n; i++)
        if (cell(vm, p[O_PROPS])[1 + 2 * i] & KEY_PAIR)
            return false;
    for (uint32_t i = 0; i < n; i++) {
        const val_t *at = cell(vm, p[O_PROPS]) + 1 + 2 * i;
        if (at[1] && !(*at & KEY_HIDDEN) && !js_is_private(vm, *at) &&
            !js_define(vm, to, *at & ~KEY_FLAGS, at[1], 0))
            return false;
    }
    return true;
}

/* --- Variables of scripts --- */

static val_t *lexical(const js_vm_t *vm, val_t name)
{
    return js_find_own(vm, cell(vm, vm->root[ROOT_LEXICAL]), name);
}

static bool too_early(js_vm_t *vm, val_t name)
{
    return js_throw(vm, E_EARLY, name ? name : NAME('?'));
}

static bool get_global(js_vm_t *vm, val_t name, bool ask)
{
    const uint32_t size = 5;
    val_t *at = lexical(vm, name);
    if (at)
        return at[1] ? done(vm, 0, at[1], size) : too_early(vm, name);
    js_found_t found;
    if (js_lookup(vm, vm->root[ROOT_GLOBAL], name, &found))
        return give(vm, &found, vm->root[ROOT_GLOBAL], 0, size);
    if (vm->step)
        return false;
    return ask ? done(vm, 0, V_UNDEFINED, size) : js_throw(vm, E_NOT_DEFINED, name);
}

static bool set_global(js_vm_t *vm, val_t name, bool strict)
{
    val_t *at = lexical(vm, name), global = vm->root[ROOT_GLOBAL], v = *vm->sp;
    const uint32_t size = 5;
    if (at) {
        if (!at[1])
            return too_early(vm, name);
        if (*at & KEY_CONST)
            return js_throw(vm, E_CONSTANT, V_NONE);
        at[1] = v;
        vm->pc += size;
        return true;
    }
    js_found_t found;
    if (strict && !js_lookup(vm, global, name, &found))
        return js_throw(vm, E_NOT_DEFINED, name);
    return set(vm, global, name, v, 1, v, size);
}

static bool make_lexical(js_vm_t *vm, val_t name, bool constant)
{
    if (lexical(vm, name))
        return js_throw(vm, E_DECLARED, name);
    return js_define(vm, vm->root[ROOT_LEXICAL], name, V_NONE, constant ? KEY_CONST : 0);
}

/* --- Sums --- */

static val_t from_bits(js_vm_t *vm, int32_t n)
{
    val_t v = from_int(n);
    return to_int(v) == n ? v : js_number(vm, n);
}

/* +, for what is not two whole numbers. */
static bool add(js_vm_t *vm)
{
    val_t *sp = vm->sp;
    double x, y;
    if (!js_simple(vm, &sp[1], HINT_DEFAULT) || !js_simple(vm, &sp[0], HINT_DEFAULT))
        return false;
    val_t v;
    if (is_string(vm, sp[1]) || is_string(vm, sp[0])) {
        if ((!is_string(vm, sp[1]) && !js_to_string(vm, &sp[1])) ||
            (!is_string(vm, sp[0]) && !js_to_string(vm, &sp[0])))
            return false;
        v = js_concat(vm, sp[1], sp[0]);
    } else {
        if (!js_to_number(vm, &sp[1], &x) || !js_to_number(vm, &sp[0], &y))
            return false;
        v = js_number(vm, x + y);
    }
    return v && done(vm, 2, v, 1);
}

double js_power(double x, double y)
{
    return isnan(y) || (fabs(x) == 1 && isinf(y)) ? (double)NAN : pow(x, y);
}

/* The sums of two numbers, for what the machine does not do itself. */
static bool sum(js_vm_t *vm, unsigned op)
{
    val_t *sp = vm->sp, v;
    double x, y;
    if (!js_to_number(vm, &sp[1], &x) || !js_to_number(vm, &sp[0], &y))
        return false;
    switch (op) {
    case OP_BIT_OR:
        v = from_bits(vm, js_bits(x) | js_bits(y));
        break;
    case OP_XOR:
        v = from_bits(vm, js_bits(x) ^ js_bits(y));
        break;
    case OP_BIT_AND:
        v = from_bits(vm, js_bits(x) & js_bits(y));
        break;
    case OP_LEFT:
        v = from_bits(vm, (int32_t)((uint32_t)js_bits(x) << (js_bits(y) & 31)));
        break;
    case OP_RIGHT:
        v = from_bits(vm, js_bits(x) >> (js_bits(y) & 31));
        break;
    case OP_RIGHT_ZERO:
        v = js_number(vm, (uint32_t)js_bits(x) >> (js_bits(y) & 31));
        break;
    case OP_SUB:
        v = js_number(vm, x - y);
        break;
    case OP_MUL:
        v = js_number(vm, x * y);
        break;
    case OP_DIV:
        v = js_number(vm, x / y);
        break;
    case OP_MOD:
        v = js_number(vm, isinf(y) && isfinite(x) ? x : fmod(x, y));
        break;
    default:
        v = js_number(vm, js_power(x, y));
    }
    return v && done(vm, 2, v, 1);
}

/* <, >, <= and >= */
static bool less(js_vm_t *vm, unsigned op)
{
    val_t *sp = vm->sp;
    double x, y;
    bool is;
    if (!js_simple(vm, &sp[1], HINT_NUMBER) || !js_simple(vm, &sp[0], HINT_NUMBER))
        return false;
    if (is_string(vm, sp[1]) && is_string(vm, sp[0])) {
        if (!js_flat(vm, &sp[1]) || !js_flat(vm, &sp[0]))
            return false;
        js_text_t a = js_text(vm, sp[1]), b = js_text(vm, sp[0]);
        x = js_compare(&a, &b);
        y = 0;
    } else if (!js_to_number(vm, &sp[1], &x) || !js_to_number(vm, &sp[0], &y))
        return false;
    is = op == OP_LESS ? x < y : op == OP_MORE ? x > y : op == OP_LESS_EQUAL ? x <= y : x >= y;
    return done(vm, 2, BOOL(is), 1);
}

/* ==, which turns the two into the same kind of value first. */
static bool equal(js_vm_t *vm, bool want)
{
    val_t *sp = vm->sp;
    bool same = false;
    for (;;) {
        val_t a = sp[1], b = sp[0];
        bool number = is_number(vm, a), number_b = is_number(vm, b);
        bool string = is_string(vm, a), string_b = is_string(vm, b);
        bool thing = is_thing(vm, a), thing_b = is_thing(vm, b);
        if (is_nullish(a) || is_nullish(b)) {
            same = is_nullish(a) && is_nullish(b);
            break;
        }
        if ((number && number_b) || (string && string_b) || (thing && thing_b) || is_symbol(a) ||
            is_symbol(b) || a == b) {
            if (!js_same(vm, &sp[1], &sp[0], &same))
                return false;
            break;
        }
        if (thing || thing_b) {
            if (!js_simple(vm, thing ? &sp[1] : &sp[0], HINT_DEFAULT))
                return false;
            continue;
        }
        double x, y; /* What is left are numbers, strings and truths. */
        if (!js_to_number(vm, &sp[1], &x) || !js_to_number(vm, &sp[0], &y))
            return false;
        same = x == y;
        break;
    }
    return done(vm, 2, BOOL(same == want), 1);
}

/* --- Loops over values --- */

/* A loop keeps three words: what it goes over, a function `next` or V_NONE when it needs none, and
 * where it is or, with a function, whether that was all. */

static bool no_iterator(js_vm_t *vm, val_t v)
{
    return js_throw(vm, E_NOT_ITERABLE, v);
}

/* What makes the iterator of a value. */
static bool iterator_of(js_vm_t *vm, val_t v, val_t *f)
{
    js_found_t found = {V_NONE, 0};
    if (!is_nullish(v))
        js_lookup(vm, v, NAME(A_symbol_iterator) | V_SYMBOL, &found);
    *f = found.value;
    if (vm->step)
        return false;
    return (!(found.flags & KEY_PAIR) && js_callable(vm, *f)) || no_iterator(vm, v);
}

static bool is_plain(const js_vm_t *vm, val_t v, val_t f)
{
    return (f == NATIVE(FN_array_values) && is_array(vm, v)) ||
           (f == NATIVE(FN_string_values) && is_string(vm, v));
}

/* The value at *at of an array or string, and *at behind it. V_NONE at the end, or with a step. */
static val_t plain_next(js_vm_t *vm, val_t of, val_t *at)
{
    uint32_t i = (uint32_t)to_int(*at), n = 1;
    val_t v;
    if (is_string(vm, of)) {
        js_text_t t = js_text(vm, of);
        if (i >= t.n)
            return V_NONE;
        const char *p = t.p + i;
        js_letter_at(&p);
        n = (uint32_t)(p - t.p) - i;
        v = js_string(vm, t.p + i, n < t.n - i ? n : t.n - i);
    } else {
        const uint32_t *p = cell(vm, of);
        if (i >= (uint32_t)to_int(p[ARRAY_LENGTH]))
            return V_NONE;
        v = js_item(vm, p, i);
        v = v ? v : V_UNDEFINED;
    }
    if (v)
        *at = from_int((int32_t)(i + n));
    return v;
}

static bool iterate(js_vm_t *vm)
{
    val_t *sp = vm->sp, v = *sp, f;
    if (!iterator_of(vm, v, &f))
        return false;
    if (is_plain(vm, v, f)) {
        if (!js_flat(vm, sp))
            return false;
        vm->sp -= 2;
        vm->sp[1] = V_NONE;
        vm->sp[0] = from_int(0);
        vm->pc += 2; /* without OP_ITERATOR */
        return true;
    }
    *--vm->sp = f;
    return call(vm, 0, DO_PUSH, 0, 1);
}

static bool iterator(js_vm_t *vm)
{
    js_found_t found = {V_NONE, 0};
    val_t i = *vm->sp;
    if (!is_object(vm, i))
        return no_iterator(vm, i);
    js_lookup(vm, i, NAME(A_next), &found);
    if (vm->step)
        return false;
    *--vm->sp = found.value ? found.value : V_UNDEFINED;
    *--vm->sp = V_FALSE;
    vm->pc++;
    return true;
}

/* NEXT with a jump, PULL without. Each is followed by the step that takes apart what a function
 * returned. */
static bool next_value(js_vm_t *vm, bool pull)
{
    val_t *sp = vm->sp, v;
    const uint32_t size = pull ? 1 : 3;
    if (sp[0] == V_TRUE)
        v = V_NONE;
    else if (!sp[1])
        v = plain_next(vm, sp[2], &sp[0]);
    else if (sp[1] == NATIVE(FN_next) && is_kind(vm, sp[2], C_CURSOR))
        v = js_cursor_next(vm, cell(vm, sp[2]));
    else {
        vm->sp -= 2;
        vm->sp[1] = sp[2];
        vm->sp[0] = sp[1];
        return call(vm, 0, DO_PUSH, 0, size);
    }
    if (vm->step)
        return false;
    if (v || pull)
        return done(vm, 0, v ? v : V_UNDEFINED, 2 * size);
    vm->pc += 2 * size; /* The jump is the one of the second step. */
    vm->jump = true;
    return true;
}

/* What `next` returned. */
static bool next_result(js_vm_t *vm, bool pull)
{
    js_found_t all = {V_NONE, 0}, value = {V_NONE, 0};
    val_t *sp = vm->sp;
    if (!is_thing(vm, *sp))
        return js_throw(vm, E_NOT_OBJECT, *sp);
    js_lookup(vm, *sp, NAME(A_done), &all);
    if (!vm->step)
        js_lookup(vm, *sp, NAME(A_value), &value);
    if (vm->step)
        return false;
    if ((all.flags | value.flags) & KEY_PAIR)
        return js_replace(vm, sp, LIB_result, V_UNDEFINED);
    bool end = js_truth(vm, all.value);
    vm->pc += pull ? 1 : 3;
    if (end)
        sp[1] = V_TRUE;
    if (end && !pull) {
        sp[3] = *sp; /* for yield* */
        vm->sp++;
        vm->jump = true;
    } else
        *sp = end || !value.value ? V_UNDEFINED : value.value;
    return true;
}

static bool gather(js_vm_t *vm)
{
    val_t *sp = vm->sp, v;
    if (sp[1] && sp[0] != V_TRUE) {
        sp[0] = V_TRUE;
        vm->sp -= 4;
        sp[-1] = V_UNDEFINED;
        sp[-3] = sp[2];
        sp[-4] = sp[1];
        return call_library(vm, LIB_gather, 2, DO_PUSH, 1);
    }
    val_t all = js_array(vm, 0), at = sp[0];
    if (!all)
        return false;
    while (!sp[1] && (v = plain_next(vm, sp[2], &at)))
        if (!js_append(vm, all, v))
            return false;
    if (vm->step)
        return false;
    sp[0] = at;
    return done(vm, 0, all, 1);
}

static bool close_iterator(js_vm_t *vm, uint32_t above)
{
    val_t *sp = vm->sp + above;
    js_found_t found = {V_NONE, 0};
    if (sp[1] && sp[0] != V_TRUE)
        js_lookup(vm, sp[2], NAME(A_return), &found);
    if (vm->step)
        return false;
    if (!js_callable(vm, found.value))
        return done(vm, 0, V_NONE, 2);
    sp[0] = V_TRUE;
    vm->sp -= 2;
    vm->sp[1] = sp[2];
    vm->sp[0] = found.value;
    return call(vm, 0, DO_DROP, 0, 2);
}

/* a v: everything in v goes to the end of a, when no function has to run for that. */
static bool spread(js_vm_t *vm)
{
    val_t *sp = vm->sp, f, v, at = from_int(0);
    if (!iterator_of(vm, sp[0], &f))
        return false;
    if (!is_plain(vm, sp[0], f)) {
        vm->pc += 3;
        return true;
    }
    if (!js_flat(vm, sp))
        return false;
    uint32_t old = (uint32_t)to_int(cell(vm, sp[1])[ARRAY_LENGTH]);
    while ((v = plain_next(vm, sp[0], &at)))
        if (!js_append(vm, sp[1], v))
            break;
    if (vm->step) {
        js_set_length(vm, sp[1], old);
        return false;
    }
    vm->charge += to_int(at) / 16;
    vm->jump = true;
    return done(vm, 1, V_NONE, 3);
}

static bool begin_keys(js_vm_t *vm)
{
    val_t of = *vm->sp, keys = is_nullish(of) ? js_array(vm, 0) : js_keys(vm, of, KEYS_ALL);
    if (!keys)
        return false;
    vm->sp[0] = keys;
    *--vm->sp = of;
    *--vm->sp = from_int(0);
    vm->pc++;
    return true;
}

static bool next_key(js_vm_t *vm)
{
    val_t *sp = vm->sp;
    const uint32_t *keys = cell(vm, sp[2]);
    for (uint32_t i = (uint32_t)to_int(sp[0]); i < (uint32_t)to_int(keys[ARRAY_LENGTH]); i++) {
        js_found_t found;
        val_t v = js_item(vm, keys, i), key = js_key(vm, v);
        if (!key)
            return false;
        bool there = js_lookup(vm, sp[1], key, &found); /* The loop can delete what is to come. */
        if (vm->step)
            return false;
        if (there) {
            sp[0] = from_int((int32_t)i + 1);
            return done(vm, 0, v, 3);
        }
    }
    vm->jump = true;
    vm->pc += 3;
    return true;
}

/* --- Functions and classes --- */

static val_t constant(const js_vm_t *vm, uint32_t i)
{
    return cell(vm, js_frame_info(vm, vm->fp)->constants)[1 + i];
}

/* A regular expression in the code. Its program is made once. */
static bool make_regex(js_vm_t *vm, uint32_t i)
{
    val_t v = constant(vm, i);
    if (is_string(vm, v)) {
        if (!(v = js_regex(vm, v, js_text(vm, constant(vm, i + 1)))))
            return false;
        cell(vm, js_frame_info(vm, vm->fp)->constants)[1 + i] = v;
    }
    if (!(v = js_copy_regex(vm, v)))
        return false;
    *--vm->sp = v;
    vm->pc += 3;
    return true;
}

static val_t *this_place(val_t *fp)
{
    return frame_function(fp) + 1;
}

static val_t new_target(val_t *fp)
{
    val_t *f = frame_function(fp);
    if (((uint32_t)to_int(fp[F_PREV]) & 15) != DO_NEW)
        return V_UNDEFINED;
    return (uint32_t)to_int(fp[F_COUNT]) & F_TARGET ? f[2] : *f;
}

static val_t closure(js_vm_t *vm, val_t info_cell)
{
    const js_info_t *info = (const js_info_t *)(const void *)cell(vm, info_cell);
    bool arrow = info->behind >> 24 & F_ARROW;
    val_t proto = js_builtin(vm, B_FUNCTION_PROTO), *fp = vm->fp, running = *frame_function(fp);
    val_t v =
        proto ? js_object(vm, C_FUNCTION, arrow ? ARROW_WORDS : FUNCTION_WORDS, proto) : proto;
    if (!v)
        return V_NONE;
    uint32_t *p = cell(vm, v);
    p[FUNCTION_INFO] = info_cell;
    p[FUNCTION_SCOPE] = fp[F_SCOPE];
    if (arrow) {
        p[FUNCTION_THIS] = *this_place(fp);
        if (is_kind(vm, running, C_FUNCTION))
            p[FUNCTION_HOME] = cell(vm, running)[FUNCTION_HOME];
    }
    return v;
}

static bool make_class(js_vm_t *vm, val_t info)
{
    val_t from = *vm->sp, up = js_builtin(vm, B_OBJECT_PROTO), f = closure(vm, info);
    if (!up || !f)
        return false;
    if (from == V_NULL)
        up = V_NONE;
    else if (from) {
        js_found_t found = {V_NONE, 0};
        if (!js_callable(vm, from))
            return js_throw(vm, E_EXTENDS, from);
        js_lookup(vm, from, NAME(A_prototype), &found);
        if (vm->step)
            return false;
        up = found.value == V_NULL ? V_NONE : found.value;
        if (up && !is_object(vm, up))
            return js_throw(vm, E_EXTENDS, from);
        cell(vm, f)[O_PROTO] = from;
    }
    val_t proto = js_object(vm, C_OBJECT, O_WORDS, up);
    if (!proto || !js_define(vm, proto, NAME(A_constructor), f, KEY_HIDDEN) ||
        !js_define(vm, f, NAME(A_prototype), proto, KEY_HIDDEN | KEY_CONST | KEY_FIXED))
        return false;
    cell(vm, f)[FUNCTION_HOME] = proto;
    vm->sp[0] = f;
    *--vm->sp = proto;
    vm->pc += 3;
    return true;
}

/* f o k m: what each new object of the class gets, for LIB_fields. */
static bool add_field(js_vm_t *vm)
{
    val_t *sp = vm->sp, key = NAME(A_symbol_fields) | V_SYMBOL;
    val_t *at = js_find_own(vm, cell(vm, sp[3]), key), list = at ? at[1] : js_array(vm, 2);
    if (!list || (!at && !js_define(vm, sp[3], key, list, KEY_HIDDEN)))
        return false;
    uint32_t n = (uint32_t)to_int(cell(vm, list)[ARRAY_LENGTH]);
    if (!js_array_set(vm, list, n, sp[1]) || !js_array_set(vm, list, n + 1, sp[0])) {
        js_set_length(vm, list, n);
        return false;
    }
    settle(vm, sp[0], sp[2], sp[1]);
    return done(vm, 2, V_NONE, 1);
}

static bool make_fields(js_vm_t *vm)
{
    val_t f = *frame_function(vm->fp), *this = this_place(vm->fp);
    const js_info_t *info = js_frame_info(vm, vm->fp);
    if (info->more & INFO_DERIVED) { /* super() just returned this. */
        if (*this && *this != *vm->sp)
            return js_throw(vm, E_NO_THIS, V_NONE);
        *this = *vm->sp;
    }
    const val_t *list = js_find_own(vm, cell(vm, f), NAME(A_symbol_fields) | V_SYMBOL);
    if (!list)
        return done(vm, 0, V_NONE, 1);
    vm->sp -= 4;
    vm->sp[3] = V_UNDEFINED;
    vm->sp[1] = *this;
    vm->sp[0] = list[1];
    return call_library(vm, LIB_fields, 2, DO_DROP, 1);
}

/* A call whose arguments are in an array on top of the stack. */
static bool call_with(js_vm_t *vm, unsigned action, uint32_t target)
{
    uint32_t count = 0;
    while (!expand(vm, &count))
        if (vm->step != STEP_ROOM || !js_make_room(vm))
            return false;
    return call(vm, count, action, target, 1);
}

static bool call_super(js_vm_t *vm, uint32_t count, bool array)
{
    val_t f = *frame_function(vm->fp), target = new_target(vm->fp);
    if (!is_kind(vm, f, C_FUNCTION) || target == V_UNDEFINED ||
        !(js_frame_info(vm, vm->fp)->more & INFO_DERIVED))
        return js_throw(vm, E_SUPER, V_NONE);
    val_t up = cell(vm, f)[O_PROTO];
    vm->sp -= 3;
    memmove(vm->sp, vm->sp + 3, 4 * count);
    vm->sp[count] = up ? up : V_NULL;
    vm->sp[count + 1] = V_UNDEFINED;
    vm->sp[count + 2] = target;
    return array ? call_with(vm, DO_NEW, 1) : call(vm, count, DO_NEW, 1, 2);
}

static bool instance_of(js_vm_t *vm)
{
    val_t *sp = vm->sp, v = sp[1], f = sp[0];
    js_found_t found = {V_NONE, 0};
    if (!is_thing(vm, f))
        return js_throw(vm, E_INSTANCEOF, V_NONE);
    if ((f & ((1 << REFLECT_SHIFT) - 1)) == NATIVE(FN_node)) /* HTMLInputElement and the like */
        return done(vm, 2, BOOL(is_kind(vm, v, C_NODE) && node_tag(vm, v) == f >> REFLECT_SHIFT),
                    1);
    if (js_lookup(vm, f, NAME(A_symbol_has_instance) | V_SYMBOL, &found)) {
        sp[1] = V_UNDEFINED;
        vm->sp -= 2;
        vm->sp[1] = v;
        vm->sp[0] = f;
        return call_library(vm, LIB_instance, 2, DO_PUSH, 1);
    }
    if (vm->step)
        return false;
    if (!js_callable(vm, f))
        return js_throw(vm, E_INSTANCEOF, V_NONE);
    js_lookup(vm, f, NAME(A_prototype), &found);
    if (vm->step)
        return false;
    bool is = false;
    for (val_t o = is_thing(vm, v) ? js_proto_of(vm, v) : V_NONE; o && !is;
         o = js_above(vm, cell(vm, o)))
        is = o == found.value;
    return !vm->step && done(vm, 2, BOOL(is), 1);
}

/* o k*: what o has but for these. */
static bool others(js_vm_t *vm, uint32_t n)
{
    val_t keys = js_array(vm, n);
    for (uint32_t i = n; keys && i--;)
        if (!js_append(vm, keys, vm->sp[i]))
            return false;
    if (!keys)
        return false;
    vm->sp += n;
    val_t of = *vm->sp;
    vm->sp[0] = V_UNDEFINED;
    vm->sp -= 3;
    vm->sp[1] = of;
    vm->sp[0] = keys;
    return call_library(vm, LIB_others, 2, DO_PUSH, 2);
}

static bool copy(js_vm_t *vm)
{
    val_t of = vm->sp[1], from = vm->sp[0];
    if ((!is_object(vm, from) && !is_string(vm, from)) ||
        (is_object(vm, from) && copy_plain(vm, of, from)))
        return done(vm, 1, V_NONE, 1);
    if (vm->step)
        return false;
    vm->sp[1] = V_UNDEFINED;
    vm->sp -= 2;
    vm->sp[1] = of;
    vm->sp[0] = from;
    return call_library(vm, LIB_copy, 2, DO_PUSH, 1);
}

static bool make_arguments(js_vm_t *vm, uint32_t slot)
{
    val_t *fp = vm->fp, *place_of = &vm->local[slot];
    if (!*place_of) {
        uint32_t n = (uint32_t)to_int(fp[F_COUNT]) & 0xffff;
        val_t proto = js_builtin(vm, B_OBJECT_PROTO);
        val_t v = proto ? js_object(vm, C_ARGUMENTS, ARRAY_WORDS, proto) : V_NONE;
        if (!v)
            return false;
        cell(vm, v)[ARRAY_LENGTH] = from_int(0);
        for (uint32_t i = 0; i < n; i++)
            if (!js_array_set(vm, v, i, fp[F_ARGS + n - 1 - i]))
                return false;
        *place_of = v;
    }
    return done(vm, 0, *place_of, 2);
}

static bool rest(js_vm_t *vm, uint32_t from)
{
    const val_t *fp = vm->fp;
    uint32_t n = (uint32_t)to_int(fp[F_COUNT]) & 0xffff;
    val_t v = js_array(vm, n > from ? n - from : 0);
    if (!v)
        return false;
    for (uint32_t i = from; i < n; i++)
        js_append(vm, v, fp[F_ARGS + n - 1 - i]);
    return done(vm, 0, v, 2);
}

static bool enter_scope(js_vm_t *vm, val_t names)
{
    uint32_t n = *cell(vm, names) >> 10;
    uint32_t *scope = js_cell(vm, C_SCOPE, SCOPE_SLOTS - 1 + n);
    if (!scope)
        return false;
    const js_variable_t *v = (const js_variable_t *)(const void *)(cell(vm, names) + 1);
    scope[SCOPE_OUTER] = vm->fp[F_SCOPE];
    scope[SCOPE_NAMES] = names;
    for (uint32_t i = 0; i < n; i++)
        scope[SCOPE_SLOTS + i] = v[i].flags & VARIABLE_LATE ? V_NONE : V_UNDEFINED;
    vm->fp[F_SCOPE] = from_cell(vm, scope);
    vm->pc += 3;
    return true;
}

static bool copy_scope(js_vm_t *vm)
{
    uint32_t n = *cell(vm, vm->fp[F_SCOPE]) >> 8, *new = js_cell(vm, C_SCOPE, n);
    if (!new)
        return false;
    memcpy(new + 1, cell(vm, vm->fp[F_SCOPE]) + 1, 4 * n);
    vm->fp[F_SCOPE] = from_cell(vm, new);
    vm->pc++;
    return true;
}

static bool in(js_vm_t *vm)
{
    val_t *sp = vm->sp, key;
    js_found_t found;
    if (!is_thing(vm, sp[0]))
        return js_throw(vm, E_IN, sp[0]);
    if (!js_to_key(vm, &sp[1], &key))
        return false;
    bool there = js_lookup(vm, sp[0], key, &found);
    return !vm->step && done(vm, 2, BOOL(there), 1);
}

/* --- Functions that stand still --- */

/* What is first on the stack of such a call, seen from its variables: the promise or the generator,
 * and below it the three words of the try around everything. */
enum { KEPT_OF = -1, KEPT_TRY = -4 };

static bool make_state(js_vm_t *vm)
{
    val_t proto = js_builtin(vm, B_PROMISE_PROTO), v;
    if (!proto || (js_frame_info(vm, vm->fp)->behind >> 24 & F_GENERATOR &&
                   !proto_for_new(vm, *frame_function(vm->fp), &proto)))
        return false;
    return (v = js_object(vm, C_STATE, STATE_WORDS, proto)) && done(vm, 0, v, 1);
}

/* v -> g: the library gives the promise its end, or a place among those that wait for v. */
static bool tell(js_vm_t *vm, unsigned how)
{
    val_t *sp = vm->sp -= 4;
    sp[0] = sp[4];
    sp[1] = from_int((int32_t)how);
    sp[2] = vm->local[KEPT_OF];
    sp[4] = V_UNDEFINED;
    return call_library(vm, how ? LIB_settle : LIB_await, 3, DO_PUSH, 2);
}

/* Moves the stack of the call below its top value into the block, for resume(). The arguments stay
 * behind, as what needs them comes before. */
static bool suspend(js_vm_t *vm)
{
    val_t *fp = vm->fp, *from = vm->sp + 1, *
    try
        = vm->local + KEPT_TRY;
    const uint32_t n = (uint32_t)(fp + F_ARGS - from);
    uint32_t *to = js_cell(vm, C_VALUES, n + 2);
    if (!to)
        return false;
    memcpy(to + 1, from, 4 * n);
    memcpy(to + 1 + n, frame_function(fp), 8);
    to += 1 + n - F_ARGS;
    to[F_CODE] = V_NONE; /* The function has it, or makes it again. */
    to[F_PC] = from_int((int32_t)place(vm));
    to[F_PREV] = from_int((int32_t)vm->handler - (int32_t)(vm->top - fp));
    cell(vm, vm->local[KEPT_OF])[STATE_KEPT] = from_cell(vm, to - 1 - n + F_ARGS);
    vm->handler = (uint32_t)(vm->top - try - to_int(try[1]));
    return true;
}

/* next(), throw() and return() of a generator, and what an await is over with. The call that stands
 * still goes on in the place of this one. */
FUNCTION(resume)
{
    unsigned how = (args[1] >> 8 & NATIVE_ID) - FN_resume;
    val_t of = args[2], v = args[0];
    if (how == FN_go_on - FN_resume) { /* the promise, its value, and 1 or 2 for an error */
        of = args[-1];
        how = (unsigned)to_int(args[-2]) - 1;
    }
    val_t kept = cell(vm, of)[STATE_KEPT];
    if (!kept && how != 1)
        return js_result(vm, how ? v : V_UNDEFINED, true);
    if (kept) {
        const uint32_t *from = cell(vm, kept), n = *from >> 8, in = (uint32_t)vm->in_call;
        if (!ready(vm, from[n - 1], 0))
            return V_NONE;
        js_code_t *code = code_of(vm, (js_info_t *)(void *)cell(vm, info_of(vm, from[n - 1])));
        const uint32_t pc = place(vm) + (in >> 5 & 7),
                       prev = vm->fp ? (uint32_t)(vm->top - vm->fp) : 0;
        val_t *fp = args + 3 - 2 - F_ARGS, *
        try
            = fp - code->locals + KEPT_TRY;
        memcpy(args + 3 - n, from + 1, 4 * n);
        cell(vm, of)[STATE_KEPT] = V_NONE;
        const uint32_t at = (uint32_t)to_int(fp[F_PC]), tries = (uint32_t)to_int(fp[F_PREV]);
        fp[F_CODE] = from_cell(vm, code);
        fp[F_PC] = from_int((int32_t)pc);
        fp[F_PREV] = from_int((int32_t)(prev << 4 | (in >> 2 & 7)));
        fp[F_COUNT] = from_int(0);
        try
            [1] = from_int((int32_t)(vm->top - try) - (int32_t)vm->handler);
        vm->handler = (uint32_t)(vm->top - fp) + tries;
        vm->sp = args + 3 - n;
        *--vm->sp = v;
        vm->in_call = 0;
        vm->step = STEP_CALLED;
        back_in(vm, fp, at);
        vm->pc += how ? 3 : two(vm->pc + 1);
    }
    if (how == 1) {
        vm->root[ROOT_THROWN] = v;
        vm->step = STEP_THROW;
    }
    return V_NONE;
}

/* --- The machine --- */

#pragma GCC pop_options

static inline uint32_t *scope_at(const js_vm_t *vm, const val_t *fp, uint32_t up)
{
    uint32_t *scope = cell(vm, fp[F_SCOPE]);
    while (up--)
        scope = cell(vm, scope[SCOPE_OUTER]);
    return scope + SCOPE_SLOTS;
}

/* The place of an own property without a getter, when it is where it was the last time. */
static inline val_t *at_hint(const js_vm_t *vm, val_t of, val_t key, uint32_t hint)
{
    const uint32_t *p;
    if (!is_cell(of) || kind_of(p = cell(vm, of)) < C_OBJECT || hint >= props_of(p))
        return NULL;
    val_t *at = cell(vm, p[O_PROPS]) + 1 + 2 * hint;
    return is_key(*at, key) && !(*at & KEY_PAIR) && at[1] ? at : NULL;
}

/* What a property holds, for the most frequent cases, and where it was for the next time. V_NONE
 * when get() has to look: for a getter, for what is not there, for what only some objects have. */
static val_t quick(js_vm_t *vm, val_t of, val_t key, uint8_t *hint)
{
    if (!is_object(vm, of)) {
        if (!is_string(vm, of) || key == NAME(A_length))
            return V_NONE;
        of = vm->root[ROOT_BUILTIN + B_STRING_PROTO];
    }
    for (uint32_t n = 1; of; of = js_above(vm, cell(vm, of)), n++) {
        vm->charge += !(n & 15);
        const uint32_t *p = cell(vm, of);
        const val_t *at = at_hint(vm, of, key, *hint);
        if (at)
            return at[1];
        if (props_of(p) && (at = js_find_own(vm, p, key))) {
            size_t i = (size_t)(at - cell(vm, p[O_PROPS]) - 1) / 2;
            *hint = (uint8_t)(i < 255 ? i : 255);
            return *at & KEY_PAIR ? V_NONE : at[1];
        }
        switch (kind_of(p)) {
        case C_OBJECT:
        case C_NODE:
            break;
        case C_ARRAY:
            if (key == NAME(A_length))
                return p[ARRAY_LENGTH];
            break;
        case C_BUILTIN: {
            uint32_t count;
            const js_fixed_t *table = js_fixed((unsigned)to_int(p[BUILTIN_ID]), &count), *f;
            f = *hint < count ? &table[*hint] : NULL;
            if (!f || NAME(f->name) != key) {
                if (!(f = js_find_fixed((unsigned)to_int(p[BUILTIN_ID]), key)))
                    break;
                *hint = (uint8_t)(f - table < 255 ? f - table : 255);
            }
            return f->flags & KEY_PAIR ? V_NONE : js_fixed_value(vm, f);
        }
        default:
            return V_NONE;
        }
    }
    return V_NONE;
}

val_t js_native(js_vm_t *vm, unsigned id, val_t *args, int count)
{
    const js_native_info_t *native = &js_natives[id & NATIVE_ID];
    args[-count] = args[-count - 1] = args[-count - 2] = V_UNDEFINED;
    if (native->flags >= THIS_TEXT && !fits(vm, native->flags, &args[2]))
        return V_NONE;
    return js_calls[native->call](vm, args, count);
}

/* The most frequent call of a function in C: without new, and it needs no room. False when it did
 * not work out, and then call() does all of it. */
static inline bool call_native(js_vm_t *vm, uint32_t count)
{
    val_t *sp = vm->sp, f = sp[count], v;
    if ((f & 0xff) != V_NATIVE || f >> 8 <= FN_invoke ||
        js_natives[f >> 8 & NATIVE_ID].flags & NATIVE_ONLY_NEW)
        return false;
    vm->in_call = (int32_t)(1 | DO_PUSH << 2 | 2 << 5 | count << 8);
    vm->root[ROOT_TARGET] = V_UNDEFINED;
    v = js_native(vm, f >> 8, sp + count - 1, (int)count);
    if (!v)
        return false;
    vm->in_call = 0;
    vm->sp = sp + count + 1;
    *vm->sp = v;
    vm->pc += 2;
    return true;
}

typedef enum { RUN_MORE, RUN_DONE, RUN_TROUBLE } end_t;

static inline bool truth(js_vm_t *vm, val_t v)
{
    return v == V_TRUE || (v != V_FALSE && (is_int(v) ? v != from_int(0) : js_truth(vm, v)));
}

static end_t run(js_vm_t *vm)
{
    /* Each step jumps to the next one by itself, which saves four instructions of about ten. */
    /* clang-format off */
    static const void *const steps[OPS] = {
#define OP(name, size, named, grows) &&do_##name,
#include "js_steps.h"
#undef OP
    };
    /* clang-format on */
    /* These stand in `vm` only when something else needs them. */
    const uint8_t *pc;
    val_t *sp, *fp, *local, v, *at, key;
    int32_t n;
    bool yes;
#define SAVE() (vm->pc = pc, vm->sp = sp)
#ifdef JS_STRESS
#define GO() goto next
#else
#define GO() goto *steps[*pc]
#endif
#define NEXT(size)                                                                                 \
    do {                                                                                           \
        pc += (size);                                                                              \
        GO();                                                                                      \
    } while (0)
/* A step in a function of its own, which moves pc and sp in `vm`. */
#define STEP(call)                                                                                 \
    do {                                                                                           \
        SAVE();                                                                                    \
        if (!(call))                                                                               \
            return RUN_TROUBLE;                                                                    \
        goto load;                                                                                 \
    } while (0)
#define JUMP()                                                                                     \
    do {                                                                                           \
        pc += (int16_t)two(pc + 1);                                                                \
        GO();                                                                                      \
    } while (0)
#define BOTH_INT(a, b) ((a) & (b) & 1)
#define COMPARE(sign)                                                                              \
    do {                                                                                           \
        if (!BOTH_INT(sp[0], sp[1]))                                                               \
            STEP(less(vm, *pc));                                                                   \
        sp++;                                                                                      \
        yes = (int32_t)sp[0] sign(int32_t) sp[-1];                                                 \
        goto answer;                                                                               \
    } while (0)
#define BITS(sign)                                                                                 \
    do {                                                                                           \
        if (!BOTH_INT(sp[0], sp[1]))                                                               \
            STEP(sum(vm, *pc));                                                                    \
        sp[1] = from_int(to_int(sp[1]) sign to_int(sp[0]));                                        \
        sp++;                                                                                      \
        NEXT(1);                                                                                   \
    } while (0)

load:
    pc = vm->pc;
    sp = vm->sp;
    fp = vm->fp;
    local = vm->local;
    if (vm->jump) {
        vm->jump = false;
        pc += (int16_t)two(pc - 2) - 3;
    }
#ifdef JS_STRESS
next:
    SAVE();
    js_stress(vm);
    pc = vm->pc;
#endif
    goto *steps[*pc];

    /* Values */
do_NONE:
    *--sp = V_NONE;
    NEXT(1);
do_UNDEFINED:
    *--sp = V_UNDEFINED;
    NEXT(1);
do_NULL:
    *--sp = V_NULL;
    NEXT(1);
do_FALSE:
    *--sp = V_FALSE;
    NEXT(1);
do_TRUE:
    *--sp = V_TRUE;
    NEXT(1);
do_THIS:
    v = *this_place(fp);
    if (!v)
        STEP(js_throw(vm, E_NO_THIS, V_NONE));
    *--sp = v;
    NEXT(1);
do_SELF:
    *--sp = *frame_function(fp);
    NEXT(1);
do_TARGET:
    *--sp = new_target(fp);
    NEXT(1);
do_GLOBAL:
    *--sp = vm->root[ROOT_GLOBAL];
    NEXT(1);
do_BYTE:
    *--sp = from_int((int8_t)pc[1]);
    NEXT(2);
do_SHORT:
    *--sp = from_int((int16_t)two(pc + 1));
    NEXT(3);
do_NAME:
    *--sp = NAME(two(pc + 1));
    NEXT(3);
do_CONSTANT:
    *--sp = constant(vm, two(pc + 1));
    NEXT(3);
do_REGEX:
    STEP(make_regex(vm, two(pc + 1)));
do_FUNCTION:
    SAVE();
    v = closure(vm, constant(vm, two(pc + 1)));
    if (!v)
        return RUN_TROUBLE;
    *--sp = v;
    NEXT(3);
do_ARGUMENTS:
    STEP(make_arguments(vm, pc[1]));
do_REST:
    STEP(rest(vm, pc[1]));

    /* The stack */
do_POP:
    sp++;
    NEXT(1);
do_DROP:
    sp += pc[1];
    NEXT(2);
do_DUP:
    v = *sp;
    *--sp = v;
    NEXT(1);
do_DUP2:
    sp -= 2;
    sp[1] = sp[3];
    sp[0] = sp[2];
    NEXT(1);
do_PICK:
    v = sp[pc[1]];
    *--sp = v;
    NEXT(2);
do_NIP:
    v = *sp++;
    *sp = v;
    NEXT(1);
do_SWAP:
    v = sp[0];
    sp[0] = sp[1];
    sp[1] = v;
    NEXT(1);
do_ROLL:
    v = sp[2];
    sp[2] = sp[1];
    sp[1] = sp[0];
    sp[0] = v;
    NEXT(1);
do_TUCK:
    v = *sp--;
    sp[0] = v;
    sp[1] = sp[2];
    sp[2] = v;
    NEXT(1);
do_TUCK2:
    v = *sp--;
    sp[0] = v;
    sp[1] = sp[2];
    sp[2] = sp[3];
    sp[3] = v;
    NEXT(1);
do_LEAVE:
    v = *sp;
    sp += pc[1];
    *sp = v;
    NEXT(2);

    /* Variables */
do_GET_LOCAL:
    v = local[pc[1]];
    if (!v)
        STEP(too_early(vm, V_NONE));
    *--sp = v;
    NEXT(2);
do_SET_LOCAL:
    local[pc[1]] = *sp;
    NEXT(2);
do_PUT_LOCAL:
    local[pc[1]] = *sp++;
    NEXT(2);
do_LATE_LOCAL:
    if (!local[pc[1]])
        STEP(too_early(vm, V_NONE));
    NEXT(2);
do_CLEAR:
    for (n = 0; n < pc[2]; n++)
        local[pc[1] + n] = V_NONE;
    NEXT(3);
do_ADD_LOCAL:
    at = &local[pc[1]];
    n = to_int(*at) + (int8_t)pc[2];
    if (*at & 1 && to_int(from_int(n)) == n)
        *at = from_int(n);
    else {
        double x;
        SAVE();
        if (!*at)
            STEP(too_early(vm, V_NONE));
        if (!js_to_number(vm, at, &x) || !(v = js_number(vm, x + (int8_t)pc[2])))
            return RUN_TROUBLE;
        *at = v;
    }
    NEXT(3);
do_GET_SCOPE0:
    v = scope_at(vm, fp, 0)[pc[1]];
    if (!v)
        STEP(too_early(vm, V_NONE));
    *--sp = v;
    NEXT(2);
do_PUT_SCOPE0:
    scope_at(vm, fp, 0)[pc[1]] = *sp++;
    NEXT(2);
do_GET_SCOPE1:
    v = scope_at(vm, fp, 1)[pc[1]];
    if (!v)
        STEP(too_early(vm, V_NONE));
    *--sp = v;
    NEXT(2);
do_GET_SCOPE:
    v = scope_at(vm, fp, pc[1])[two(pc + 2)];
    if (!v)
        STEP(too_early(vm, V_NONE));
    *--sp = v;
    NEXT(4);
do_SET_SCOPE:
    scope_at(vm, fp, pc[1])[two(pc + 2)] = *sp;
    NEXT(4);
do_PUT_SCOPE:
    scope_at(vm, fp, pc[1])[two(pc + 2)] = *sp++;
    NEXT(4);
do_LATE_SCOPE:
    if (!scope_at(vm, fp, pc[1])[two(pc + 2)])
        STEP(too_early(vm, V_NONE));
    NEXT(4);
do_ENTER:
    STEP(enter_scope(vm, constant(vm, two(pc + 1))));
do_EXIT:
    fp[F_SCOPE] = cell(vm, fp[F_SCOPE])[SCOPE_OUTER];
    NEXT(1);
do_AGAIN:
    STEP(copy_scope(vm));
do_GET_GLOBAL:
do_ASK_GLOBAL:
    v = NAME(two(pc + 1));
    n = (int32_t)two(pc + 3);
    at = at_hint(vm, vm->root[n & 1 ? ROOT_LEXICAL : ROOT_GLOBAL], v, (uint32_t)n >> 1);
    if (at) {
        *--sp = at[1];
        NEXT(5);
    }
    SAVE();
    for (n = 1; n >= 0; n--) {
        val_t of = vm->root[n ? ROOT_LEXICAL : ROOT_GLOBAL];
        if ((at = js_find_own(vm, cell(vm, of), v))) {
            size_t i = (size_t)(at - cell(vm, cell(vm, of)[O_PROPS]) - 1) / 2;
            uint8_t *hint = (uint8_t *)(uintptr_t)(pc + 3);
            i = i < 0x7fff ? i << 1 | (size_t)n : 0xffff;
            hint[0] = (uint8_t)i;
            hint[1] = (uint8_t)(i >> 8);
            break;
        }
    }
    STEP(get_global(vm, v, *pc == OP_ASK_GLOBAL));
do_SET_GLOBAL:
do_SET_STRICT:
    STEP(set_global(vm, NAME(two(pc + 1)), *pc == OP_SET_STRICT));
do_MAKE_GLOBAL:
    {
        js_found_t found;
        val_t global = vm->root[ROOT_GLOBAL];
        key = NAME(two(pc + 1));
        SAVE();
        if (!js_own(vm, global, key, &found) &&
            (vm->step || !js_define(vm, global, key, V_UNDEFINED, KEY_FIXED)))
            return RUN_TROUBLE;
        NEXT(3);
    }
do_MAKE_LEXICAL:
    SAVE();
    if (!make_lexical(vm, NAME(two(pc + 1)), pc[3]))
        return RUN_TROUBLE;
    NEXT(4);
do_FIRST_GLOBAL:
    v = NAME(two(pc + 1));
    if (!(at = lexical(vm, v)))
        STEP(too_early(vm, v));
    at[1] = *sp++;
    NEXT(3);
do_CONSTANT_SET:
    STEP(js_throw(vm, E_CONSTANT, V_NONE));

    /* Properties */
do_GET:
    v = NAME(two(pc + 1));
    at = at_hint(vm, *sp, v, pc[3]);
    if (at) {
        *sp = at[1];
        NEXT(4);
    }
    SAVE();
    if ((key = quick(vm, *sp, v, (uint8_t *)(uintptr_t)(pc + 3)))) {
        *sp = key;
        NEXT(4);
    }
    STEP(!vm->step && get(vm, *sp, v, 1, 4));
do_GET_METHOD:
    v = NAME(two(pc + 1));
    at = at_hint(vm, *sp, v, pc[3]);
    if (at) {
        *--sp = at[1];
        NEXT(4);
    }
    SAVE();
    if ((key = quick(vm, *sp, v, (uint8_t *)(uintptr_t)(pc + 3)))) {
        *--sp = key;
        NEXT(4);
    }
    STEP(!vm->step && get(vm, *sp, v, 0, 4));
do_SET:
do_PUT:
    {
        bool keep = *pc == OP_SET;
        v = NAME(two(pc + 1));
        at = at_hint(vm, sp[1], v, pc[3]);
        if (at && !(*at & KEY_CONST) && !(*cell(vm, sp[1]) & HEAD_BIT)) {
            at[1] = v = *sp;
            sp += 2;
            if (keep)
                *--sp = v;
            NEXT(4);
        }
        SAVE();
        if (is_object(vm, sp[1]) && (at = js_find_own(vm, cell(vm, sp[1]), v))) {
            size_t i = (size_t)(at - cell(vm, cell(vm, sp[1])[O_PROPS]) - 1) / 2;
            *(uint8_t *)(uintptr_t)(pc + 3) = (uint8_t)(i < 255 ? i : 255);
        }
        STEP(set(vm, sp[1], v, sp[0], 2, keep ? sp[0] : V_NONE, 4));
    }
do_DELETE:
    STEP(remove_property(vm, *sp, NAME(two(pc + 1)), 1, 3));
do_GET_SUPER:
    {
        js_found_t found = {V_NONE, 0};
        val_t f = *frame_function(fp), home;
        SAVE();
        home = is_kind(vm, f, C_FUNCTION) ? cell(vm, f)[FUNCTION_HOME] : V_NONE;
        home = home ? js_proto_of(vm, home) : V_NONE;
        if (home)
            js_lookup(vm, home, NAME(two(pc + 1)), &found);
        if (vm->step)
            return RUN_TROUBLE;
        STEP(give(vm, &found, *this_place(fp), 0, 3));
    }
do_GET_AT:
do_GET_METHOD_AT:
    {
        bool keep = *pc == OP_GET_METHOD_AT;
        if (is_int(sp[0]) && is_kind(vm, sp[1], C_ARRAY) && to_int(sp[0]) >= 0) {
            v = js_item(vm, cell(vm, sp[1]), (uint32_t)to_int(sp[0]));
            if (v) {
                sp += !keep;
                *sp = v;
                NEXT(1);
            }
        }
        SAVE();
        if (is_nullish(sp[1])) /* before the key turns into a string */
            STEP(no_properties(vm, sp[1], sp[0]));
        if (!js_to_key(vm, &sp[0], &key))
            return RUN_TROUBLE;
        STEP(get(vm, sp[1], key, keep ? 1 : 2, 1));
    }
do_SET_AT:
do_PUT_AT:
    {
        bool keep = *pc == OP_SET_AT;
        if (is_int(sp[1]) && is_kind(vm, sp[2], C_ARRAY)) {
            uint32_t *p = cell(vm, sp[2]);
            if ((uint32_t)to_int(sp[1]) <= (uint32_t)to_int(p[ARRAY_LENGTH]) && !(*p & HEAD_BIT) &&
                (at = js_item_place(vm, p, (uint32_t)to_int(sp[1])))) {
                *at = v = *sp;
                if (sp[1] == p[ARRAY_LENGTH])
                    p[ARRAY_LENGTH] = from_int(to_int(sp[1]) + 1);
                sp += 3;
                if (keep)
                    *--sp = v;
                NEXT(1);
            }
        }
        SAVE();
        if (is_nullish(sp[2]))
            STEP(js_throw(vm, E_SET_OF, sp[2]));
        if (!js_to_key(vm, &sp[1], &key))
            return RUN_TROUBLE;
        STEP(set(vm, sp[2], key, sp[0], 3, keep ? sp[0] : V_NONE, 1));
    }
do_DELETE_AT:
    SAVE();
    if (!js_to_key(vm, &sp[0], &key))
        return RUN_TROUBLE;
    STEP(remove_property(vm, sp[1], key, 2, 1));
do_OBJECT:
    SAVE();
    if (!(v = js_builtin(vm, B_OBJECT_PROTO)) || !(v = js_object(vm, C_OBJECT, O_WORDS, v)) ||
        !js_expect(vm, v, pc[1]))
        return RUN_TROUBLE;
    *--sp = v;
    NEXT(2);
do_DEFINE:
    SAVE();
    if (!js_define(vm, sp[1], NAME(two(pc + 1)), sp[0], 0))
        return RUN_TROUBLE;
    sp++;
    NEXT(3);
do_DEFINE_AT:
    SAVE();
    if (!js_to_key(vm, &sp[1], &key) || !js_define(vm, sp[2], key, sp[0], 0))
        return RUN_TROUBLE;
    sp += 2;
    NEXT(1);
do_DEFINE_METHOD:
    SAVE();
    if (!js_to_key(vm, &sp[1], &key))
        return RUN_TROUBLE;
    settle(vm, sp[0], sp[2], key);
    if (!define_method(vm, sp[2], key, sp[0], pc[1], 0))
        return RUN_TROUBLE;
    sp += 2;
    NEXT(2);
do_DEFINE_PROTO:
    v = *sp++;
    if (v == V_NULL || is_object(vm, v))
        cell(vm, *sp)[O_PROTO] = v == V_NULL ? V_NONE : v;
    NEXT(1);
do_COPY:
    STEP(copy(vm));
do_KEY:
    SAVE();
    if (!is_symbol(*sp) && !is_int(*sp) && !js_to_string(vm, sp))
        return RUN_TROUBLE;
    NEXT(1);
do_ARRAY:
    SAVE();
    if (!(v = js_array(vm, two(pc + 1))))
        return RUN_TROUBLE;
    *--sp = v;
    NEXT(3);
do_APPEND:
    SAVE();
    if (!js_append(vm, sp[1], sp[0]))
        return RUN_TROUBLE;
    sp++;
    NEXT(1);
do_HOLE:
    js_set_length(vm, *sp, (uint32_t)to_int(cell(vm, *sp)[ARRAY_LENGTH]) + 1);
    NEXT(1);
do_OTHERS:
    STEP(others(vm, pc[1]));
do_THING:
    if (is_nullish(*sp))
        STEP(js_throw(vm, E_NO_OBJECT, *sp));
    NEXT(1);

    /* Sums */
do_BIT_OR:
    BITS(|);
do_XOR:
    BITS(^);
do_BIT_AND:
    BITS(&);
do_SAME:
do_DIFFERENT:
    {
        bool same = sp[0] == sp[1];
        if (!BOTH_INT(sp[0], sp[1])) {
            SAVE();
            if (!js_same(vm, &sp[1], &sp[0], &same))
                return RUN_TROUBLE;
        }
        sp++;
        yes = same == (*pc == OP_SAME);
        goto answer;
    }
do_EQUAL:
    STEP(equal(vm, true));
do_UNEQUAL:
    STEP(equal(vm, false));
do_LESS:
    COMPARE(<);
do_MORE:
    COMPARE(>);
do_LESS_EQUAL:
    COMPARE(<=);
do_MORE_EQUAL:
    COMPARE(>=);
do_IN:
    if (is_int(sp[1]) && to_int(sp[1]) >= 0 && is_array(vm, sp[0]) &&
        js_item(vm, cell(vm, sp[0]), (uint32_t)to_int(sp[1]))) {
        sp++;
        yes = true;
        goto answer;
    }
    STEP(in(vm));
do_INSTANCEOF:
    STEP(instance_of(vm));
do_LEFT:
do_RIGHT_ZERO:
do_POWER:
    STEP(sum(vm, *pc));
do_RIGHT:
    if (!BOTH_INT(sp[0], sp[1]))
        STEP(sum(vm, *pc));
    sp[1] = from_int(to_int(sp[1]) >> (to_int(sp[0]) & 31));
    sp++;
    NEXT(1);
do_ADD:
    n = to_int(sp[1]) + to_int(sp[0]);
    if (!BOTH_INT(sp[0], sp[1]) || to_int(from_int(n)) != n)
        STEP(add(vm));
    *++sp = from_int(n);
    NEXT(1);
do_SUB:
    n = to_int(sp[1]) - to_int(sp[0]);
    if (!BOTH_INT(sp[0], sp[1]) || to_int(from_int(n)) != n)
        STEP(sum(vm, *pc));
    *++sp = from_int(n);
    NEXT(1);
do_MUL:
    {
        int64_t all = (int64_t)to_int(sp[1]) * to_int(sp[0]);
        n = (int32_t)all;
        if (!BOTH_INT(sp[0], sp[1]) || !n || n != all || to_int(from_int(n)) != n) /* -0 */
            STEP(sum(vm, *pc));
        *++sp = from_int(n);
        NEXT(1);
    }
do_DIV:
    if (!BOTH_INT(sp[0], sp[1]) || to_int(sp[0]) <= 0 || sp[1] == from_int(0) ||
        to_int(sp[1]) % to_int(sp[0]))
        STEP(sum(vm, *pc));
    sp[1] = from_int(to_int(sp[1]) / to_int(sp[0]));
    sp++;
    NEXT(1);
do_MOD:
    if (!BOTH_INT(sp[0], sp[1]) || to_int(sp[0]) <= 0 || to_int(sp[1]) < 0)
        STEP(sum(vm, *pc));
    sp[1] = from_int(to_int(sp[1]) % to_int(sp[0]));
    sp++;
    NEXT(1);
do_NOT:
    yes = !truth(vm, *sp);
    goto answer;
do_TYPEOF:
    *sp = js_type(vm, *sp);
    NEXT(1);
do_STRING:
    SAVE();
    if (!js_to_string(vm, sp))
        return RUN_TROUBLE;
    NEXT(1);
do_INVERT:
do_NEGATE:
do_NUMBER:
do_INCREASE:
do_DECREASE:
    {
        double x;
        int op = *pc;
        n = to_int(*sp);
        if (is_int(*sp) && (n || op != OP_NEGATE)) {
            n = op == OP_INVERT     ? ~n
                : op == OP_NEGATE   ? -n
                : op == OP_INCREASE ? n + 1
                : op == OP_DECREASE ? n - 1
                                    : n;
            if (to_int(from_int(n)) == n) {
                *sp = from_int(n);
                NEXT(1);
            }
        }
        SAVE();
        if (!js_to_number(vm, sp, &x))
            return RUN_TROUBLE;
        x = op == OP_INVERT     ? ~js_bits(x)
            : op == OP_NEGATE   ? -x
            : op == OP_INCREASE ? x + 1
            : op == OP_DECREASE ? x - 1
                                : x;
        if (!(v = js_number(vm, x)))
            return RUN_TROUBLE;
        *sp = v;
        NEXT(1);
    }

/* What a comparison says, in place of *sp. Most often a jump asks for it, which can be done at
 * once. */
answer:
    pc++;
    if (*pc == OP_JUMP_FALSE || *pc == OP_JUMP_TRUE) {
        sp++;
        if (yes == (*pc == OP_JUMP_TRUE))
            JUMP();
        NEXT(3);
    }
    *sp = BOOL(yes);
    if (*pc == OP_LOOP_TRUE && vm->steps > vm->charge) {
        vm->steps--;
        sp++;
        if (yes)
            JUMP();
        NEXT(3);
    }
    GO();

    /* Jumps */
do_JUMP:
    JUMP();
do_JUMP_TRUE:
    if (truth(vm, *sp++))
        JUMP();
    NEXT(3);
do_JUMP_FALSE:
    if (!truth(vm, *sp++))
        JUMP();
    NEXT(3);
do_LOOP:
    if (--vm->steps < vm->charge) {
        SAVE();
        return RUN_MORE;
    }
    JUMP();
do_LOOP_TRUE:
    if (--vm->steps < vm->charge) {
        SAVE();
        return RUN_MORE;
    }
    if (truth(vm, *sp++))
        JUMP();
    NEXT(3);
do_AND:
    if (!truth(vm, *sp))
        JUMP();
    sp++;
    NEXT(3);
do_OR:
    if (truth(vm, *sp))
        JUMP();
    sp++;
    NEXT(3);
do_NULLISH:
    if (!is_nullish(*sp))
        JUMP();
    sp++;
    NEXT(3);
do_GIVEN:
    if (*sp != V_UNDEFINED)
        JUMP();
    sp++;
    NEXT(3);
do_CHAIN:
    if (!is_nullish(*sp))
        NEXT(3);
    *sp = V_UNDEFINED;
    JUMP();
do_CHAIN_METHOD:
    if (!is_nullish(*sp))
        NEXT(3);
    *++sp = V_UNDEFINED;
    JUMP();

    /* Calls */
do_CALL:
do_NEW:
do_CALL_ARRAY:
do_NEW_ARRAY:
do_SUPER:
do_SUPER_ARRAY:
    SAVE();
    if (--vm->steps < vm->charge)
        return RUN_MORE;
    switch (*pc) {
    case OP_CALL:
        n = pc[1];
        if (call_closure(vm, (uint32_t)n, 2) || call_native(vm, (uint32_t)n))
            goto load;
        /* A collection moves the code, so pc is not what it was. */
        if ((vm->step && (vm->step != STEP_ROOM || !js_make_room(vm))) ||
            !call(vm, (uint32_t)n, DO_PUSH, 0, 2))
            return RUN_TROUBLE;
        goto load;
    case OP_NEW:
        STEP(call(vm, pc[1], DO_NEW, 0, 2));
    case OP_CALL_ARRAY:
        STEP(call_with(vm, DO_PUSH, 0));
    case OP_NEW_ARRAY:
        STEP(call_with(vm, DO_NEW, 0));
    case OP_SUPER:
        STEP(call_super(vm, pc[1], false));
    default:
        STEP(call_super(vm, 1, true));
    }
do_FIELDS:
    STEP(make_fields(vm));
do_STATE:
    STEP(make_state(vm));
do_TELL:
    STEP(tell(vm, pc[1]));
do_ITEM:
    SAVE();
    if (!(v = js_result(vm, *sp, pc[1])))
        return RUN_TROUBLE;
    *sp = v;
    NEXT(2);
do_SUSPEND:
    SAVE();
    if (!suspend(vm))
        return RUN_TROUBLE;
    /* fall through */
do_RETURN:
    v = *sp;
    goto returned;
do_END:
    v = V_UNDEFINED;
returned:
    SAVE();
    switch (leave(vm, v)) {
    case ALL_DONE:
        return RUN_DONE;
    case CALL_AGAIN:
        if (vm->step && !js_make_room(vm))
            return RUN_TROUBLE;
        goto call_again;
    default:
        if (vm->step)
            return RUN_TROUBLE;
        goto load;
    }
call_again:
    n = vm->in_call;
    if (!call(vm, (uint32_t)n >> 8, n >> 2 & 7, n >> 1 & 1, n >> 5 & 7))
        return RUN_TROUBLE;
    goto load;

    /* Errors */
do_THROW:
    SAVE();
    vm->root[ROOT_THROWN] = *sp;
    vm->step = STEP_THROW;
    return RUN_TROUBLE;
do_TRY:
    sp -= 3;
    sp[2] = from_int((int32_t)(pc - vm->code->byte) + (int16_t)two(pc + 1));
    n = (int32_t)(vm->top - sp);
    sp[1] = from_int(n - (int32_t)vm->handler);
    sp[0] = fp[F_SCOPE];
    vm->handler = (uint32_t)n;
    NEXT(3);
do_UNTRY:
    vm->handler -= (uint32_t)to_int((vm->top - vm->handler)[1]);
    NEXT(1);
do_FINALLY:
    SAVE();
    *--sp = from_int((int32_t)place(vm) + 3);
    JUMP();
do_BACK:
    n = to_int(*sp++);
    pc = vm->code->byte + n;
    GO();
do_FAIL:
    STEP(js_throw(vm, pc[1], V_NONE));

    /* Loops over values */
do_ITERATE:
    STEP(iterate(vm));
do_ITERATOR:
    STEP(iterator(vm));
do_NEXT:
    if (!sp[1] && is_array(vm, sp[2])) {
        const uint32_t *p = cell(vm, sp[2]);
        n = to_int(sp[0]);
        if (n < to_int(p[ARRAY_LENGTH])) {
            v = js_item(vm, p, (uint32_t)n);
            sp[0] = from_int(n + 1);
            *--sp = v ? v : V_UNDEFINED;
            NEXT(6); /* without OP_RESULT */
        }
    }
    STEP(next_value(vm, false));
do_RESULT:
    STEP(next_result(vm, false));
do_PULL:
    STEP(next_value(vm, true));
do_PULLED:
    STEP(next_result(vm, true));
do_GATHER:
    STEP(gather(vm));
do_CLOSE:
    STEP(close_iterator(vm, pc[1]));
do_SPREAD:
    STEP(spread(vm));
do_APPEND_BELOW:
    SAVE();
    if (!js_append(vm, sp[4], sp[0]))
        return RUN_TROUBLE;
    sp++;
    NEXT(1);
do_KEYS:
    STEP(begin_keys(vm));
do_NEXT_KEY:
    STEP(next_key(vm));

    /* Classes */
do_CLASS:
    STEP(make_class(vm, constant(vm, two(pc + 1))));
do_CLASS_METHOD:
    {
        val_t of = sp[pc[1] & JS_STATIC ? 3 : 2];
        SAVE();
        if (!js_to_key(vm, &sp[1], &key))
            return RUN_TROUBLE;
        settle(vm, sp[0], of, key);
        if (!define_method(vm, of, key, sp[0], pc[1] & ~JS_STATIC, KEY_HIDDEN))
            return RUN_TROUBLE;
        sp += 2;
        NEXT(2);
    }
do_FIELD:
    STEP(add_field(vm));
do_STATIC_FIELD:
    SAVE();
    if (!js_to_key(vm, &sp[1], &key) || !js_define(vm, sp[3], key, sp[0], 0))
        return RUN_TROUBLE;
    sp += 2;
    NEXT(1);
}

JS_SMALL

/* --- What the caller uses --- */

static void forget_calls(js_vm_t *vm)
{
    vm->sp = vm->top;
    vm->fp = NULL;
    vm->pc = NULL;
    vm->handler = 0;
    vm->in_call = 0;
    vm->jump = false;
    vm->next = 0;
    vm->root[ROOT_JOINS] = V_UNDEFINED;
    vm->limit = (char *)vm->top;
}

js_vm_t *js_start(void *block, size_t size, const js_host_t *host, void *of_host)
{
    enum { LEAST = 8192, MOST = 1 << 26 };
    js_vm_t *vm = block;
    size = (size < MOST ? size : MOST) & ~(size_t)7;
    if (size < LEAST)
        return NULL;
    memset(vm, 0, sizeof *vm);
    vm->size = (uint32_t)size;
    vm->free = js_first_cell(vm);
    vm->top = (val_t *)(void *)((char *)block + size);
    vm->floor = vm->top - size / 12; /* a third of the block */
    vm->host = host;
    vm->of_host = of_host;
    vm->random = host->random ? host->random(of_host) : 0;
    vm->source[0] = js_library();
    forget_calls(vm);
    for (unsigned i = 0; i < ROOT_BUILTIN; i++)
        vm->root[i] = V_UNDEFINED;
    vm->root[ROOT_NAMES] = V_NONE;
    vm->root[ROOT_ADDRESS] = NAME(NAME_EMPTY);
    if (!js_names_start(vm))
        return NULL;
    vm->root[ROOT_LIBRARY] = from_cell(vm, js_cell(vm, C_VALUES, LIBS));
    vm->root[ROOT_LEXICAL] = js_object(vm, C_OBJECT, O_WORDS, V_NONE);
    vm->root[ROOT_GLOBAL] = js_builtin(vm, B_GLOBAL);
    vm->root[ROOT_SCRIPTS] = js_array(vm, 0);
    vm->root[ROOT_TIMERS] = js_array(vm, 0);
    return vm->step ? NULL : vm;
}

js_source_t *js_free_source(js_vm_t *vm)
{
    for (int again = 2; again--; js_collect(vm, false)) /* That can set some of them free. */
        for (unsigned i = 1; i < JS_SOURCES; i++)
            if (!vm->source[i].src)
                return &vm->source[i];
    return NULL;
}

bool js_load(js_vm_t *vm, const char *src, size_t size, bool module)
{
    forget_calls(vm);
    js_source_t *source = size <= JS_SIZE_MAX ? js_free_source(vm) : NULL;
    if (!source)
        return false;
    *source = (js_source_t){.src = src, .size = (uint32_t)size, .module = module};
    vm->next = (uint8_t)(source - vm->source);
    return true;
}

enum { CALL_ROOM = 64 }; /* for what begins on an empty stack */

/* The first call, of a whole script. */
static bool begin(js_vm_t *vm)
{
    if (vm->sp == vm->top) {
        const js_source_t *s = &vm->source[vm->next];
        val_t info = !js_room(vm, CALL_ROOM)
                         ? V_NONE
                         : js_info(vm, (uint32_t)vm->next << 24, s->size, 0, NAME_EMPTY,
                                   s->module ? INFO_MODULE | INFO_STRICT : INFO_SCRIPT);
        if (!info)
            return false;
        vm->sp -= 2;
        vm->sp[1] = s->module ? V_UNDEFINED : vm->root[ROOT_GLOBAL];
        vm->sp[0] = info;
        vm->limit = (char *)vm->sp;
    }
    if (!ready(vm, *vm->sp, 0))
        return false;
    enter(vm, 0, 0, DO_STOP, 0);
    return true;
}

bool js_begin(js_vm_t *vm, val_t f, val_t a, val_t b)
{
    if (!js_room(vm, CALL_ROOM))
        return false;
    vm->sp = vm->top - 4;
    vm->sp[3] = V_UNDEFINED;
    vm->sp[2] = f;
    vm->sp[1] = a;
    vm->sp[0] = b;
    vm->limit = (char *)vm->sp;
    return call(vm, 2, DO_STOP, 0, 0);
}

/* Begins the next of the functions that wait for the script to end. */
static bool begin_job(js_vm_t *vm, val_t jobs, uint32_t n)
{
    if (!js_room(vm, CALL_ROOM))
        return false;
    val_t *first = js_item_place(vm, cell(vm, jobs), 0), f = *first;
    memmove(first, first + 1, 4 * (n - 1));
    js_set_length(vm, jobs, n - 1);
    return js_begin(vm, f, V_UNDEFINED, V_UNDEFINED);
}

js_state_t js_run(js_vm_t *vm, uint32_t steps)
{
    vm->steps = steps < 1 << 30 ? (int32_t)steps : 1 << 30;
    vm->charge = 0;
    vm->turn++;
    vm->step = STEP_ON;
    vm->root[ROOT_THROWN] = V_UNDEFINED;
    for (;;) {
        val_t jobs = vm->root[ROOT_JOBS];
        uint32_t left = jobs == V_UNDEFINED ? 0 : (uint32_t)to_int(cell(vm, jobs)[ARRAY_LENGTH]);
        end_t end = RUN_MORE;
        if (vm->fp)
            end = run(vm);
        else if (!(vm->next ? begin(vm) : left ? begin_job(vm, jobs, left) : js_turn(vm))) {
            if (vm->step == STEP_ON) /* There is nothing left to do. */
                return JS_RAN;
            end = RUN_TROUBLE;
        }
        if (end == RUN_DONE) {
            forget_calls(vm);
            if (vm->asked)
                vm->prevented = vm->root[ROOT_RESULT] == V_FALSE;
            vm->asked = false;
        }
        if (end != RUN_TROUBLE) {
            if (vm->steps < vm->charge)
                return JS_PAUSED;
            continue;
        }
        js_step_t step = vm->step;
        vm->step = STEP_ON;
        if (step == STEP_THROW && caught(vm))
            step = vm->step == STEP_ROOM ? STEP_ROOM : STEP_CALLED;
        if (step == STEP_CALLED || (step == STEP_ROOM && js_make_room(vm)))
            continue;
        /* Without memory only this one script or function ends. What did not even begin would be
         * the first thing again the next time. */
        const bool stuck = step != STEP_THROW && !vm->fp && !vm->next;
        vm->step = step == STEP_THROW ? STEP_THROW : STEP_DEAD;
        forget_calls(vm);
        return stuck ? JS_DEAD : JS_FAILED;
    }
}

void js_why(js_vm_t *vm, char *out, size_t size)
{
    js_found_t found;
    uint32_t n = 0, room = (uint32_t)size - 1;
    val_t v = vm->root[ROOT_THROWN];
    if (vm->step != STEP_THROW)
        n = copy_text(out, room, vm->dead ? vm->dead : "",
                      vm->dead ? (uint32_t)strlen(vm->dead) : 0);
    else {
        vm->step = STEP_ON;
        if (is_object(vm, v) && js_lookup(vm, v, NAME(A_name), &found)) {
            n = describe(vm, found.value, out, room);
            n += copy_text(out + n, room - n, ": ", 2);
            if (js_lookup(vm, v, NAME(A_message), &found))
                v = found.value;
        }
        n += describe(vm, v, out + n, room - n);
        vm->step = STEP_THROW;
    }
    out[n] = 0;
}

js_usage_t js_usage(js_vm_t *vm)
{
    const js_names_t *names = (const js_names_t *)(const void *)cell(vm, vm->root[ROOT_NAMES]);
    return (js_usage_t){.block = vm->size,
                        .used = (uint32_t)(vm->free - (char *)vm) +
                                (uint32_t)((char *)vm->top - (char *)vm->sp),
                        .most = vm->most,
                        .collections = vm->collections,
                        .compiled = vm->made,
                        .names = names->used};
}
