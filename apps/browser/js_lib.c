/* What a script finds there from the start: functions in C, those in JavaScript from js_library.h,
 * and the tables that say where they are. The tables stay in flash. An object of a script only
 * takes memory for what the script changes in it. */
#include "js_scan.h"
#include "js_small.h"
#include "js_vm.h"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* A function of the library goes on in the place of the one in C, with the same arguments. */
static val_t become(val_t *args, unsigned library)
{
    args[1] = (val_t)library << 8 | V_LIBRARY;
    return V_NONE;
}

/* A place counted from the start or, when it is negative, from the end. */
static bool place_argument(js_vm_t *vm, val_t *args, int i, uint32_t length, uint32_t otherwise,
                           uint32_t *to)
{
    double x;
    *to = otherwise;
    if (args[-i] == V_UNDEFINED)
        return true;
    if (!js_to_number(vm, &args[-i], &x))
        return false;
    x = isnan(x) ? 0 : trunc(x);
    if (x < 0)
        x += length;
    *to = x < 0 ? 0 : x > length ? length : (uint32_t)x;
    return true;
}

static uint32_t length_of(const js_vm_t *vm, val_t array)
{
    return (uint32_t)to_int(cell(vm, array)[ARRAY_LENGTH]);
}

/* --- For everything --- */

FUNCTION(print)
{
    for (int i = 0; i < count; i++)
        if (!js_to_string(vm, &args[-i]))
            return V_NONE;
    if (!vm->host->print)
        return V_UNDEFINED;
    for (int i = 0; i < count; i++) {
        js_text_t t = js_text(vm, args[-i]);
        if (i)
            vm->host->print(vm->of_host, " ", 1);
        vm->host->print(vm->of_host, t.p, t.n);
    }
    vm->host->print(vm->of_host, "\n", 1);
    return V_UNDEFINED;
}

FUNCTION(parse_int)
{
    double x = 0, base = 0;
    if (is_int(args[0]) && args[-1] == V_UNDEFINED)
        return args[0];
    if (!js_to_string(vm, &args[0]) || !js_to_number(vm, &args[-1], &base))
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    const char *end = t.p + t.n, *p = js_skip_space(t.p, end), *stop;
    bool minus = p < end && *p == '-';
    p += p < end && (*p == '-' || *p == '+');
    int radix = js_bits(base);
    if ((!radix || radix == 16) && end - p > 1 && *p == '0' && (p[1] | 32) == 'x') {
        p += 2;
        radix = 16;
    }
    radix = radix ? radix : 10;
    if (radix < 2 || radix > 36)
        return js_number(vm, (double)NAN);
    for (stop = p; stop < end && *stop != '_' && *stop != '.';
         stop++) /* These do not count here. */
        ;
    end = stop;
    if (radix == 10) {
        for (stop = p; stop < end && *stop >= '0' && *stop <= '9'; stop++)
            ;
        stop = stop == p ? NULL : js_read_digits(p, stop, &x);
    } else {
        stop = js_read_base(p, end, radix, &x);
        stop = stop == p ? NULL : stop;
    }
    return js_number(vm, !stop ? (double)NAN : minus ? -x : x);
}

FUNCTION(parse_float)
{
    double x = 0;
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    const char *end = t.p + t.n, *p = js_skip_space(t.p, end), *stop;
    bool minus = p < end && *p == '-';
    p += p < end && (*p == '-' || *p == '+');
    if (end - p >= 8 && !memcmp(p, "Infinity", 8))
        x = INFINITY;
    else {
        for (stop = p; stop < end && *stop != '_'; stop++)
            ;
        if (!js_read_digits(p, stop, &x))
            x = NAN;
    }
    return js_number(vm, minus ? -x : x);
}

/* A function can stand there under several names, which are told apart by their number in args[1]:
 * here isNaN and isFinite, and those of Number, which turn nothing into a number. */
FUNCTION(is_nan)
{
    unsigned id = args[1] >> 8;
    double x = NAN;
    if (id <= FN_is_finite ? !js_to_number(vm, &args[0], &x) : !is_number(vm, args[0]))
        return id <= FN_is_finite ? V_NONE : V_FALSE;
    if (id > FN_is_finite)
        x = js_double(vm, args[0]);
    return BOOL(id == FN_is_nan || id == FN_number_is_nan ? isnan(x)
                : id == FN_is_safe    ? x == floor(x) && fabs(x) <= 9007199254740991.0
                : id == FN_is_integer ? isfinite(x) && x == floor(x)
                                      : isfinite(x));
}

/* $throw(number of an error, value) */
FUNCTION(throw)
{
    return js_refuse(vm, to_int(args[0]), args[-1]);
}

FUNCTION(is_object)
{
    return BOOL(is_thing(vm, args[0]));
}

/* --- Objects --- */

FUNCTION(callable)
{
    return BOOL(js_callable(vm, args[0]));
}

static val_t new_object(js_vm_t *vm, unsigned proto)
{
    val_t p = js_builtin(vm, proto);
    return p ? js_object(vm, C_OBJECT, O_WORDS, p) : V_NONE;
}

static val_t wrapped(js_vm_t *vm, unsigned proto, val_t v)
{
    val_t p = js_builtin(vm, proto), w = p ? js_object(vm, C_WRAPPER, WRAPPER_WORDS, p) : V_NONE;
    if (w)
        cell(vm, w)[WRAPPER_VALUE] = v;
    return w;
}

FUNCTION(object)
{
    val_t v = args[0], target = vm->root[ROOT_TARGET];
    if (is_nullish(v) || (target != V_UNDEFINED && target != args[1]))
        return new_object(vm, B_OBJECT_PROTO);
    if (is_thing(vm, v))
        return v;
    return wrapped(vm,
                   is_symbol(v)       ? B_SYMBOL_PROTO
                   : is_string(vm, v) ? B_STRING_PROTO
                   : is_number(vm, v) ? B_NUMBER_PROTO
                                      : B_BOOLEAN_PROTO,
                   v);
}

static val_t keys_of(js_vm_t *vm, val_t v, unsigned what)
{
    return is_nullish(v) ? js_refuse(vm, E_NO_OBJECT, v) : js_keys(vm, v, what);
}

FUNCTION(keys)
{
    return keys_of(vm, args[0], 0);
}

FUNCTION(names) /* and getOwnPropertySymbols() */
{
    return keys_of(vm, args[0],
                   args[1] == NATIVE(FN_symbols) ? KEYS_HIDDEN | KEYS_SYMBOLS : KEYS_HIDDEN);
}

/* With the symbols, for copies. */
FUNCTION(all_keys)
{
    val_t v = args[0], keys = keys_of(vm, v, 0), more;
    if (!keys || !is_object(vm, v) || !(more = js_keys(vm, v, KEYS_SYMBOLS)))
        return keys;
    for (uint32_t i = 0; i < length_of(vm, more); i++)
        if (!js_append(vm, keys, js_item(vm, cell(vm, more), i)))
            return V_NONE;
    return keys;
}

FUNCTION(create)
{
    val_t proto = args[0];
    if (proto != V_NULL && !is_object(vm, proto))
        return js_refuse(vm, E_NOT_OBJECT, proto);
    return js_object(vm, C_OBJECT, O_WORDS, proto == V_NULL ? V_NONE : proto);
}

FUNCTION(get_proto)
{
    val_t v = args[0];
    if (is_nullish(v))
        return js_refuse(vm, E_NO_OBJECT, v);
    v = js_proto_of(vm, v);
    return v ? v : vm->step ? V_NONE : V_NULL;
}

static bool set_proto(js_vm_t *vm, val_t of, val_t proto)
{
    if (!is_object(vm, of) || is_kind(vm, of, C_NODE))
        return true;
    for (val_t p = is_object(vm, proto) ? proto : V_NONE; p; p = js_above(vm, cell(vm, p)))
        if (p == of) {
            js_refuse(vm, E_CYCLIC, V_NONE);
            return false;
        }
    cell(vm, of)[O_PROTO] = is_object(vm, proto) ? proto : V_NONE;
    return true;
}

FUNCTION(set_proto)
{
    val_t of = args[0], proto = args[-1];
    if (is_nullish(of) || (proto != V_NULL && !is_thing(vm, proto)))
        return js_refuse(vm, E_NOT_OBJECT, proto);
    return set_proto(vm, of, proto) ? of : V_NONE;
}

FUNCTION(proto)
{
    if (!count) {
        args[0] = args[2];
        return js_n_get_proto(vm, args, 1);
    }
    if (args[0] != V_NULL && !is_thing(vm, args[0]))
        return V_UNDEFINED;
    return set_proto(vm, args[2], args[0]) ? V_UNDEFINED : V_NONE;
}

/* An own property as it is, for $define(o, k, v). */
FUNCTION(set_own)
{
    val_t key;
    return js_to_key(vm, &args[-1], &key) && js_define(vm, args[0], key, args[-2], 0) ? V_UNDEFINED
                                                                                      : V_NONE;
}

FUNCTION(define)
{
    static const struct {
        uint16_t name, flag;
    } bits[] = {{A_writable, KEY_CONST}, {A_enumerable, KEY_HIDDEN}, {A_configurable, KEY_FIXED}};
    js_found_t own = {V_UNDEFINED, KEY_CONST | KEY_HIDDEN | KEY_FIXED}, found;
    val_t key, of = args[0], how = args[-2];
    if (!is_object(vm, of))
        return is_thing(vm, of) ? of : js_refuse(vm, E_NOT_OBJECT, of);
    if (!is_thing(vm, how))
        return js_refuse(vm, E_NOT_OBJECT, how);
    if (!js_to_key(vm, &args[-1], &key))
        return V_NONE;
    bool there = js_own(vm, of, key, &own);
    unsigned flags = own.flags & KEY_FLAGS;
    val_t value = own.value, part[2];
    bool given[2];
    for (unsigned i = 0; i < 3 && !vm->step; i++)
        if (js_lookup(vm, how, NAME(bits[i].name), &found))
            flags =
                js_truth(vm, found.value) ? flags & ~(unsigned)bits[i].flag : flags | bits[i].flag;
    if (!vm->step && js_lookup(vm, how, NAME(A_value), &found)) {
        value = found.value;
        flags &= ~(unsigned)KEY_PAIR;
    }
    for (unsigned i = 0; i < 2 && !vm->step; i++) {
        given[i] = js_lookup(vm, how, NAME(i ? A_set : A_get), &found);
        part[i] = given[i] && found.value != V_UNDEFINED ? found.value : V_NONE;
    }
    if (vm->step)
        return V_NONE;
    if (given[0] || given[1]) {
        bool pair = there && own.flags & KEY_PAIR && is_cell(own.value);
        flags = (flags | KEY_PAIR) & ~(unsigned)KEY_CONST;
        value = js_object(vm, C_PAIR, PAIR_WORDS, V_NONE);
        if (!value)
            return V_NONE;
        for (unsigned i = 0; i < 2; i++)
            cell(vm, value)[PAIR_GET + i] = given[i] ? part[i]
                                            : pair   ? cell(vm, own.value)[PAIR_GET + i]
                                                     : V_NONE;
    }
    if (there && own.flags & KEY_FIXED &&
        (flags != (own.flags & KEY_FLAGS) || (own.flags & KEY_CONST && value != own.value)) &&
        !(flags == (own.flags | KEY_CONST)))
        return js_refuse(vm, E_REDEFINE, args[-1]);
    if ((!there && *cell(vm, of) & HEAD_BIT))
        return js_refuse(vm, E_NOT_EXTENSIBLE, args[-1]);
    return js_define(vm, of, key, value, flags) ? of : V_NONE;
}

FUNCTION(describe)
{
    val_t key, of = args[0], o;
    js_found_t own;
    if (is_nullish(of))
        return js_refuse(vm, E_NO_OBJECT, of);
    if (!js_to_key(vm, &args[-1], &key))
        return V_NONE;
    if (!js_own(vm, of, key, &own))
        return vm->step ? V_NONE : V_UNDEFINED;
    if (!(o = new_object(vm, B_OBJECT_PROTO)) || !js_expect(vm, o, 4))
        return V_NONE;
    bool frozen = is_object(vm, of) && *cell(vm, of) & HEAD_BIT;
    if (own.flags & KEY_PAIR) {
        const uint32_t *pair = is_cell(own.value) ? cell(vm, own.value) : NULL;
        val_t get = pair ? pair[PAIR_GET] : own.value, set = pair ? pair[PAIR_SET] : own.value;
        if (!pair && own.flags & KEY_CONST)
            set = V_NONE;
        js_define(vm, o, NAME(A_get), get ? get : V_UNDEFINED, 0);
        js_define(vm, o, NAME(A_set), set ? set : V_UNDEFINED, 0);
    } else {
        js_define(vm, o, NAME(A_value), own.value, 0);
        js_define(vm, o, NAME(A_writable), BOOL(!(own.flags & KEY_CONST) && !frozen), 0);
    }
    js_define(vm, o, NAME(A_enumerable), BOOL(!(own.flags & KEY_HIDDEN)), 0);
    js_define(vm, o, NAME(A_configurable), BOOL(!(own.flags & KEY_FIXED) && !frozen), 0);
    return o;
}

FUNCTION(freeze)
{
    val_t v = args[0];
    if (is_object(vm, v))
        *cell(vm, v) |= HEAD_BIT;
    return v;
}

FUNCTION(is_frozen) /* and isExtensible() */
{
    val_t v = args[0];
    bool frozen = !is_object(vm, v) || *cell(vm, v) & HEAD_BIT;
    return BOOL(frozen == (args[1] == NATIVE(FN_is_frozen)));
}

FUNCTION(first) /* What seal() and preventExtensions() do here. */
{
    return args[0];
}

/* Object.hasOwn(o, k), o.hasOwnProperty(k) and o.propertyIsEnumerable(k) */
FUNCTION(has_own)
{
    unsigned id = args[1] >> 8;
    val_t key, of = id == FN_has_own ? args[0] : args[2];
    js_found_t own;
    if (is_nullish(of))
        return js_refuse(vm, E_NO_OBJECT, of);
    if (!js_to_key(vm, id == FN_has_own ? &args[-1] : &args[0], &key))
        return V_NONE;
    bool there = js_own(vm, of, key, &own);
    return vm->step ? V_NONE : BOOL(there && !(id == FN_is_enumerable && own.flags & KEY_HIDDEN));
}

FUNCTION(is_proto_of)
{
    val_t v = args[0];
    for (v = is_thing(vm, v) ? js_proto_of(vm, v) : V_NONE; v; v = js_above(vm, cell(vm, v)))
        if (v == args[2])
            return V_TRUE;
    return vm->step ? V_NONE : V_FALSE;
}

/* Texts one behind the other. */
static val_t joined(js_vm_t *vm, const val_t *text, unsigned n)
{
    val_t all = text[0];
    for (unsigned i = 1; i < n && all; i++)
        all = text[i] ? js_concat(vm, all, text[i]) : V_NONE;
    return all;
}

FUNCTION(object_text)
{
    val_t v = args[2], name = NAME(A_Object);
    js_found_t found;
    if (!is_nullish(v) && js_lookup(vm, v, NAME(A_symbol_tag) | V_SYMBOL, &found) &&
        is_string(vm, found.value))
        name = found.value;
    else {
        unsigned kind = is_cell(v) ? kind_of(cell(vm, v)) : 0;
        if (kind == C_WRAPPER)
            v = cell(vm, v)[WRAPPER_VALUE];
        name = is_nullish(v)
                   ? js_string(vm, v == V_NULL ? "Null" : "Undefined", v == V_NULL ? 4 : 9)
               : js_callable(vm, v)                ? NAME(A_Function)
               : is_number(vm, v)                  ? NAME(A_Number)
               : is_string(vm, v) && !is_symbol(v) ? NAME(A_String)
               : v == V_TRUE || v == V_FALSE       ? NAME(A_Boolean)
               : kind == C_ARRAY                   ? NAME(A_Array)
               : kind == C_ERROR                   ? NAME(A_Error)
               : kind == C_REGEX                   ? NAME(A_RegExp)
               : kind == C_ARGUMENTS               ? js_string(vm, "Arguments", 9)
                                                   : name;
    }
    val_t text[] = {js_string(vm, "[object ", 8), name, NAME(']')};
    return vm->step ? V_NONE : joined(vm, text, 3);
}

FUNCTION(itself)
{
    return args[2];
}

/* --- Functions --- */

FUNCTION(function) /* Function(names..., body). Its text becomes a source of its own. */
{
    uint32_t n = 5, i = 1;
    if (!count)
        args[0] = NAME(NAME_EMPTY);
    count += !count;
    for (int k = 0; k < count; k++) {
        if (!js_to_string(vm, &args[-k]))
            return V_NONE;
        n += js_text(vm, args[-k]).n + 1;
    }
    while (i < JS_SOURCES && vm->source[i].src)
        i++;
    if (i == JS_SOURCES) { /* A collection frees those that nobody uses. */
        vm->step = STEP_ROOM;
        vm->wanted = 0;
        return V_NONE;
    }
    val_t proto = js_builtin(vm, B_FUNCTION_PROTO), f, info;
    char *copy = js_bytes(vm, C_STRING, n + JS_PAD);
    if (!proto || !copy || !(f = js_object(vm, C_FUNCTION, FUNCTION_WORDS, proto)) ||
        !(info = js_info(vm, i << 24, n - 1, F_METHOD, NAME_EMPTY, 0)))
        return V_NONE;
    char *to = copy + 4;
    memset(to, 0, n + JS_PAD);
    *to++ = '(';
    for (int k = 0; k < count; k++) {
        js_text_t t = js_text(vm, args[-k]);
        if (k == count - 1) {
            *to++ = ')';
            *to++ = '{';
        }
        memcpy(to, t.p, t.n);
        to += t.n;
        *to++ = k == count - 1 ? '\n' : ',';
    }
    *to = '}';
    cell(vm, f)[FUNCTION_INFO] = info;
    vm->source[i] = (js_source_t){.src = copy + 4, .size = n - 1, .cell = from_cell(vm, copy)};
    return f;
}

FUNCTION(function_text)
{
    val_t f = args[2], name = NAME(NAME_EMPTY), behind = V_NONE;
    js_found_t found;
    bool method = false;
    if (!js_callable(vm, f))
        return js_refuse(vm, E_NOT_FUNCTION, f);
    if (is_kind(vm, f, C_FUNCTION)) {
        const js_info_t *info = (const void *)cell(vm, cell(vm, f)[FUNCTION_INFO]);
        uint32_t at = info->at & 0xffffff, end = info->behind & 0xffffff;
        name = NAME(info->name);
        method = info->behind >> 24 & F_METHOD;
        if (end > at) { /* The text stays where it is. */
            behind = js_intern(vm, vm->source[info->at >> 24].src + at, end - at, info->at, 0);
            if (!behind || info->behind >> 24 & F_ARROW)
                return behind;
        }
    } else if (js_lookup(vm, f, NAME(A_name), &found) && is_string(vm, found.value))
        name = found.value;
    if (vm->step)
        return V_NONE;
    val_t text[] = {method ? NAME(NAME_EMPTY) : js_string(vm, "function ", 9), name,
                    behind ? behind : js_string(vm, "() { [native code] }", 20)};
    return joined(vm, text, 3);
}

/* --- Arrays --- */

static val_t *items(const js_vm_t *vm, val_t array)
{
    return cell(vm, cell(vm, array)[ARRAY_ITEMS]) + 1;
}

/* An array with room for all of its `n` values, which are there as holes. */
static val_t array_with(js_vm_t *vm, uint32_t n)
{
    val_t array = js_array(vm, n);
    if (array)
        cell(vm, array)[ARRAY_LENGTH] = from_int((int32_t)n);
    return array;
}

FUNCTION(array)
{
    val_t array;
    if (count == 1 && is_number(vm, args[0])) {
        double n = js_double(vm, args[0]);
        if (n < 0 || n != floor(n) || n >= 1 << 30)
            return js_refuse(vm, E_LENGTH, V_NONE);
        array = js_array(vm, 0);
        if (array)
            js_set_length(vm, array, (uint32_t)n);
        return array;
    }
    array = js_array(vm, (uint32_t)count);
    for (int i = 0; i < count && array; i++)
        js_append(vm, array, args[-i]);
    return array;
}

FUNCTION(is_array)
{
    return BOOL(is_kind(vm, args[0], C_ARRAY));
}

FUNCTION(push)
{
    uint32_t n = length_of(vm, args[2]);
    for (int i = 0; i < count; i++)
        if (!js_append(vm, args[2], args[-i])) {
            js_set_length(vm, args[2], n);
            return V_NONE;
        }
    return from_int((int32_t)length_of(vm, args[2]));
}

FUNCTION(pop)
{
    uint32_t n = length_of(vm, args[2]);
    val_t v = n ? js_item(vm, cell(vm, args[2]), n - 1) : V_NONE;
    if (n)
        js_set_length(vm, args[2], n - 1);
    return v ? v : V_UNDEFINED;
}

/* Fills an array up to its length, so that its values can be moved. */
static bool whole(js_vm_t *vm, val_t array, uint32_t length)
{
    return !length || js_item(vm, cell(vm, array), length - 1) ||
           js_array_set(vm, array, length - 1, V_NONE);
}

FUNCTION(shift)
{
    uint32_t n = length_of(vm, args[2]);
    if (!n)
        return V_UNDEFINED;
    if (!whole(vm, args[2], n))
        return V_NONE;
    val_t *p = items(vm, args[2]), v = *p;
    memmove(p, p + 1, 4 * (n - 1));
    p[n - 1] = V_NONE;
    cell(vm, args[2])[ARRAY_LENGTH] = from_int((int32_t)n - 1);
    vm->charge += (int32_t)(n / 64);
    return v ? v : V_UNDEFINED;
}

FUNCTION(unshift)
{
    uint32_t n = length_of(vm, args[2]), more = (uint32_t)count;
    if (!more)
        return from_int((int32_t)n);
    if (!whole(vm, args[2], n) || !js_array_set(vm, args[2], n + more - 1, V_NONE)) {
        js_set_length(vm, args[2], n);
        return V_NONE;
    }
    val_t *p = items(vm, args[2]);
    memmove(p + more, p, 4 * n);
    for (uint32_t i = 0; i < more; i++)
        p[i] = args[-(int)i];
    vm->charge += (int32_t)(n / 64);
    return from_int((int32_t)(n + more));
}

FUNCTION(slice)
{
    uint32_t from, to;
    uint32_t n = length_of(vm, args[2]);
    if (!place_argument(vm, args, 0, n, 0, &from) || !place_argument(vm, args, 1, n, n, &to))
        return V_NONE;
    val_t array = array_with(vm, to > from ? to - from : 0);
    for (uint32_t i = from; i < to && array; i++)
        items(vm, array)[i - from] = js_item(vm, cell(vm, args[2]), i);
    vm->charge += to > from ? (int32_t)((to - from) / 32) : 0;
    return array;
}

FUNCTION(splice)
{
    uint32_t from, gone;
    double x = 0;
    uint32_t n = length_of(vm, args[2]), new = count > 2 ? (uint32_t)count - 2 : 0;
    if (!place_argument(vm, args, 0, n, 0, &from) || !js_to_number(vm, &args[-1], &x))
        return V_NONE;
    gone = !count ? 0 : count < 2 || x > n - from ? n - from : x > 0 ? (uint32_t)x : 0;
    uint32_t left = n - gone + new;
    if (!whole(vm, args[2], n) || (left > n && !js_array_set(vm, args[2], left - 1, V_NONE))) {
        js_set_length(vm, args[2], n);
        return V_NONE;
    }
    val_t array = array_with(vm, gone);
    if (!array) {
        js_set_length(vm, args[2], n);
        return V_NONE;
    }
    val_t *p = n || left ? items(vm, args[2]) : NULL;
    if (gone)
        memcpy(items(vm, array), p + from, 4 * gone);
    if (n > from + gone)
        memmove(p + from + new, p + from + gone, 4 * (n - from - gone));
    for (uint32_t i = 0; i < new; i++)
        p[from + i] = args[-2 - (int)i];
    js_set_length(vm, args[2], left);
    vm->charge += (int32_t)(n / 64);
    return array;
}

FUNCTION(concat)
{
    uint32_t n = 0, at = 0;
    for (int i = -1; i < count; i++) {
        val_t v = i < 0 ? args[2] : args[-i];
        n += is_kind(vm, v, C_ARRAY) || i < 0 ? length_of(vm, v) : 1;
    }
    val_t array = array_with(vm, n);
    if (!array || !n)
        return array;
    val_t *to = items(vm, array);
    for (int i = -1; i < count; i++) {
        val_t v = i < 0 ? args[2] : args[-i];
        if (!is_kind(vm, v, C_ARRAY) && i >= 0)
            to[at++] = v;
        else
            for (uint32_t j = 0; j < length_of(vm, v); j++)
                to[at++] = js_item(vm, cell(vm, v), j);
    }
    vm->charge += (int32_t)(n / 32);
    return array;
}

static val_t join(js_vm_t *vm, val_t *args, val_t between)
{
    char number[32];
    if (is_string(vm, args[2])) /* js_replace put the result there. */
        return args[2];
    js_text_t gap = js_text(vm, between);
    /* Behind the places that there are only the gaps come. */
    uint32_t length = length_of(vm, args[2]), n = js_used(vm, cell(vm, args[2])), size = 0;
    uint64_t gaps = (uint64_t)(length - n) * gap.n;
    if (gaps >= vm->size) {
        js_dead(vm, "out of memory");
        return V_NONE;
    }
    bool wide = gap.wide;
    uint32_t *all = NULL;
    /* First how long it gets, then the text itself. */
    for (;;) {
        char *to = all ? (char *)(all + 1) : NULL;
        for (uint32_t i = 0; i < n; i++) {
            val_t v = js_item(vm, cell(vm, args[2]), i);
            js_text_t t = {"", 0, false};
            if (is_thing(vm, v))
                return js_replace(vm, &args[2], LIB_join, between), V_NONE;
            if (is_symbol(v))
                return js_refuse(vm, E_SYMBOL, NAME(A_string));
            if (is_string(vm, v)) {
                if (!js_flat(vm, &items(vm, args[2])[i]))
                    return V_NONE;
                t = js_text(vm, items(vm, args[2])[i]);
            } else if (is_number(vm, v))
                t = (js_text_t){number, js_print_number(js_double(vm, v), number), false};
            else if (v == V_TRUE || v == V_FALSE)
                t = js_name_text(vm, v == V_TRUE ? A_true : A_false);
            if (all) {
                if (i) {
                    memcpy(to, gap.p, gap.n);
                    to += gap.n;
                }
                memcpy(to, t.p, t.n);
                to += t.n;
            } else {
                size += t.n + (i ? gap.n : 0);
                wide = wide || t.wide;
                if (size >= vm->size) {
                    js_dead(vm, "out of memory");
                    return V_NONE;
                }
            }
        }
        if (all) {
            for (uint32_t i = n ? n : 1; gap.n && i < length; i++, to += gap.n)
                memcpy(to, gap.p, gap.n);
            break;
        }
        if (!n && length)
            gaps -= gap.n;
        size += (uint32_t)gaps;
        if (!size)
            return NAME(NAME_EMPTY);
        if (!(all = js_bytes(vm, C_STRING, size)))
            return V_NONE;
        if (wide)
            *all |= HEAD_BIT;
        vm->charge += (int32_t)(n / 8);
    }
    return from_cell(vm, all);
}

/* $join(array) says whether the array is not in the middle of its join() already, as one that holds
 * itself would be. $join() ends the last one. */
FUNCTION(joining)
{
    val_t *root = &vm->root[ROOT_JOINS];
    if (*root == V_UNDEFINED && !(*root = js_array(vm, 0))) {
        *root = V_UNDEFINED;
        return V_NONE;
    }
    uint32_t n = length_of(vm, *root);
    if (!count)
        return js_set_length(vm, *root, n ? n - 1 : 0) ? V_TRUE : V_NONE;
    for (uint32_t i = 0; i < n; i++)
        if (js_item(vm, cell(vm, *root), i) == args[0])
            return V_FALSE;
    return js_append(vm, *root, args[0]) ? V_TRUE : V_NONE;
}

FUNCTION(join)
{
    if (args[1] == NATIVE(FN_array_text) || args[0] == V_UNDEFINED)
        args[0] = NAME(',');
    return js_to_string(vm, &args[0]) ? join(vm, args, args[0]) : V_NONE;
}

FUNCTION(reverse)
{
    uint32_t n = length_of(vm, args[2]);
    if (!whole(vm, args[2], n))
        return V_NONE;
    for (uint32_t i = 0; i < n / 2; i++) {
        val_t *p = items(vm, args[2]), v = p[i];
        p[i] = p[n - 1 - i];
        p[n - 1 - i] = v;
    }
    vm->charge += (int32_t)(n / 32);
    return args[2];
}

enum { MOST_WORK = 1 << 21 }; /* bytes that one search compares */

FUNCTION(index_of)
{
    /* $find(what, 0, array) is how Map and Set look, which find NaN as well. */
    const bool finds = args[1] == NATIVE(FN_find), includes = args[1] != NATIVE(FN_index_of);
    val_t what = args[0], *const at = &args[finds ? -2 : 2];
    if (!is_kind(vm, *at, C_ARRAY) && finds)
        return js_refuse(vm, E_NOT_THIS, *at);
    uint32_t i, length = length_of(vm, *at), n = js_used(vm, cell(vm, *at)), from, work = 0;
    if (!place_argument(vm, args, 1, length, 0, &from))
        return V_NONE;
    for (i = from; i < n; i++) {
        val_t v = js_item(vm, cell(vm, *at), i);
        bool same = false;
        if (v != what && v && !is_cell(v) && !is_cell(what))
            continue;
        /* Long strings that differ at the end only could take seconds. */
        if (v && v != what && is_string(vm, v) && is_string(vm, what)) {
            uint32_t size = js_text(vm, v).n;
            work += size == js_text(vm, what).n ? size : 0;
            if (work > MOST_WORK)
                return js_refuse(vm, E_LONG, V_NONE);
        }
        if (!v)
            same = includes && !finds && what == V_UNDEFINED;
        else if (!js_same(vm, &items(vm, *at)[i], &what, &same))
            return V_NONE;
        if (!same && includes && v && is_number(vm, v) && is_number(vm, what))
            same = isnan(js_double(vm, v)) && isnan(js_double(vm, what));
        if (same)
            break;
    }
    if (i >= n && includes && !finds && what == V_UNDEFINED && from < length && n < length)
        return V_TRUE;
    vm->charge += i > from ? (int32_t)((i - from) / 16 + work / 64) : 0;
    return includes && !finds ? BOOL(i < n) : from_int(i < n ? (int32_t)i : -1);
}

/* --- What goes over values --- */

enum { OF_KEYS, OF_VALUES, OF_ENTRIES };

static val_t cursor(js_vm_t *vm, val_t of, int what)
{
    val_t proto = js_builtin(vm, B_CURSOR_PROTO);
    val_t v = proto ? js_object(vm, C_CURSOR, CURSOR_WORDS, proto) : V_NONE;
    if (v) {
        uint32_t *p = cell(vm, v);
        p[CURSOR_OF] = of;
        p[CURSOR_AT] = from_int(0);
        p[CURSOR_WHAT] = from_int(what);
    }
    return v;
}

FUNCTION(array_keys)
{
    return cursor(vm, args[2], (int)(args[1] >> 8) - FN_array_keys);
}

val_t js_cursor_next(js_vm_t *vm, uint32_t *p)
{
    uint32_t i = (uint32_t)to_int(p[CURSOR_AT]), step = 1;
    val_t of = p[CURSOR_OF], v;
    int what = to_int(p[CURSOR_WHAT]);
    if (of == V_UNDEFINED) /* It came to the end before. */
        return V_NONE;
    if (is_string(vm, of)) {
        js_text_t t = js_text(vm, of);
        const char *at = t.p + i;
        if (i < t.n) {
            js_letter_at(&at);
            step = (uint32_t)(at - t.p) - i;
            step = step < t.n - i ? step : t.n - i;
        }
        v = i < t.n ? js_string(vm, t.p + i, step) : V_NONE;
    } else if (i >= length_of(vm, of))
        v = V_NONE;
    else {
        v = what == OF_KEYS ? from_int((int32_t)i) : js_item(vm, cell(vm, of), i);
        v = v ? v : V_UNDEFINED;
        if (what == OF_ENTRIES) {
            val_t pair = array_with(vm, 2);
            if (pair) {
                items(vm, pair)[0] = from_int((int32_t)i);
                items(vm, pair)[1] = v;
            }
            v = pair;
        }
    }
    if (v)
        p[CURSOR_AT] = from_int((int32_t)(i + step));
    else if (!vm->step)
        p[CURSOR_OF] = V_UNDEFINED;
    return v;
}

val_t js_result(js_vm_t *vm, val_t v, bool end)
{
    val_t o = new_object(vm, B_OBJECT_PROTO);
    if (!o || !js_expect(vm, o, 2))
        return V_NONE;
    js_define(vm, o, NAME(A_value), v, 0);
    js_define(vm, o, NAME(A_done), BOOL(end), 0);
    return o;
}

FUNCTION(next)
{
    val_t o = js_result(vm, V_UNDEFINED, true),
          v = o ? js_cursor_next(vm, cell(vm, args[2])) : V_NONE;
    if (v) {
        js_define(vm, o, NAME(A_value), v, 0);
        js_define(vm, o, NAME(A_done), V_FALSE, 0);
    }
    return vm->step ? V_NONE : o;
}

/* --- Strings --- */

static val_t symbol_text(js_vm_t *vm, val_t symbol)
{
    js_text_t t = js_text(vm, symbol);
    val_t text[] = {js_string(vm, "Symbol(", 7), js_string(vm, t.p, t.n), NAME(')')};
    return text[0] ? joined(vm, text, 3) : V_NONE;
}

FUNCTION(string)
{
    val_t v = NAME(NAME_EMPTY);
    bool new = vm->root[ROOT_TARGET] != V_UNDEFINED;
    if (count) {
        if (!new && is_symbol(args[0]))
            return symbol_text(vm, args[0]);
        if (!js_to_string(vm, &args[0]))
            return V_NONE;
        v = args[0];
    }
    return new ? wrapped(vm, B_STRING_PROTO, v) : v;
}

FUNCTION(from_char_code) /* and fromCodePoint() */
{
    const uint32_t most = args[1] == NATIVE(FN_from_char_code) ? 0xffff : 0x1fffff;
    double x;
    for (int i = 0; i < count; i++)
        if (!is_int(args[-i]) && (!js_to_number(vm, &args[-i], &x) ||
                                  !(args[-i] = from_int(js_bits(x) & (int32_t)most))))
            return V_NONE;
    uint32_t *all = js_bytes(vm, C_STRING, 4 * (uint32_t)count), n = 0;
    if (!all)
        return V_NONE;
    char *to = (char *)(all + 1);
    for (int i = 0; i < count; i++) {
        uint32_t more = js_utf8((uint32_t)to_int(args[-i]) & most, to + n);
        n = js_join_halves(to, n, more);
    }
    return js_cut(vm, all, to, n);
}

FUNCTION(char_at)
{
    double x = 0;
    if (!js_to_number(vm, &args[0], &x))
        return V_NONE;
    x = isnan(x) ? 0 : trunc(x);
    if (x < 0 || x >= js_length(vm, args[2]))
        return NAME(NAME_EMPTY);
    return js_slice(vm, args[2], (uint32_t)x, (uint32_t)x + 1);
}

FUNCTION(char_code_at)
{
    double x = 0;
    if (!js_to_number(vm, &args[0], &x))
        return V_NONE;
    x = isnan(x) ? 0 : trunc(x);
    int unit = x < 0 || x >= 1 << 30 ? -1 : js_unit(vm, args[2], (uint32_t)x);
    return unit < 0 ? js_number(vm, (double)NAN) : from_int(unit);
}

/* The same for something long, where trying each place by itself could take seconds: the sums of
 * all pieces of that length, each from the one before. */
static const char *find_long(const char *p, const char *end, js_text_t what, uint32_t factor)
{
    uint32_t sum = 0, want = 0, first = 1;
    for (uint32_t i = 0; i < what.n; i++) {
        want = want * factor + (uint8_t)what.p[i];
        sum = sum * factor + (uint8_t)p[i];
        first = i ? first * factor : first;
    }
    for (;; p++) {
        if (sum == want && !memcmp(p, what.p, what.n))
            return p;
        if ((size_t)(end - p) <= what.n)
            return NULL;
        sum = (sum - (uint8_t)*p * first) * factor + (uint8_t)p[what.n];
    }
}

/* Where `what` is in a text from p on, or NULL. */
static const char *find_text(const js_vm_t *vm, const char *p, const char *end, js_text_t what)
{
    enum { LONG = 32 };
    if (!what.n)
        return p;
    if ((size_t)(end - p) >= what.n && what.n > LONG) /* A script cannot know the factor. */
        return find_long(p, end, what, (vm->random | 5) & ~2u);
    while ((size_t)(end - p) >= what.n &&
           (p = memchr(p, *what.p, (size_t)(end - p) - what.n + 1))) {
        if (!memcmp(p, what.p, what.n))
            return p;
        p++;
    }
    return NULL;
}

FUNCTION(string_index_of) /* includes(), startsWith(), endsWith() and lastIndexOf() */
{
    const unsigned id = args[1] >> 8;
    uint32_t from;
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    uint32_t n = js_length(vm, args[2]);
    if (is_int(args[-1]) && to_int(args[-1]) < 0)
        args[-1] = from_int(0);
    if (!place_argument(vm, args, 1, n, id >= FN_ends_with ? n : 0, &from))
        return V_NONE;
    js_text_t t = js_text(vm, args[2]), what = js_text(vm, args[0]);
    vm->charge += (int32_t)(t.n / 64);
    const char *p = t.p + js_byte_of(vm, args[2], from), *const end = t.p + t.n, *at = NULL;
    if (id == FN_starts_with || id == FN_ends_with) {
        uint32_t room = (uint32_t)(id == FN_ends_with ? p - t.p : end - p);
        p -= id == FN_ends_with ? what.n : 0;
        return BOOL(room >= what.n && !memcmp(p, what.p, what.n));
    }
    if (id == FN_string_last_index_of)
        for (const char *next = t.p; (next = find_text(vm, next, end, what)) && next <= p; next++)
            at = next;
    else
        at = find_text(vm, p, end, what);
    return id == FN_string_includes
               ? BOOL(at)
               : from_int(at ? (int32_t)js_units(vm, args[2], (uint32_t)(at - t.p)) : -1);
}

FUNCTION(string_slice) /* substr(), and $slice(s, from, to) */
{
    uint32_t from, to;
    double x;
    const bool given = args[1] == NATIVE(FN_cut);
    val_t text = args[given ? 0 : 2];
    uint32_t n = js_length(vm, text);
    if (!place_argument(vm, args - given, 0, n, 0, &from))
        return V_NONE;
    if (args[1] == NATIVE(FN_substr) && args[-1] != V_UNDEFINED) {
        if (!js_to_number(vm, &args[-1], &x))
            return V_NONE;
        to = x > 0 ? x < n - from ? from + (uint32_t)x : n : from;
    } else if (!place_argument(vm, args - given, 1, n, n, &to))
        return V_NONE;
    return js_slice(vm, text, from, to);
}

FUNCTION(trim) /* trimStart() and trimEnd() */
{
    js_text_t t = js_text(vm, args[2]);
    const char *p = t.p, *end = p + t.n, *before;
    if (args[1] != NATIVE(FN_trim_end))
        p = js_skip_space(p, end);
    if (args[1] != NATIVE(FN_trim_start))
        while (end > p && (before = js_space_before(p, end)) != end)
            end = before;
    return js_string(vm, p, (uint32_t)(end - p));
}

FUNCTION(lower) /* and toUpperCase() */
{
    js_text_t t = js_text(vm, args[2]);
    const char *p = t.p, *const end = p + t.n;
    uint32_t *all = js_bytes(vm, C_STRING, t.n);
    if (!all)
        return V_NONE;
    for (char *to = (char *)(all + 1), text[4]; p < end;) {
        const char *from = p;
        uint32_t size = js_utf8(js_case(js_letter_at(&p), args[1] == NATIVE(FN_upper)), text);
        p = p < end ? p : end;
        /* A page can have any bytes, and what is no letter stays. */
        memcpy(to, size == (uint32_t)(p - from) ? text : from, (size_t)(p - from));
        to += p - from;
    }
    vm->charge += (int32_t)t.n / 4;
    return js_cut(vm, all, (char *)(all + 1), t.n);
}

FUNCTION(string_concat)
{
    val_t all = args[2];
    for (int i = 0; i < count; i++)
        if (!js_to_string(vm, &args[-i]))
            return V_NONE;
    for (int i = 0; i < count && all; i++)
        all = js_concat(vm, all, args[-i]);
    return all;
}

FUNCTION(substring)
{
    uint32_t at[2];
    uint32_t n = js_length(vm, args[2]);
    for (int i = 0; i < 2; i++) {
        double x = i ? n : 0;
        if (args[-i] != V_UNDEFINED && !js_to_number(vm, &args[-i], &x))
            return V_NONE;
        at[i] = !(x > 0) ? 0 : x > n ? n : (uint32_t)x;
    }
    return js_slice(vm, args[2], at[0] < at[1] ? at[0] : at[1], at[0] < at[1] ? at[1] : at[0]);
}

FUNCTION(split)
{
    double x = 4294967295.0;
    if (args[-1] != V_UNDEFINED && !js_to_number(vm, &args[-1], &x))
        return V_NONE;
    uint32_t limit = (uint32_t)js_bits(x);
    val_t array = js_array(vm, 1);
    if (!array || !limit)
        return array;
    if (args[0] == V_UNDEFINED)
        return js_append(vm, array, args[2]) ? array : V_NONE;
    if (is_kind(vm, args[0], C_REGEX))
        return become(args, LIB_split);
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    js_text_t t = js_text(vm, args[2]), by = js_text(vm, args[0]);
    vm->charge += (int32_t)(t.n / 16);
    if (!by.n) {
        uint32_t n = js_length(vm, args[2]);
        for (uint32_t i = 0; i < n && i < limit; i++) {
            val_t v = js_slice(vm, args[2], i, i + 1);
            if (!v || !js_append(vm, array, v))
                return V_NONE;
        }
        return array;
    }
    const char *p = t.p, *end = t.p + t.n, *at;
    for (; limit; limit--, p = at + by.n) {
        at = find_text(vm, p, end, by);
        val_t v = js_string(vm, p, (uint32_t)((at ? at : end) - p));
        if (!v || !js_append(vm, array, v))
            return V_NONE;
        if (!at)
            break;
    }
    return array;
}

/* What stands in `new String(...)` and the like, or the value itself. */
static val_t inside(const js_vm_t *vm, val_t v)
{
    return is_kind(vm, v, C_WRAPPER) ? cell(vm, v)[WRAPPER_VALUE] : v;
}

FUNCTION(string_text)
{
    val_t v = inside(vm, args[2]);
    return is_string(vm, v) ? v : js_refuse(vm, E_NOT_THIS, v);
}

FUNCTION(string_values)
{
    return cursor(vm, args[2], OF_VALUES);
}

/* --- Numbers, truths and symbols --- */

FUNCTION(number)
{
    double x = 0;
    if (count && !js_to_number(vm, &args[0], &x))
        return V_NONE;
    val_t v = js_number(vm, x);
    return !v || vm->root[ROOT_TARGET] == V_UNDEFINED ? v : wrapped(vm, B_NUMBER_PROTO, v);
}

/* With another base than 10. Behind the point come as many digits as the number has bits for. */
static val_t in_base(js_vm_t *vm, double x, unsigned base)
{
    enum { WHOLE = 1100, ALL = WHOLE + 80 };
    static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    uint32_t *cell_at = js_bytes(vm, C_STRING, ALL), from = WHOLE, to = WHOLE;
    if (!cell_at)
        return V_NONE;
    char *p = (char *)(cell_at + 1);
    double whole_part = floor(fabs(x)), part = fabs(x) - whole_part;
    if (part > 0)
        p[to++] = '.';
    for (double rest = part / 0x1p53; part > rest && to < ALL; rest *= base) {
        part *= base;
        p[to++] = digits[(unsigned)part];
        part -= floor(part);
    }
    do {
        double digit = fmod(whole_part, base);
        p[--from] = digits[(unsigned)digit];
        whole_part = (whole_part - digit) / base;
    } while (whole_part > 0);
    if (x < 0)
        p[--from] = '-';
    return js_cut(vm, cell_at, p + from, to - from);
}

FUNCTION(number_text)
{
    char text[32];
    val_t v = inside(vm, args[2]);
    double base = 10;
    if (!is_number(vm, v))
        return js_refuse(vm, E_NOT_THIS, v);
    if (args[0] != V_UNDEFINED && !js_to_number(vm, &args[0], &base))
        return V_NONE;
    if (!(base >= 2 && base < 37))
        return js_refuse(vm, E_RANGE, V_NONE);
    double x = js_double(vm, v);
    if ((unsigned)base == 10 || !isfinite(x))
        return js_string(vm, text, js_print_number(x, text));
    return in_base(vm, x, (unsigned)base);
}

/* The digits of x in `out`, without zeros in front and rounded, of two that are as near to the
 * larger one: `count` digits, or with `behind` as many as stand up to that place behind the point.
 * `point`: how many of them are in front of it, less than 0 for zeros behind it. snprintf of the
 * device has no %f and ends at 17 digits. */
enum { EXACT = 320 };
static int exact(double x, char out[EXACT], int count, bool behind, int *point)
{
    /* x with all its bits. The point is in front of w[WHOLE], and the last bit is 2^-1088. */
    enum { WHOLE = 32, WORDS = WHOLE + 34 };
    uint32_t w[WORDS] = {0};
    uint64_t bits, rest;
    memcpy(&bits, &x, sizeof bits);
    const int power = (int)(bits >> 52 & 0x7ff), shift = power ? power + 13 : 14, by = shift % 32;
    int n = 0, at = WORDS - 1 - shift / 32, from = at > 1 ? at - 2 : 0;
    bits = (bits & 0xfffffffffffff) | (uint64_t)(power != 0) << 52;
    rest = (bits & 0xffffffff) << by;
    w[at] = (uint32_t)rest;
    rest = (rest >> 32) + (bits >> 32 << by);
    w[at - 1] = (uint32_t)rest;
    if (rest >> 32)
        w[at - 2] = (uint32_t)(rest >> 32);
    for (; from < WHOLE; from += !w[from]) {
        if (!w[from])
            continue;
        rest = 0;
        for (int i = from; i < WHOLE; i++) {
            rest = rest << 32 | w[i];
            w[i] = (uint32_t)(rest / 10);
            rest %= 10;
        }
        out[EXACT - ++n] = (char)('0' + rest);
    }
    memmove(out, out + EXACT - n, (size_t)n);
    *point = n;
    for (int i = 0; behind ? i <= count : n <= count; i++) {
        rest = 0;
        for (int k = WORDS; k-- > WHOLE; rest >>= 32) {
            rest += (uint64_t)w[k] * 10;
            w[k] = (uint32_t)rest;
        }
        if (n || rest || !x)
            out[n++] = (char)('0' + rest);
        else
            --*point;
    }
    *point += !x && !behind;
    count += behind ? *point : 0;
    if (count < 0 || out[count] < '5')
        return count > 0 ? count : 0;
    for (n = count; n && out[n - 1] == '9'; n--)
        ;
    if (n)
        out[n - 1]++;
    else {
        out[n++] = '1';
        ++*point;
        count += behind;
    }
    memset(out + n, '0', (size_t)(count - n));
    return count;
}

FUNCTION(to_fixed) /* and toPrecision() */
{
    char text[EXACT], out[128], *to = out;
    const bool all = args[1] == NATIVE(FN_to_precision); /* The digits before the point count. */
    val_t v = inside(vm, args[2]);
    double digits = 0;
    if (args[0] != V_UNDEFINED && !js_to_number(vm, &args[0], &digits))
        return V_NONE;
    if (!is_number(vm, v) || !(digits >= 0 && digits <= 100))
        return js_refuse(vm, E_RANGE, V_NONE);
    const double x = js_double(vm, v);
    if (!(fabs(x) < (all ? INFINITY : 1e21)) || (all && digits < 1))
        return js_string(vm, out, js_print_number(x, out));
    int point, least = (int)digits;
    const int n = exact(fabs(x), text, least, !all, &point), power = point - 1;
    const bool far = all && (power < -6 || power >= least);
    if (far)
        point = 1;
    least = all ? least - point : least;
    if (x < 0)
        *to++ = '-';
    for (int i = point > 1 ? point - 1 : 0; i >= -least; i--) {
        const int at = point - 1 - i;
        if (i == -1)
            *to++ = '.';
        *to++ = at >= 0 && at < n ? text[at] : '0';
    }
    if (far)
        to += snprintf(to, 8, power < 0 ? "e%d" : "e+%d", power);
    return js_string(vm, out, (uint32_t)(to - out));
}

FUNCTION(number_value)
{
    val_t v = inside(vm, args[2]);
    return is_number(vm, v) ? v : js_refuse(vm, E_NOT_THIS, v);
}

FUNCTION(boolean)
{
    val_t v = BOOL(js_truth(vm, args[0]));
    return vm->root[ROOT_TARGET] == V_UNDEFINED ? v : wrapped(vm, B_BOOLEAN_PROTO, v);
}

FUNCTION(boolean_value)
{
    val_t v = inside(vm, args[2]);
    return v == V_TRUE || v == V_FALSE ? v : js_refuse(vm, E_NOT_THIS, v);
}

FUNCTION(boolean_text)
{
    val_t v = js_n_boolean_value(vm, args, 0);
    return v ? NAME(v == V_TRUE ? A_true : A_false) : v;
}

FUNCTION(symbol)
{
    if (args[0] == V_UNDEFINED)
        return js_symbol(vm, NAME(NAME_EMPTY));
    return js_to_string(vm, &args[0]) ? js_symbol(vm, args[0]) : V_NONE;
}

FUNCTION(symbol_for)
{
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    val_t v = js_intern(vm, t.p, t.n, ~0u, NAME_SHARED | NAME_IS_SYMBOL);
    return v ? v | V_SYMBOL : v;
}

FUNCTION(symbol_text)
{
    val_t v = inside(vm, args[2]);
    return is_symbol(v) ? symbol_text(vm, v) : js_refuse(vm, E_NOT_THIS, v);
}

FUNCTION(description)
{
    val_t v = inside(vm, args[2]);
    if (!is_symbol(v))
        return js_refuse(vm, E_NOT_THIS, v);
    js_text_t t = js_text(vm, v);
    return js_string(vm, t.p, t.n);
}

/* --- Regular expressions --- */

FUNCTION(regexp)
{
    val_t from = args[0];
    js_text_t flags = {"", 0, false};
    if (is_kind(vm, from, C_REGEX)) {
        if (args[-1] == V_UNDEFINED)
            return js_copy_regex(vm, from);
        args[0] = cell(vm, from)[REGEX_PATTERN];
    } else if (from == V_UNDEFINED)
        args[0] = NAME(NAME_EMPTY);
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    if (args[-1] != V_UNDEFINED) {
        if (!js_to_string(vm, &args[-1]))
            return V_NONE;
        flags = js_text(vm, args[-1]);
    }
    return js_regex(vm, args[0], flags);
}

/* What exec() gives: an array with the text of each group, and where it was. */
static val_t match_array(js_vm_t *vm, val_t text, const uint32_t *slot, uint32_t groups)
{
    val_t all = js_array(vm, groups);
    for (uint32_t i = 0; i < groups && all; i++, slot += 2) {
        val_t v = V_UNDEFINED;
        if (slot[0] != ~0u && slot[1] != ~0u)
            v = js_string(vm, js_text(vm, text).p + slot[0], slot[1] - slot[0]);
        if (!v || !js_append(vm, all, v))
            return V_NONE;
    }
    slot -= 2 * groups;
    return all && js_expect(vm, all, 2) &&
                   js_define(vm, all, NAME(A_index), from_int((int32_t)js_units(vm, text, *slot)),
                             0) &&
                   js_define(vm, all, NAME(A_input), text, 0)
               ? all
               : V_NONE;
}

/* What exec() gives from the unit `from` of a text on, or whether there is a match. Then `behind`
 * is where that ends. `what` can be a string as well. */
static val_t find_match(js_vm_t *vm, val_t what, val_t text, uint32_t from, bool test,
                        val_t *behind)
{
    uint32_t pair[2], groups = 1;
    const uint32_t *slot = NULL;
    val_t v = test ? V_FALSE : V_NULL;
    if (from <= js_length(vm, text)) {
        js_text_t t = js_text(vm, text);
        from = js_byte_of(vm, text, from);
        if (is_kind(vm, what, C_REGEX)) {
            slot = js_search(vm, what, text, from);
            groups = js_regex_flags(vm, what) >> 8;
            if (vm->step)
                return V_NONE;
        } else {
            const char *p = find_text(vm, t.p + from, t.p + t.n, js_text(vm, what));
            vm->charge += (int32_t)(t.n - from) / 64;
            pair[0] = (uint32_t)(p - t.p);
            pair[1] = pair[0] + js_text(vm, what).n;
            slot = p ? pair : NULL;
        }
    }
    *behind = from_int(slot ? (int32_t)js_units(vm, text, slot[1]) : 0);
    if (slot)
        v = test ? V_TRUE : match_array(vm, text, slot, groups);
    js_set_limit(vm);
    return v;
}

FUNCTION(exec) /* and test() */
{
    val_t regex = args[2], behind;
    js_found_t last = {from_int(0), 0};
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    const bool goes_on = js_regex_flags(vm, regex) & (JS_RE_ALL_OF_TEXT | JS_RE_HERE);
    if (goes_on)
        js_lookup(vm, regex, NAME(A_lastIndex), &last);
    val_t v = find_match(vm, regex, args[0], (uint32_t)to_int(last.value),
                         args[1] == NATIVE(FN_test), &behind);
    return v && (!goes_on || js_define(vm, regex, NAME(A_lastIndex), behind, KEY_HIDDEN)) ? v
                                                                                          : V_NONE;
}

/* $exec(what, text, from) */
FUNCTION(exec_from)
{
    val_t behind;
    return find_match(vm, args[0], args[-1], (uint32_t)to_int(args[-2]), false, &behind);
}

/* Whether a regular expression goes over all of a text. undefined when it is none. */
FUNCTION(goes_over)
{
    return is_kind(vm, args[0], C_REGEX) ? BOOL(js_regex_flags(vm, args[0]) & JS_RE_ALL_OF_TEXT)
                                         : V_UNDEFINED;
}

/* source, flags, and the flags by their names */
FUNCTION(source)
{
    static const char letters[] = JS_RE_LETTERS;
    const unsigned id = args[1] >> 8, bits = js_regex_flags(vm, args[2]);
    val_t source = cell(vm, args[2])[REGEX_PATTERN];
    char text[sizeof letters];
    uint32_t n = 0;
    if (id == FN_source)
        return source == NAME(NAME_EMPTY) ? js_string(vm, "(?:)", 4) : source;
    if (id != FN_flags)
        return BOOL(bits & (id == FN_global        ? JS_RE_ALL_OF_TEXT
                            : id == FN_ignore_case ? JS_RE_FOLD
                                                   : JS_RE_LINES));
    for (unsigned i = 0; i < sizeof letters - 1; i++)
        if (bits >> i & 1)
            text[n++] = letters[i];
    return js_string(vm, text, n);
}

/* $fill(to, match): what the second argument of replace() stands for, with $& and $1 to $9 */
FUNCTION(fill)
{
    val_t *first = js_item_place(vm, cell(vm, args[-1]), 0);
    if (!js_to_string(vm, &args[0]) || !js_to_string(vm, first) || !js_room(vm, 16))
        return V_NONE;
    js_text_t to = js_text(vm, args[0]), part;
    const uint32_t *match = cell(vm, args[-1]);
    char *out = vm->free + 4;
    for (uint32_t i = 0; i < to.n; i++) {
        part = (js_text_t){to.p + i, 1, false};
        if (*part.p == '$' && i + 1 < to.n) {
            uint8_t c = (uint8_t)to.p[i + 1];
            val_t v = c == '$'                ? NAME('$')
                      : c == '&'              ? js_item(vm, match, 0)
                      : c - (unsigned)'1' < 9 ? js_item(vm, match, c - '0')
                                              : V_NONE;
            if (v) {
                part = js_text(vm, v == V_UNDEFINED ? NAME(NAME_EMPTY) : v);
                i++;
            }
        }
        if (part.n >= (size_t)(vm->limit - out)) {
            js_room(vm, (uint32_t)(vm->limit - vm->free) + part.n + 1024);
            return V_NONE;
        }
        memcpy(out, part.p, part.n);
        out += part.n;
    }
    return js_cut(vm, (uint32_t *)(void *)vm->free, vm->free + 4, (uint32_t)(out - vm->free - 4));
}

/* --- JSON --- */

/* The next letter that is no space, or 0 at the end. */
static char json_next(const char **p, const char *end)
{
    *p = js_skip_space(*p, end);
    return *p < end ? **p : 0;
}

/* A string between quotes at *p, which goes on behind it. V_NONE for a wrong one, without a step.
 */
static val_t json_string(js_vm_t *vm, const char **p, const char *end)
{
    const char *q = *p + 1, *stop = q;
    char *const all = vm->free + 4, *to = all;
    while (stop < end && *stop != '"') /* The text can be larger than the block. */
        stop += 1 + (*stop == '\\');
    if (!js_room(vm, (uint32_t)(stop - q) + 16))
        return V_NONE;
    while (q < end && *q != '"' && (uint8_t)*q >= ' ') {
        if (*q != '\\')
            *to++ = *q++;
        else if (end - q < 2 || !memchr("\"\\/bfnrtu", q[1], 9))
            return V_NONE;
        else
            to = all + js_join_halves(all, (uint32_t)(to - all), js_escape(&q, to));
    }
    if (q >= end || *q != '"')
        return V_NONE;
    *p = q + 1;
    return js_cut(vm, (uint32_t *)(void *)vm->free, all, (uint32_t)(to - all));
}

/* A string, a number or a word, in the same way. */
static val_t json_simple(js_vm_t *vm, const char **p, const char *end)
{
    static const struct {
        char text[6];
        uint8_t size, value;
    } word[] = {{"true", 4, V_TRUE}, {"false", 5, V_FALSE}, {"null", 4, V_NULL}};
    const char *from = *p, *stop;
    double x;
    if (from < end && *from == '"')
        return json_string(vm, p, end);
    for (int i = 0; i < 3; i++)
        if (end - from >= word[i].size && !memcmp(from, word[i].text, word[i].size)) {
            *p += word[i].size;
            return word[i].value;
        }
    from += from < end && *from == '-';
    if (from == end || (unsigned)(*from - '0') > 9 || !(stop = js_read_digits(from, end, &x)) ||
        (*from == '0' && stop - from > 1 && from[1] >= '0') || stop[-1] == '.')
        return V_NONE;
    x = from == *p ? x : -x;
    *p = stop;
    return js_number(vm, x);
}

/* JSON.parse() without its second argument. What is open around a value waits in an array. */
FUNCTION(json_parse)
{
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    const char *p = t.p, *const end = p + t.n;
    val_t open = js_array(vm, 0), in = V_NULL, key = V_NULL, v;
    vm->charge += (int32_t)t.n / 8;
    while (open && !vm->step) {
        char c = json_next(&p, end);
        if (is_kind(vm, in, C_OBJECT)) {
            char *const before = vm->free;
            v = c == '"' ? json_string(vm, &p, end) : V_NONE;
            const char *const behind = vm->free;
            key = v ? js_key(vm, v) : v;
            if (vm->free == behind) /* There was a name for it, which most objects share. */
                vm->free = before;
            if (!key || json_next(&p, end) != ':')
                break;
            p++;
            c = json_next(&p, end);
        }
        if (c == '[' || c == '{') {
            v = c == '[' ? js_array(vm, 0) : new_object(vm, B_OBJECT_PROTO);
            p++;
            if (json_next(&p, end) != c + 2) { /* Its first value comes. */
                if (!v || !js_append(vm, open, in) || !js_append(vm, open, key))
                    break;
                in = v;
                continue;
            }
            p++;
        } else
            v = json_simple(vm, &p, end);
        for (;;) {
            if (!v || (is_kind(vm, in, C_ARRAY)    ? !js_append(vm, in, v)
                       : is_kind(vm, in, C_OBJECT) ? !js_define(vm, in, key, v, 0)
                                                   : false))
                goto wrong;
            c = json_next(&p, end);
            if (in == V_NULL) {
                if (c || p < end)
                    goto wrong;
                return v;
            }
            p++;
            if (c == ',')
                break;
            if (c != (is_kind(vm, in, C_ARRAY) ? ']' : '}'))
                goto wrong;
            uint32_t n = length_of(vm, open) - 2;
            v = in;
            key = items(vm, open)[n + 1];
            in = items(vm, open)[n];
            js_set_length(vm, open, n);
        }
    }
wrong:
    return vm->step ? V_NONE : js_refuse(vm, E_JSON, V_NONE);
}

/* A string as it stands in JSON. */
FUNCTION(quote)
{
    static const char letters[] = "btn\0fr";
    if (!js_to_string(vm, &args[0])) /* in one piece */
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    uint32_t n = t.n + 16;
    for (uint32_t i = 0; i < t.n; i++)
        n += (uint8_t)t.p[i] < ' ' || t.p[i] == '"' || t.p[i] == '\\' ? 5 : 0;
    if (!js_room(vm, n))
        return V_NONE;
    char *to = vm->free + 4;
    *to++ = '"';
    for (uint32_t i = 0; i < t.n; i++) {
        uint8_t c = (uint8_t)t.p[i];
        if (c < ' ' || c == '"' || c == '\\') {
            *to++ = '\\';
            if (c >= ' ')
                *to++ = (char)c;
            else if (c - 8u < 6 && letters[c - 8])
                *to++ = letters[c - 8];
            else
                to += snprintf(to, 8, "u%04x", c);
        } else
            *to++ = (char)c;
    }
    *to++ = '"';
    vm->charge += (int32_t)t.n / 16;
    return js_cut(vm, (uint32_t *)(void *)vm->free, vm->free + 4, (uint32_t)(to - vm->free - 4));
}

/* --- What the library makes --- */

/* new Map() and the others like it: a function of the library fills the object. What a class that
 * extends one of them gives to it comes in call(). */
FUNCTION(map) /* and what else is made by a function of the library */
{
    const int32_t id = to_int(cell(vm, args[1])[BUILTIN_ID]);
    args[2] = new_object(vm, B_OBJECT_PROTO);
    return args[2] ? become(args, id == B_PROMISE    ? LIB_promise
                                  : id == B_EVENT    ? LIB_event
                                  : id == B_OBSERVER ? LIB_observer
                                  : id == B_PARAMS   ? LIB_params
                                  : id == B_REQUEST  ? LIB_base
                                                     : LIB_collection)
                   : V_NONE;
}

/* Puts a function behind the others that js_run() calls when the script is over. */
FUNCTION(later)
{
    val_t jobs = vm->root[ROOT_JOBS];
    if (jobs == V_UNDEFINED && !(jobs = js_array(vm, 0)))
        return V_NONE;
    vm->root[ROOT_JOBS] = jobs;
    return js_append(vm, jobs, args[0]) ? V_UNDEFINED : V_NONE;
}

/* --- Texts for addresses --- */

FUNCTION(btoa) /* and atob(). Each character of the other text is a byte. */
{
    static const char signs[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const bool back = args[1] == NATIVE(FN_atob);
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    uint32_t *copy = js_bytes(vm, C_STRING, 2 * t.n + 4), bits = 0, have = 0;
    if (!copy)
        return V_NONE;
    char *const begin = (char *)(copy + 1), *out = begin;
    for (const char *p = t.p, *const end = p + t.n; p < end;) {
        uint32_t c = (uint8_t)*p++;
        const char *at = back ? strchr(signs, (int)c) : p;
        if (back && (c == '=' || js_is_space((char)c)))
            continue;
        if (!at || !c || (!back && c >= 0xc4))
            return js_refuse(vm, E_URI, V_NONE);
        if (back)
            c = (uint32_t)(at - signs);
        else if (c >= 0x80)
            c = (c & 3) << 6 | (*p++ & 63);
        bits = bits << (back ? 6 : 8) | c;
        have += back ? 6 : 8;
        for (; back && have >= 8; have -= 8) {
            c = bits >> (have - 8) & 255;
            if (c >= 0x80)
                *out++ = (char)(0xc0 | c >> 6);
            *out++ = (char)(c < 0x80 ? c : 0x80 | (c & 63));
        }
        for (; !back && have >= 6; have -= 6)
            *out++ = signs[bits >> (have - 6) & 63];
    }
    if (!back && have)
        *out++ = signs[bits << (6 - have) & 63];
    while (!back && (out - begin) & 3)
        *out++ = '=';
    vm->charge += (int32_t)t.n / 16;
    return js_cut(vm, copy, begin, (uint32_t)(out - begin));
}

/* Behind a letter and a digit, what encodeURIComponent() leaves as it is, and then encodeURI(). */
static const char uri_plain[] = "-_.!~*'();/?:@&=+$,#";

FUNCTION(encode) /* encodeURIComponent(), encodeURI() and escape() */
{
    const bool escape = args[1] == NATIVE(FN_escape);
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    if (!js_room(vm, 3 * t.n + 16))
        return V_NONE;
    char *const all = vm->free + 4, *to = all;
    for (const char *p = t.p, *const end = p + t.n; p < end;) {
        uint32_t c = (uint8_t)*p;
        if (is_digit(*p) || (c | 32) - 'a' < 26 ||
            (escape ? memchr("@*_+-./", *p, 7)
                    : memchr(uri_plain, *p, args[1] == NATIVE(FN_encode) ? 9 : 20))) {
            *to++ = *p++;
            continue;
        }
        if (!escape) {
            if (c == 0xed && (uint8_t)p[1] >= 0xa0) /* half a letter */
                return js_refuse(vm, E_URI, V_NONE);
            p++;
        } else
            c = js_letter_at(&p);
        if (c > 0xffff) {
            to += snprintf(to, 8, "%%u%04X", (unsigned)(0xd7c0 + (c >> 10)));
            c = 0xdc00 | (c & 0x3ff);
        }
        to += snprintf(to, 8, c > 255 ? "%%u%04X" : "%%%02X", (unsigned)c);
    }
    vm->charge += (int32_t)t.n / 8;
    return js_cut(vm, (uint32_t *)(void *)vm->free, all, (uint32_t)(to - all));
}

FUNCTION(decode) /* decodeURIComponent(), decodeURI() and unescape() */
{
    const bool unescape = args[1] == NATIVE(FN_unescape);
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    if (!js_room(vm, t.n + 16))
        return V_NONE;
    char *const all = vm->free + 4, *to = all;
    for (const char *p = t.p, *const end = p + t.n; p < end;) {
        const int digits = unescape && p[1] == 'u' ? 4 : 2;
        const char *from = p + 1 + (digits == 4), *q = from;
        uint32_t c = *p == '%' && end - from >= digits ? js_hex(&q, digits) : 0;
        if (q - from != digits) {
            if (*p == '%' && !unescape)
                return js_refuse(vm, E_URI, V_NONE);
            *to++ = *p++;
        } else {
            if (unescape)
                to = all + js_join_halves(all, (uint32_t)(to - all), js_utf8(c, to));
            else if (args[1] == NATIVE(FN_decode_uri) && memchr(uri_plain + 9, (int)c, 11)) {
                memcpy(to, p, 3);
                to += 3;
            } else
                *to++ = (char)c;
            p = q;
        }
    }
    *to = 0;
    for (const char *p = all; p < to && !unescape;) { /* Only what js_utf8() writes is a letter. */
        const char *from = p;
        char same[4];
        uint32_t code = js_letter_at(&p);
        if (code >> 11 == 27 || code > 0x10ffff || js_utf8(code, same) != (uint32_t)(p - from) ||
            memcmp(from, same, (size_t)(p - from)))
            return js_refuse(vm, E_URI, V_NONE);
    }
    vm->charge += (int32_t)t.n / 8;
    return js_cut(vm, (uint32_t *)(void *)vm->free, all, (uint32_t)(to - all));
}

/* --- Dates --- */

enum { YEAR, MONTH, DAY, HOUR, MINUTE, SECOND, MILLI, WEEKDAY, PARTS };
enum { DAY_MS = 86400000, ERA_DAYS = 146097, ERAS = 700 }; /* An era has 400 years. */

static const char date_names[] = "SunMonTueWedThuFriSatJanFebMarAprMayJunJulAugSepOctNovDecGmtUtc";

/* A time that a date can have, or NaN. */
static double clipped(double t)
{
    return fabs(t) <= 8.64e15 ? trunc(t) : (double)NAN;
}

/* How far the clock of the device is ahead of UTC then, in minutes. */
static int zone_at(js_vm_t *vm, double t)
{
    return vm->host->zone && t - t == 0 ? vm->host->zone(vm->of_host, (int64_t)(t / 1000)) : 0;
}

/* What the calendar says at so many milliseconds since 1970. Years begin in March here, so that
 * the day that not every year has is the last one. */
static void parts_of(double t, int32_t *part)
{
    double whole = floor(t / DAY_MS);
    uint32_t ms = (uint32_t)(t - whole * DAY_MS);
    uint32_t days = (uint32_t)((int32_t)whole + 719468 + ERAS * ERA_DAYS), era = days / ERA_DAYS;
    part[WEEKDAY] = (int32_t)((days + 3) % 7);
    days %= ERA_DAYS;
    uint32_t year = (days - days / 1460 + days / 36524 - days / 146096) / 365;
    days -= 365 * year + year / 4 - year / 100;
    uint32_t month = (5 * days + 2) / 153;
    part[DAY] = (int32_t)(days - (153 * month + 2) / 5 + 1);
    part[MONTH] = (int32_t)(month < 10 ? month + 2 : month - 10);
    part[YEAR] = (int32_t)(year + era * 400) - ERAS * 400 + (month >= 10);
    for (int i = MILLI, by = 1000; i >= HOUR; i--, by = 60) {
        part[i] = (int32_t)(ms % (unsigned)by);
        ms /= (unsigned)by;
    }
}

/* The other way round, for a clock that is `zone` minutes ahead of UTC. The parts can be too large
 * or negative. */
static double time_of(const int32_t *part, int zone)
{
    static const uint16_t by[] = {24, 60, 60, 1000};
    int32_t months = part[MONTH] + 10, over = (months < 0 ? months - 11 : months) / 12;
    int32_t year = part[YEAR] + ERAS * 400 + over - 1;
    if (year < 0 || year > 2 * ERAS * 400)
        return (double)NAN;
    double t = part[DAY] - 1 - 719468 - ERAS * ERA_DAYS + 365 * year + year / 4 - year / 100 +
               year / 400 + (153 * (months - 12 * over) + 2) / 5;
    for (int i = HOUR; i <= MILLI; i++)
        t = t * by[i - HOUR] + part[i];
    return clipped(t - 6e4 * zone);
}

static double local_time(js_vm_t *vm, const int32_t *part)
{
    double t = time_of(part, 0);
    return time_of(part, zone_at(vm, t - 6e4 * zone_at(vm, t)));
}

/* Reads "2027-01-31T07:12:00.5+01:00", "Tue, 01 Jan 2027 07:12:00 GMT", "1/31/2027" and what is
 * like them. NaN for anything else. */
static double date_of(js_vm_t *vm, js_text_t text)
{
    enum { LOCAL = 9999 };
    char copy[80], *p = copy;
    int32_t part[PARTS] = {0, -1, 1}, number[3] = {0}, zone = LOCAL;
    unsigned numbers = 0, clock = 0;
    if (text.n >= sizeof copy)
        return (double)NAN;
    copy[text.n] = 0;
    for (uint32_t i = 0; i < text.n; i++) { /* "Jan" and "Gmt", however they are written */
        char c = text.p[i];
        copy[i] = c < 'A' ? c : i && text.p[i - 1] >= 'A' ? c | 32 : c & ~32;
    }
    for (char *from; *p && *p != '('; p += p == from) {
        from = p;
        char before = p == copy ? 0 : p[-1];
        if (is_digit(*p)) {
            int32_t n = (int32_t)strtoul(p, &p, 10);
            if (before == ':' ? clock - 1 < 2 : *p == ':' && !clock) {
                part[HOUR + clock++] = n;
                if (*p == '.')
                    for (int by = 100; is_digit(*++p); by /= 10)
                        part[MILLI] += by * (*p - '0');
            } else if (clock && (before == '+' || before == '-')) { /* +0100, +01:00 or +1 */
                n *= p - from < 3 ? 100 : 1;
                n += *p == ':' ? (int32_t)strtoul(p + 1, &p, 10) : 0;
                zone = (n / 100 * 60 + n % 100) * (before == '-' ? -1 : 1);
            } else if (numbers < 3)
                number[numbers++] = n;
            else
                return (double)NAN;
        } else if (*p >= 'A') {
            int n = 0;
            while (*p >= 'A')
                p++;
            if (p - from == 2 && from[1] == 'm')
                part[HOUR] = part[HOUR] % 12 + (*from == 'P' ? 12 : 0);
            else if (p - from > 1) {
                while (n < 21 && memcmp(from, date_names + 3 * n, 3))
                    n++;
                if (n == 21)
                    return (double)NAN;
                if (n > 18)
                    zone = 0;
                else if (n > 6)
                    part[MONTH] = n - 7;
            } else if (*from == 'Z')
                zone = 0;
        }
    }
    if (numbers < 2 && number[0] < 32) /* No year. */
        return (double)NAN;
    /* The year comes first or last, and the month before the day unless it has a name. */
    const bool first = number[0] > 31 || numbers == 1, named = part[MONTH] >= 0;
    const int32_t *next = number + first;
    part[YEAR] = number[first ? 0 : numbers - 1];
    if (!named)
        part[MONTH] = numbers > 1 ? *next++ - 1 : 0;
    if (next < number + numbers - !first)
        part[DAY] = *next;
    if (part[YEAR] < 100 && !first)
        part[YEAR] += part[YEAR] < 50 ? 2000 : 1900;
    if ((unsigned)part[MONTH] > 11 || part[DAY] - 1u > 30 || part[HOUR] > 24 || part[MINUTE] > 59 ||
        part[SECOND] > 59)
        return (double)NAN;
    if (!clock && copy[text.n < 4 ? 0 : 4] == (numbers > 1 ? '-' : 0))
        zone = 0; /* Only "2027-01-31" and "2027" are in UTC. */
    return zone == LOCAL ? local_time(vm, part) : time_of(part, zone);
}

static double now(js_vm_t *vm)
{
    return vm->host->now ? clipped(vm->host->now(vm->of_host)) : (double)NAN;
}

FUNCTION(now) /* Date.now(), and performance.now() since the page began */
{
    const double t = now(vm) - (args[1] == NATIVE(FN_elapsed) ? vm->began : 0);
    return js_number(vm, t);
}

FUNCTION(date_parse)
{
    return js_to_string(vm, &args[0]) ? js_number(vm, date_of(vm, js_text(vm, args[0]))) : V_NONE;
}

static double time_in(const js_vm_t *vm, val_t date)
{
    return js_double(vm, cell(vm, date)[WRAPPER_VALUE]);
}

/* The part of the number is its place above, and what is not a part stands behind them. */
enum { NAME_OF_DAY = PARTS, NAME_OF_MONTH, ZONE, HOUR_OF_12, HALF_OF_DAY };

static val_t date_text(js_vm_t *vm, double t, unsigned id)
{
    static const char form[][28] = {
        "\1-\2-\3T\4:\5:\6.\7Z",         /* toISOString() and toJSON() */
        "\11, \3 \12 \1 \4:\5:\6 GMT",   /* toUTCString() */
        "\11 \12 \3 \1 \4:\5:\6 GMT\13", /* toString() */
        "\11 \12 \3 \1",                 /* toDateString() */
        "\22/\23/\21, \14:\5:\6 \15M",   /* toLocaleString() */
        "\22/\23/\21",                   /* toLocaleDateString() */
        "\14:\5:\6 \15M"                 /* toLocaleTimeString() */
    };
    char text[64], *to = text;
    int32_t part[PARTS + 5];
    const unsigned what = id - FN_date_json;
    const int zone = id >= FN_date_text ? zone_at(vm, t) : 0;
    if (isnan(t))
        return id == FN_date_iso ? js_refuse(vm, E_DATE, V_NONE)
               : !what           ? V_NULL
                                 : js_string(vm, "Invalid Date", 12);
    parts_of(t + 6e4 * zone, part);
    part[HOUR_OF_12] = (part[HOUR] + 11) % 12 + 1;
    for (const char *p = form[what < 7 ? what : 0]; *p; p++) {
        const int i = (*p & 15) - 1;
        if (*p >= ' ')
            *to++ = *p;
        else if (i == NAME_OF_DAY || i == NAME_OF_MONTH) {
            memcpy(to, date_names + 3 * (i == NAME_OF_DAY ? part[WEEKDAY] : 7 + part[MONTH]), 3);
            to += 3;
        } else if (i == HALF_OF_DAY)
            *to++ = part[HOUR] < 12 ? 'A' : 'P';
        else if (i == ZONE)
            to +=
                snprintf(to, 8, "%c%02d%02d", zone < 0 ? '-' : '+', abs(zone) / 60, abs(zone) % 60);
        else
            to += snprintf(to, 12, /* of the device, which has no %0*d */
                           *p > 15 || i == HOUR_OF_12 ? "%d"
                           : i == YEAR                ? "%04d"
                           : i == MILLI               ? "%03d"
                                                      : "%02d",
                           (int)part[i] + (i == MONTH));
    }
    return js_string(vm, text, (uint32_t)(to - text));
}

FUNCTION(date_iso) /* and the other texts of a date */
{
    return date_text(vm, time_in(vm, args[2]), args[1] >> 8);
}

/* The arguments are parts from `part` on. False when one of them has to become a number first. What
 * no date can have makes the year impossible. */
static bool date_arguments(js_vm_t *vm, val_t *args, int count, int32_t *all, int at, int most)
{
    double x;
    for (int i = 0; i < count && i < most; i++) {
        if (!js_to_number(vm, &args[-i], &x))
            return false;
        if (!(fabs(x) < 1e9)) {
            all[YEAR] = INT32_MIN / 2;
            at = PARTS; /* The others go nowhere. */
        } else
            all[at + i] = (int32_t)x;
    }
    return true;
}

FUNCTION(date) /* and Date.UTC() */
{
    const bool utc = args[1] == NATIVE(FN_date_utc), new = vm->root[ROOT_TARGET] != V_UNDEFINED;
    int32_t part[PARTS * 2] = {0, 0, 1};
    double t;
    if (!count || !(utc || new))
        t = now(vm);
    else if (count > 1 || utc) {
        if (!date_arguments(vm, args, count, part, YEAR, MILLI + 1))
            return V_NONE;
        part[YEAR] += (unsigned)part[YEAR] < 100 ? 1900 : 0;
        t = utc ? time_of(part, 0) : local_time(vm, part);
    } else {
        if (is_kind(vm, args[0], C_WRAPPER))
            args[0] = cell(vm, args[0])[WRAPPER_VALUE];
        if (!js_simple(vm, &args[0], HINT_DEFAULT) ||
            (is_string(vm, args[0]) && !js_flat(vm, &args[0])))
            return V_NONE;
        if (is_string(vm, args[0]))
            t = date_of(vm, js_text(vm, args[0]));
        else if (js_to_number(vm, &args[0], &t))
            t = clipped(t);
        else
            return V_NONE;
    }
    if (!new && !utc)
        return date_text(vm, t, FN_date_text);
    val_t v = js_number(vm, t);
    return !v || utc ? v : wrapped(vm, B_DATE_PROTO, v);
}

FUNCTION(get_year) /* and the other parts, by the clock of the device and then in UTC */
{
    const unsigned what = (args[1] >> 8) - FN_get_year;
    double t = time_in(vm, args[2]);
    int32_t part[PARTS];
    if (isnan(t))
        return js_number(vm, t);
    int zone = what >> 3 == 1 ? 0 : zone_at(vm, t);
    parts_of(t + 6e4 * zone, part);
    return from_int(what == PARTS * 2 ? -zone : part[what & 7]);
}

FUNCTION(set_year) /* and the other parts */
{
    const int what = (int)(args[1] >> 8) - FN_set_year;
    int32_t part[PARTS * 2];
    double t = time_in(vm, args[2]);
    bool none = isnan(t);
    parts_of(none ? 0 : t + 6e4 * zone_at(vm, t), part);
    if (!date_arguments(vm, args, count ? count : 1, part, what,
                        (int)js_natives[args[1] >> 8].length))
        return V_NONE;
    val_t v = js_number(vm, none && what ? (double)NAN : local_time(vm, part));
    return v ? cell(vm, args[2])[WRAPPER_VALUE] = v : v;
}

FUNCTION(set_time)
{
    double t;
    val_t v = js_to_number(vm, &args[0], &t) ? js_number(vm, clipped(t)) : V_NONE;
    return v ? cell(vm, args[2])[WRAPPER_VALUE] = v : v;
}

/* --- Errors --- */

FUNCTION(error)
{
    unsigned id = (unsigned)to_int(cell(vm, args[1])[BUILTIN_ID]);
    val_t proto, error, how = args[-1];
    js_found_t found;
    if (args[0] != V_UNDEFINED && !js_to_string(vm, &args[0]))
        return V_NONE;
    if (!(proto = js_builtin(vm, id + 1)) || !(error = js_object(vm, C_ERROR, O_WORDS, proto)) ||
        !js_expect(vm, error, 2))
        return V_NONE;
    if (args[0] != V_UNDEFINED)
        js_define(vm, error, NAME(A_message), args[0], KEY_HIDDEN);
    if (is_object(vm, how) && js_lookup(vm, how, NAME(A_cause), &found))
        js_define(vm, error, NAME(A_cause), found.value, KEY_HIDDEN);
    return vm->step ? V_NONE : error;
}

FUNCTION(error_text)
{
    js_found_t found[2] = {{NAME(A_Error), 0}, {NAME(NAME_EMPTY), 0}};
    if (!is_thing(vm, args[2]))
        return js_refuse(vm, E_NOT_OBJECT, args[2]);
    for (int i = 0; i < 2; i++) {
        js_lookup(vm, args[2], NAME(i ? A_message : A_name), &found[i]);
        if (vm->step)
            return V_NONE;
        if (!is_string(vm, found[i].value))
            found[i].value =
                is_thing(vm, found[i].value) ? js_type(vm, found[i].value) : found[i].value;
        if (!js_to_string(vm, &found[i].value))
            return V_NONE;
    }
    if (found[0].value == NAME(NAME_EMPTY) || found[1].value == NAME(NAME_EMPTY))
        return found[found[0].value == NAME(NAME_EMPTY)].value;
    val_t text[] = {found[0].value, js_string(vm, ": ", 2), found[1].value};
    return joined(vm, text, 3);
}

/* --- Math --- */

static double rounded(double x)
{
    double whole_part = floor(x);
    whole_part += x - whole_part >= 0.5;
    return whole_part ? whole_part : x * 0; /* with the sign of x */
}

static double sign_of(double x)
{
    return x > 0 ? 1 : x < 0 ? -1 : x;
}

static double absolute(double x)
{
    return fabs(x);
}

/* These three are not worth a function of the C library each. */
static double tangent(double x)
{
    return sin(x) / cos(x);
}

static double arc_sine(double x)
{
    return atan2(x, sqrt(1 - x * x));
}

static double arc_cosine(double x)
{
    return atan2(sqrt(1 - x * x), x);
}

FUNCTION(abs)
{
    static double (*const of[])(double) = {absolute, ceil, floor,   rounded,  trunc,     sign_of,
                                           sqrt,     exp,  log,     log2,     log10,     sin,
                                           cos,      atan, tangent, arc_sine, arc_cosine};
    double x;
    return js_to_number(vm, &args[0], &x) ? js_number(vm, of[(args[1] >> 8) - FN_abs](x)) : V_NONE;
}

FUNCTION(pow)
{
    static double (*const of[])(double, double) = {js_power, atan2, hypot};
    double x, y;
    if (!js_to_number(vm, &args[0], &x) || !js_to_number(vm, &args[-1], &y))
        return V_NONE;
    return js_number(vm, args[1] == NATIVE(FN_imul)
                             ? (int32_t)((uint32_t)js_bits(x) * (uint32_t)js_bits(y))
                             : of[(args[1] >> 8) - FN_pow](x, y));
}

FUNCTION(max)
{
    const double sign = args[1] == NATIVE(FN_max) ? 1 : -1;
    double all = -INFINITY, x;
    for (int i = 0; i < count; i++) {
        if (!js_to_number(vm, &args[-i], &x))
            return V_NONE;
        x *= sign;
        if (isnan(x) || x > all || (x == 0 && all == 0 && !signbit(x)))
            all = isnan(all) ? all : x;
    }
    return js_number(vm, all * sign);
}

FUNCTION(random)
{
    uint32_t part[2];
    for (int i = 0; i < 2; i++) { /* xorshift */
        uint32_t x = vm->random ? vm->random : 0x9e3779b9u;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        vm->random = part[i] = x;
    }
    return js_number(vm, ((part[0] >> 5) * 67108864.0 + (part[1] >> 6)) / 9007199254740992.0);
}

/* --- The tables --- */

/* call, apply and $call are part of the machine: see unwrap() in js_run.c. */
FUNCTION(call)
{
    return js_refuse(vm, E_NOT_FUNCTION, args[2]);
}

/* clang-format off */
enum {
#define F(id, name, length, flags) CALL_##id,
#define G(id, name, length, flags) CALL_BEHIND_##id, CALL_##id = CALL_BEHIND_##id - 1,
#include "js_natives.h"
#undef F
#undef G
    CALLS
};
_Static_assert(CALLS <= 1 << 8, "a js_native_info_t has 8 bits for a function");
const js_native_t js_calls[] = {
#define F(id, name, length, flags) js_n_##id,
#define G(id, name, length, flags)
#include "js_natives.h"
#undef F
#undef G
};
enum { NODE = C_NODE * THIS_KIND, VIEW = C_VIEW * THIS_KIND };
const js_native_info_t js_natives[] = {
#define F(id, name, length, flags) {name, length, flags, CALL_##id},
#define G F
#include "js_natives.h"
#undef F
#undef G
};

static const struct {
#define L(id, name, length, text) char id[sizeof text];
#include "js_library.h"
#undef L
    char end[JS_PAD];
} library __attribute__((aligned(16))) = {
#define L(id, name, length, text) text,
#include "js_library.h"
#undef L
    ""
};
static const uint16_t functions[] = {
#define L(id, name, length, text) offsetof(__typeof__(library), id),
#include "js_library.h"
#undef L
    offsetof(__typeof__(library), end)
};

enum {
    D_INFINITY, D_NEGATIVE, D_NAN, D_E, D_LN10, D_LN2, D_PI,
    D_EPSILON, D_MAX_SAFE, D_MIN_SAFE, D_MAX, D_MIN
};
static const double doubles[] = {
    INFINITY, -INFINITY, NAN, 2.718281828459045, 2.302585092994046, 0.6931471805599453,
    3.141592653589793, 2.220446049250313e-16, 9007199254740991, -9007199254740991, DBL_MAX,
    DBL_TRUE_MIN
};
/* clang-format on */

/* By rising names, as js_object.c looks for one by halves. tests/test_js_run.c checks it. */
/* tables */
static const js_fixed_t internal_table[] = {
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_invoke},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_callable},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_throw},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_cut},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_all_keys},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_later},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_set_own},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_exec_from},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_goes_over},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_send},
    {0, FIXED_BUILTIN, KEY_HIDDEN, B_PROMISE},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_settle},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_wait},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_resolved},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_ask},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_is_object},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_seek},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_keys},
    {0, FIXED_BUILTIN, KEY_HIDDEN, B_GLOBAL},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_find},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_walk},
    {0, FIXED_BUILTIN, KEY_HIDDEN, B_REGEXP},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_is_array},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_listen_to},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_changed},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_joining},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_swap},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_find_all},
    {0, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_iterator},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_pad},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_quote},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_fire},
    {0, FIXED_BUILTIN, KEY_HIDDEN, B_EVENT},
    {0, FIXED_BUILTIN, KEY_HIDDEN, B_NODE},
    {0, FIXED_BUILTIN, KEY_HIDDEN, B_PAGE},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_begin},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_behind},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_soon},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_json_parse},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_header},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_response},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_named},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_apply},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_define},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_define_all},
    {0, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_has_instance},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_create},
    {0, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_to_primitive},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_fill},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_array_values},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_list},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_min},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_parse_html},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_has_own},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_copy},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_write},
    {0, FIXED_BUILTIN, KEY_HIDDEN, B_FUNCTION},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_put},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_clear},
    {0, FIXED_BUILTIN, KEY_HIDDEN, B_PARAMS},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_decode},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_encode},
    {0, FIXED_LIBRARY, KEY_HIDDEN, LIB_entries},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_names},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_describe},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_go_on},
    {0, FIXED_BUILTIN, KEY_HIDDEN, B_ITERATOR_PROTO},
    {0, FIXED_NATIVE, KEY_HIDDEN, FN_lower},
    {0, FIXED_BUILTIN, KEY_HIDDEN, B_ERROR},
};
static const js_fixed_t global_table[] = {
    {A_AbortController, FIXED_LIBRARY, KEY_HIDDEN | KEY_PAIR | KEY_CONST, LIB_aborters},
    {A_Array, FIXED_BUILTIN, KEY_HIDDEN, B_ARRAY},
    {A_Boolean, FIXED_BUILTIN, KEY_HIDDEN, B_BOOLEAN},
    {A_Comment, FIXED_ATTRIBUTE, KEY_HIDDEN, FIXED_CLASS + A_n_comment},
    {A_DOMParser, FIXED_NATIVE, KEY_HIDDEN, FN_parser},
    {A_DOMTokenList, FIXED_BUILTIN, KEY_HIDDEN, B_ARRAY},
    {A_Date, FIXED_BUILTIN, KEY_HIDDEN, B_DATE},
    {A_Document, FIXED_BUILTIN, KEY_HIDDEN, B_DOCUMENT},
    {A_DocumentFragment, FIXED_ATTRIBUTE, KEY_HIDDEN, FIXED_CLASS + A_n_fragment},
    {A_Element, FIXED_BUILTIN, KEY_HIDDEN, B_ELEMENT},
    {A_Error, FIXED_BUILTIN, KEY_HIDDEN, B_ERROR},
    {A_Event, FIXED_BUILTIN, KEY_HIDDEN, B_EVENT},
    {A_FormData, FIXED_ATTRIBUTE, KEY_HIDDEN, FIXED_CLASS + A_FormData},
    {A_Function, FIXED_BUILTIN, KEY_HIDDEN, B_FUNCTION},
    {A_HTMLCollection, FIXED_BUILTIN, KEY_HIDDEN, B_ARRAY},
    {A_HTMLElement, FIXED_BUILTIN, KEY_HIDDEN, B_ELEMENT},
    {A_Image, FIXED_NATIVE, KEY_HIDDEN, FN_image},
    {A_Infinity, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_INFINITY},
    {A_IntersectionObserver, FIXED_BUILTIN, KEY_HIDDEN, B_OBSERVER},
    {A_JSON, FIXED_BUILTIN, KEY_HIDDEN, B_JSON},
    {A_Map, FIXED_BUILTIN, KEY_HIDDEN, B_MAP},
    {A_Math, FIXED_BUILTIN, KEY_HIDDEN, B_MATH},
    {A_MutationObserver, FIXED_BUILTIN, KEY_HIDDEN, B_OBSERVER},
    {A_NaN, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_NAN},
    {A_Node, FIXED_BUILTIN, KEY_HIDDEN, B_NODE},
    {A_NodeList, FIXED_BUILTIN, KEY_HIDDEN, B_ARRAY},
    {A_Number, FIXED_BUILTIN, KEY_HIDDEN, B_NUMBER},
    {A_Object, FIXED_BUILTIN, KEY_HIDDEN, B_OBJECT},
    {A_PerformanceObserver, FIXED_BUILTIN, KEY_HIDDEN, B_OBSERVER},
    {A_Promise, FIXED_BUILTIN, KEY_HIDDEN, B_PROMISE},
    {A_RangeError, FIXED_BUILTIN, KEY_HIDDEN, B_RANGE_ERROR},
    {A_ReferenceError, FIXED_BUILTIN, KEY_HIDDEN, B_REFERENCE_ERROR},
    {A_RegExp, FIXED_BUILTIN, KEY_HIDDEN, B_REGEXP},
    {A_ResizeObserver, FIXED_BUILTIN, KEY_HIDDEN, B_OBSERVER},
    {A_SVGElement, FIXED_ATTRIBUTE, KEY_HIDDEN, FIXED_CLASS + A_svg},
    {A_Set, FIXED_BUILTIN, KEY_HIDDEN, B_SET},
    {A_ShadowRoot, FIXED_ATTRIBUTE, KEY_HIDDEN, FIXED_CLASS + A_ShadowRoot},
    {A_String, FIXED_BUILTIN, KEY_HIDDEN, B_STRING},
    {A_Symbol, FIXED_BUILTIN, KEY_HIDDEN, B_SYMBOL},
    {A_SyntaxError, FIXED_BUILTIN, KEY_HIDDEN, B_SYNTAX_ERROR},
    {A_Text, FIXED_ATTRIBUTE, KEY_HIDDEN, FIXED_CLASS + A_n_text},
    {A_TypeError, FIXED_BUILTIN, KEY_HIDDEN, B_TYPE_ERROR},
    {A_URL, FIXED_BUILTIN, KEY_HIDDEN, B_URL},
    {A_URLSearchParams, FIXED_BUILTIN, KEY_HIDDEN, B_PARAMS},
    {A_WeakMap, FIXED_BUILTIN, KEY_HIDDEN, B_WEAK_MAP},
    {A_WeakSet, FIXED_BUILTIN, KEY_HIDDEN, B_WEAK_SET},
    {A_XMLHttpRequest, FIXED_BUILTIN, KEY_HIDDEN, B_REQUEST},
    {A_addEventListener, FIXED_LIBRARY, KEY_HIDDEN, LIB_listen},
    {A_alert, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_atob, FIXED_NATIVE, KEY_HIDDEN, FN_atob},
    {A_btoa, FIXED_NATIVE, KEY_HIDDEN, FN_btoa},
    {A_cancelAnimationFrame, FIXED_NATIVE, KEY_HIDDEN, FN_clear_timeout},
    {A_clearInterval, FIXED_NATIVE, KEY_HIDDEN, FN_clear_timeout},
    {A_clearTimeout, FIXED_NATIVE, KEY_HIDDEN, FN_clear_timeout},
    {A_close, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_console, FIXED_BUILTIN, KEY_HIDDEN, B_BROWSER},
    {A_customElements, FIXED_BUILTIN, KEY_HIDDEN, B_BROWSER},
    {A_decodeURI, FIXED_NATIVE, KEY_HIDDEN, FN_decode_uri},
    {A_decodeURIComponent, FIXED_NATIVE, KEY_HIDDEN, FN_decode},
    {A_devicePixelRatio, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_dispatchEvent, FIXED_LIBRARY, KEY_HIDDEN, LIB_dispatch},
    {A_document, FIXED_BUILTIN, KEY_HIDDEN, B_PAGE},
    {A_encodeURI, FIXED_NATIVE, KEY_HIDDEN, FN_encode_uri},
    {A_encodeURIComponent, FIXED_NATIVE, KEY_HIDDEN, FN_encode},
    {A_escape, FIXED_NATIVE, KEY_HIDDEN, FN_escape},
    {A_fetch, FIXED_LIBRARY, KEY_HIDDEN, LIB_fetch},
    {A_focus, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_frames, FIXED_BUILTIN, KEY_HIDDEN, B_GLOBAL},
    {A_getComputedStyle, FIXED_NATIVE, KEY_HIDDEN, FN_computed_style},
    {A_globalThis, FIXED_BUILTIN, KEY_HIDDEN, B_GLOBAL},
    {A_history, FIXED_BUILTIN, KEY_HIDDEN, B_BROWSER},
    {A_innerHeight, FIXED_INT, KEY_HIDDEN | KEY_CONST, 135},
    {A_innerWidth, FIXED_INT, KEY_HIDDEN | KEY_CONST, 240},
    {A_isFinite, FIXED_NATIVE, KEY_HIDDEN, FN_is_finite},
    {A_isNaN, FIXED_NATIVE, KEY_HIDDEN, FN_is_nan},
    {A_localStorage, FIXED_BUILTIN, KEY_HIDDEN, B_STORAGE},
    {A_location, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_location},
    {A_matchMedia, FIXED_LIBRARY, KEY_HIDDEN, LIB_media},
    {A_navigator, FIXED_BUILTIN, KEY_HIDDEN, B_BROWSER},
    {A_onhashchange, FIXED_INT, KEY_HIDDEN, 0},
    {A_open, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_pageXOffset, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_pageYOffset, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_parent, FIXED_BUILTIN, KEY_HIDDEN, B_GLOBAL},
    {A_parseFloat, FIXED_NATIVE, KEY_HIDDEN, FN_parse_float},
    {A_parseInt, FIXED_NATIVE, KEY_HIDDEN, FN_parse_int},
    {A_performance, FIXED_BUILTIN, KEY_HIDDEN, B_BROWSER},
    {A_print, FIXED_NATIVE, KEY_HIDDEN, FN_print},
    {A_queueMicrotask, FIXED_LIBRARY, KEY_HIDDEN, LIB_soon},
    {A_removeEventListener, FIXED_LIBRARY, KEY_HIDDEN, LIB_unlisten},
    {A_requestAnimationFrame, FIXED_NATIVE, KEY_HIDDEN, FN_frame},
    {A_screen, FIXED_BUILTIN, KEY_HIDDEN, B_BROWSER},
    {A_scrollBy, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_scrollTo, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_scrollX, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_scrollY, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_self, FIXED_BUILTIN, KEY_HIDDEN, B_GLOBAL},
    {A_sessionStorage, FIXED_BUILTIN, KEY_HIDDEN, B_STORAGE},
    {A_setInterval, FIXED_NATIVE, KEY_HIDDEN, FN_set_interval},
    {A_setTimeout, FIXED_NATIVE, KEY_HIDDEN, FN_set_timeout},
    {A_top, FIXED_BUILTIN, KEY_HIDDEN, B_GLOBAL},
    {A_unescape, FIXED_NATIVE, KEY_HIDDEN, FN_unescape},
    {A_window, FIXED_BUILTIN, KEY_HIDDEN, B_GLOBAL},
};
static const js_fixed_t event_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Event},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_EVENT_PROTO},
};
static const js_fixed_t event_proto_table[] = {
    {A_bubbles, FIXED_INT, KEY_HIDDEN, 0},
    {A_cancelable, FIXED_INT, KEY_HIDDEN, 0},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_EVENT},
    {A_defaultPrevented, FIXED_INT, KEY_HIDDEN, 0},
    {A_detail, FIXED_INT, KEY_HIDDEN, 0},
    {A_initCustomEvent, FIXED_LIBRARY, KEY_HIDDEN, LIB_init_event},
    {A_initEvent, FIXED_LIBRARY, KEY_HIDDEN, LIB_init_event},
    {A_preventDefault, FIXED_LIBRARY, KEY_HIDDEN, LIB_prevent},
    {A_stopImmediatePropagation, FIXED_LIBRARY, KEY_HIDDEN, LIB_stop_all},
    {A_stopPropagation, FIXED_LIBRARY, KEY_HIDDEN, LIB_stop},
    {A_timeStamp, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
};
static const js_fixed_t observer_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_IntersectionObserver},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_OBSERVER_PROTO},
};
static const js_fixed_t observer_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_OBSERVER},
    {A_disconnect, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_observe, FIXED_LIBRARY, KEY_HIDDEN, LIB_observe},
    {A_unobserve, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
};
static const js_fixed_t browser_table[] = {
    {A_availHeight, FIXED_INT, KEY_HIDDEN | KEY_CONST, 135},
    {A_availWidth, FIXED_INT, KEY_HIDDEN | KEY_CONST, 240},
    {A_debug, FIXED_NATIVE, KEY_HIDDEN, FN_print},
    {A_define, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_error, FIXED_NATIVE, KEY_HIDDEN, FN_print},
    {A_get, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_getEntriesByName, FIXED_LIBRARY, KEY_HIDDEN, LIB_none},
    {A_getEntriesByType, FIXED_LIBRARY, KEY_HIDDEN, LIB_none},
    {A_height, FIXED_INT, KEY_HIDDEN | KEY_CONST, 135},
    {A_info, FIXED_NATIVE, KEY_HIDDEN, FN_print},
    {A_language, FIXED_NAME, KEY_HIDDEN, A_en},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_log, FIXED_NATIVE, KEY_HIDDEN, FN_print},
    {A_mark, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_maxTouchPoints, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_measure, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_now, FIXED_NATIVE, KEY_HIDDEN, FN_elapsed},
    {A_platform, FIXED_NAME, KEY_HIDDEN, A_SumiBrowser},
    {A_pushState, FIXED_NATIVE, KEY_HIDDEN, FN_push_state},
    {A_replaceState, FIXED_NATIVE, KEY_HIDDEN, FN_push_state},
    {A_time, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_timeEnd, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_userAgent, FIXED_NAME, KEY_HIDDEN, A_SumiBrowser},
    {A_warn, FIXED_NATIVE, KEY_HIDDEN, FN_print},
    {A_whenDefined, FIXED_LIBRARY, KEY_HIDDEN, LIB_wait},
    {A_width, FIXED_INT, KEY_HIDDEN | KEY_CONST, 240},
};
static const js_fixed_t storage_table[] = {
    {A_clear, FIXED_LIBRARY, KEY_HIDDEN, LIB_clear_items},
    {A_getItem, FIXED_LIBRARY, KEY_HIDDEN, LIB_get_item},
    {A_key, FIXED_LIBRARY, KEY_HIDDEN, LIB_key_at},
    {A_length, FIXED_LIBRARY, KEY_HIDDEN | KEY_PAIR | KEY_CONST, LIB_items},
    {A_removeItem, FIXED_LIBRARY, KEY_HIDDEN, LIB_remove_item},
    {A_setItem, FIXED_LIBRARY, KEY_HIDDEN, LIB_set_item},
};
static const js_fixed_t location_table[] = {
    {A_assign, FIXED_NATIVE, KEY_HIDDEN, FN_go},
    {A_reload, FIXED_NATIVE, KEY_HIDDEN, FN_reload},
    {A_replace, FIXED_NATIVE, KEY_HIDDEN, FN_go},
};
static const js_fixed_t url_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_URL},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_URL_PROTO},
};
static const js_fixed_t url_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_URL},
    {A_hash, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_hash},
    {A_host, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_host},
    {A_hostname, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_hostname},
    {A_href, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_href},
    {A_origin, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_origin},
    {A_pathname, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_pathname},
    {A_port, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_port},
    {A_protocol, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_protocol},
    {A_search, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_search_part},
    {A_searchParams, FIXED_LIBRARY, KEY_HIDDEN | KEY_PAIR | KEY_CONST, LIB_params_of},
    {A_toJSON, FIXED_NATIVE, KEY_HIDDEN, FN_href_text},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_href_text},
};
static const js_fixed_t params_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_URLSearchParams},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_PARAMS_PROTO},
};
static const js_fixed_t params_proto_table[] = {
    {A_append, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_append},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_PARAMS},
    {A_delete, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_remove},
    {A_entries, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_pairs},
    {A_forEach, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_each},
    {A_get, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_get},
    {A_getAll, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_get_all},
    {A_has, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_has},
    {A_keys, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_keys},
    {A_set, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_set},
    {A_toString, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_text},
    {A_values, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_values},
    {A_symbol_iterator, FIXED_LIBRARY, KEY_HIDDEN, LIB_params_pairs},
};
static const js_fixed_t request_table[] = {
    {A_DONE, FIXED_INT, KEY_HIDDEN | KEY_CONST, 4},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_XMLHttpRequest},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_REQUEST_PROTO},
};
static const js_fixed_t request_proto_table[] = {
    {A_DONE, FIXED_INT, KEY_HIDDEN | KEY_CONST, 4},
    {A_abort, FIXED_LIBRARY, KEY_HIDDEN, LIB_abort},
    {A_addEventListener, FIXED_LIBRARY, KEY_HIDDEN, LIB_listen},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_REQUEST},
    {A_getAllResponseHeaders, FIXED_LIBRARY, KEY_HIDDEN, LIB_headers_of},
    {A_getResponseHeader, FIXED_LIBRARY, KEY_HIDDEN, LIB_header_of},
    {A_open, FIXED_LIBRARY, KEY_HIDDEN, LIB_open},
    {A_overrideMimeType, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_readyState, FIXED_INT, KEY_HIDDEN, 0},
    {A_removeEventListener, FIXED_LIBRARY, KEY_HIDDEN, LIB_unlisten},
    {A_response, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_responseText, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_responseType, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_responseURL, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_send, FIXED_LIBRARY, KEY_HIDDEN, LIB_send_out},
    {A_setRequestHeader, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_status, FIXED_INT, KEY_HIDDEN, 0},
    {A_statusText, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_timeout, FIXED_INT, KEY_HIDDEN, 0},
    {A_withCredentials, FIXED_INT, KEY_HIDDEN, 0},
};
static const js_fixed_t math_table[] = {
    {'E', FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_E},
    {A_LN10, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_LN10},
    {A_LN2, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_LN2},
    {A_PI, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_PI},
    {A_abs, FIXED_NATIVE, KEY_HIDDEN, FN_abs},
    {A_acos, FIXED_NATIVE, KEY_HIDDEN, FN_acos},
    {A_asin, FIXED_NATIVE, KEY_HIDDEN, FN_asin},
    {A_atan, FIXED_NATIVE, KEY_HIDDEN, FN_atan},
    {A_atan2, FIXED_NATIVE, KEY_HIDDEN, FN_atan2},
    {A_ceil, FIXED_NATIVE, KEY_HIDDEN, FN_ceil},
    {A_cos, FIXED_NATIVE, KEY_HIDDEN, FN_cos},
    {A_exp, FIXED_NATIVE, KEY_HIDDEN, FN_exp},
    {A_floor, FIXED_NATIVE, KEY_HIDDEN, FN_floor},
    {A_hypot, FIXED_NATIVE, KEY_HIDDEN, FN_hypot},
    {A_imul, FIXED_NATIVE, KEY_HIDDEN, FN_imul},
    {A_log, FIXED_NATIVE, KEY_HIDDEN, FN_log},
    {A_log10, FIXED_NATIVE, KEY_HIDDEN, FN_log10},
    {A_log2, FIXED_NATIVE, KEY_HIDDEN, FN_log2},
    {A_max, FIXED_NATIVE, KEY_HIDDEN, FN_max},
    {A_min, FIXED_NATIVE, KEY_HIDDEN, FN_min},
    {A_pow, FIXED_NATIVE, KEY_HIDDEN, FN_pow},
    {A_random, FIXED_NATIVE, KEY_HIDDEN, FN_random},
    {A_round, FIXED_NATIVE, KEY_HIDDEN, FN_round},
    {A_sign, FIXED_NATIVE, KEY_HIDDEN, FN_sign},
    {A_sin, FIXED_NATIVE, KEY_HIDDEN, FN_sin},
    {A_sqrt, FIXED_NATIVE, KEY_HIDDEN, FN_sqrt},
    {A_tan, FIXED_NATIVE, KEY_HIDDEN, FN_tan},
    {A_trunc, FIXED_NATIVE, KEY_HIDDEN, FN_trunc},
};
static const js_fixed_t iterator_proto_table[] = {
    {A_symbol_iterator, FIXED_NATIVE, KEY_HIDDEN, FN_itself},
};
static const js_fixed_t generator_proto_table[] = {
    {A_next, FIXED_NATIVE, KEY_HIDDEN, FN_resume},
    {A_return, FIXED_NATIVE, KEY_HIDDEN, FN_gen_return},
    {A_throw, FIXED_NATIVE, KEY_HIDDEN, FN_gen_throw},
};
static const js_fixed_t json_table[] = {
    {A_parse, FIXED_NATIVE, KEY_HIDDEN, FN_json_parse},
    {A_stringify, FIXED_LIBRARY, KEY_HIDDEN, LIB_stringify},
};
static const js_fixed_t cursor_proto_table[] = {
    {A_next, FIXED_NATIVE, KEY_HIDDEN, FN_next},
};
static const js_fixed_t object_table[] = {
    {A_assign, FIXED_LIBRARY, KEY_HIDDEN, LIB_assign},
    {A_create, FIXED_LIBRARY, KEY_HIDDEN, LIB_create},
    {A_defineProperties, FIXED_LIBRARY, KEY_HIDDEN, LIB_define_all},
    {A_defineProperty, FIXED_NATIVE, KEY_HIDDEN, FN_define},
    {A_entries, FIXED_LIBRARY, KEY_HIDDEN, LIB_entries},
    {A_freeze, FIXED_NATIVE, KEY_HIDDEN, FN_freeze},
    {A_fromEntries, FIXED_LIBRARY, KEY_HIDDEN, LIB_from_entries},
    {A_getOwnPropertyDescriptor, FIXED_NATIVE, KEY_HIDDEN, FN_describe},
    {A_getOwnPropertyDescriptors, FIXED_LIBRARY, KEY_HIDDEN, LIB_describe_all},
    {A_getOwnPropertyNames, FIXED_NATIVE, KEY_HIDDEN, FN_names},
    {A_getOwnPropertySymbols, FIXED_NATIVE, KEY_HIDDEN, FN_symbols},
    {A_getPrototypeOf, FIXED_NATIVE, KEY_HIDDEN, FN_get_proto},
    {A_hasOwn, FIXED_NATIVE, KEY_HIDDEN, FN_has_own},
    {A_is, FIXED_LIBRARY, KEY_HIDDEN, LIB_same},
    {A_isExtensible, FIXED_NATIVE, KEY_HIDDEN, FN_is_extensible},
    {A_isFrozen, FIXED_NATIVE, KEY_HIDDEN, FN_is_frozen},
    {A_isSealed, FIXED_NATIVE, KEY_HIDDEN, FN_is_frozen},
    {A_keys, FIXED_NATIVE, KEY_HIDDEN, FN_keys},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Object},
    {A_preventExtensions, FIXED_NATIVE, KEY_HIDDEN, FN_first},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_OBJECT_PROTO},
    {A_seal, FIXED_NATIVE, KEY_HIDDEN, FN_first},
    {A_setPrototypeOf, FIXED_NATIVE, KEY_HIDDEN, FN_set_proto},
    {A_values, FIXED_LIBRARY, KEY_HIDDEN, LIB_values},
};
static const js_fixed_t object_proto_table[] = {
    {A___proto__, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_proto},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_OBJECT},
    {A_hasOwnProperty, FIXED_NATIVE, KEY_HIDDEN, FN_has_own_property},
    {A_isPrototypeOf, FIXED_NATIVE, KEY_HIDDEN, FN_is_proto_of},
    {A_propertyIsEnumerable, FIXED_NATIVE, KEY_HIDDEN, FN_is_enumerable},
    {A_toLocaleString, FIXED_NATIVE, KEY_HIDDEN, FN_object_text},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_object_text},
    {A_valueOf, FIXED_NATIVE, KEY_HIDDEN, FN_itself},
};
static const js_fixed_t function_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Function},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_FUNCTION_PROTO},
};
static const js_fixed_t function_proto_table[] = {
    {A_apply, FIXED_NATIVE, KEY_HIDDEN, FN_apply},
    {A_bind, FIXED_LIBRARY, KEY_HIDDEN, LIB_bind},
    {A_call, FIXED_NATIVE, KEY_HIDDEN, FN_call},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_FUNCTION},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_function_text},
};
static const js_fixed_t array_table[] = {
    {A_from, FIXED_LIBRARY, KEY_HIDDEN, LIB_from},
    {A_isArray, FIXED_NATIVE, KEY_HIDDEN, FN_is_array},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Array},
    {A_of, FIXED_LIBRARY, KEY_HIDDEN, LIB_of},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_ARRAY_PROTO},
};
static const js_fixed_t array_proto_table[] = {
    {A_at, FIXED_LIBRARY, KEY_HIDDEN, LIB_at},
    {A_concat, FIXED_NATIVE, KEY_HIDDEN, FN_concat},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_ARRAY},
    {A_entries, FIXED_NATIVE, KEY_HIDDEN, FN_array_entries},
    {A_every, FIXED_LIBRARY, KEY_HIDDEN, LIB_every},
    {A_fill, FIXED_LIBRARY, KEY_HIDDEN, LIB_fill},
    {A_filter, FIXED_LIBRARY, KEY_HIDDEN, LIB_filter},
    {A_find, FIXED_LIBRARY, KEY_HIDDEN, LIB_find},
    {A_findIndex, FIXED_LIBRARY, KEY_HIDDEN, LIB_find_index},
    {A_flat, FIXED_LIBRARY, KEY_HIDDEN, LIB_flat},
    {A_flatMap, FIXED_LIBRARY, KEY_HIDDEN, LIB_flat_map},
    {A_forEach, FIXED_LIBRARY, KEY_HIDDEN, LIB_for_each},
    {A_includes, FIXED_NATIVE, KEY_HIDDEN, FN_includes},
    {A_indexOf, FIXED_NATIVE, KEY_HIDDEN, FN_index_of},
    {A_join, FIXED_NATIVE, KEY_HIDDEN, FN_join},
    {A_keys, FIXED_NATIVE, KEY_HIDDEN, FN_array_keys},
    {A_lastIndexOf, FIXED_LIBRARY, KEY_HIDDEN, LIB_last_index_of},
    {A_map, FIXED_LIBRARY, KEY_HIDDEN, LIB_map},
    {A_pop, FIXED_NATIVE, KEY_HIDDEN, FN_pop},
    {A_push, FIXED_NATIVE, KEY_HIDDEN, FN_push},
    {A_reduce, FIXED_LIBRARY, KEY_HIDDEN, LIB_reduce},
    {A_reduceRight, FIXED_LIBRARY, KEY_HIDDEN, LIB_reduce_right},
    {A_reverse, FIXED_NATIVE, KEY_HIDDEN, FN_reverse},
    {A_shift, FIXED_NATIVE, KEY_HIDDEN, FN_shift},
    {A_slice, FIXED_NATIVE, KEY_HIDDEN, FN_slice},
    {A_some, FIXED_LIBRARY, KEY_HIDDEN, LIB_some},
    {A_sort, FIXED_LIBRARY, KEY_HIDDEN, LIB_sort},
    {A_splice, FIXED_NATIVE, KEY_HIDDEN, FN_splice},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_array_text},
    {A_unshift, FIXED_NATIVE, KEY_HIDDEN, FN_unshift},
    {A_values, FIXED_NATIVE, KEY_HIDDEN, FN_array_values},
    {A_symbol_iterator, FIXED_NATIVE, KEY_HIDDEN, FN_array_values},
};
static const js_fixed_t string_table[] = {
    {A_fromCharCode, FIXED_NATIVE, KEY_HIDDEN, FN_from_char_code},
    {A_fromCodePoint, FIXED_NATIVE, KEY_HIDDEN, FN_from_code_point},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_String},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_STRING_PROTO},
};
static const js_fixed_t string_proto_table[] = {
    {A_at, FIXED_LIBRARY, KEY_HIDDEN, LIB_at},
    {A_charAt, FIXED_NATIVE, KEY_HIDDEN, FN_char_at},
    {A_charCodeAt, FIXED_NATIVE, KEY_HIDDEN, FN_char_code_at},
    {A_concat, FIXED_NATIVE, KEY_HIDDEN, FN_string_concat},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_STRING},
    {A_endsWith, FIXED_NATIVE, KEY_HIDDEN, FN_ends_with},
    {A_includes, FIXED_NATIVE, KEY_HIDDEN, FN_string_includes},
    {A_indexOf, FIXED_NATIVE, KEY_HIDDEN, FN_string_index_of},
    {A_lastIndexOf, FIXED_NATIVE, KEY_HIDDEN, FN_string_last_index_of},
    {A_localeCompare, FIXED_LIBRARY, KEY_HIDDEN, LIB_compare},
    {A_match, FIXED_LIBRARY, KEY_HIDDEN, LIB_match},
    {A_matchAll, FIXED_LIBRARY, KEY_HIDDEN, LIB_match_all},
    {A_normalize, FIXED_NATIVE, KEY_HIDDEN, FN_string_text},
    {A_padEnd, FIXED_LIBRARY, KEY_HIDDEN, LIB_pad_end},
    {A_padStart, FIXED_LIBRARY, KEY_HIDDEN, LIB_pad_start},
    {A_repeat, FIXED_LIBRARY, KEY_HIDDEN, LIB_repeat},
    {A_replace, FIXED_LIBRARY, KEY_HIDDEN, LIB_replace},
    {A_replaceAll, FIXED_LIBRARY, KEY_HIDDEN, LIB_replace_all},
    {A_search, FIXED_LIBRARY, KEY_HIDDEN, LIB_search},
    {A_slice, FIXED_NATIVE, KEY_HIDDEN, FN_string_slice},
    {A_split, FIXED_NATIVE, KEY_HIDDEN, FN_split},
    {A_startsWith, FIXED_NATIVE, KEY_HIDDEN, FN_starts_with},
    {A_substr, FIXED_NATIVE, KEY_HIDDEN, FN_substr},
    {A_substring, FIXED_NATIVE, KEY_HIDDEN, FN_substring},
    {A_toLocaleLowerCase, FIXED_NATIVE, KEY_HIDDEN, FN_lower},
    {A_toLocaleUpperCase, FIXED_NATIVE, KEY_HIDDEN, FN_upper},
    {A_toLowerCase, FIXED_NATIVE, KEY_HIDDEN, FN_lower},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_string_text},
    {A_toUpperCase, FIXED_NATIVE, KEY_HIDDEN, FN_upper},
    {A_trim, FIXED_NATIVE, KEY_HIDDEN, FN_trim},
    {A_trimEnd, FIXED_NATIVE, KEY_HIDDEN, FN_trim_end},
    {A_trimStart, FIXED_NATIVE, KEY_HIDDEN, FN_trim_start},
    {A_valueOf, FIXED_NATIVE, KEY_HIDDEN, FN_string_text},
    {A_symbol_iterator, FIXED_NATIVE, KEY_HIDDEN, FN_string_values},
};
static const js_fixed_t number_table[] = {
    {A_EPSILON, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_EPSILON},
    {A_MAX_SAFE_INTEGER, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_MAX_SAFE},
    {A_MAX_VALUE, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_MAX},
    {A_MIN_SAFE_INTEGER, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_MIN_SAFE},
    {A_MIN_VALUE, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_MIN},
    {A_NEGATIVE_INFINITY, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_NEGATIVE},
    {A_NaN, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_NAN},
    {A_POSITIVE_INFINITY, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_INFINITY},
    {A_isFinite, FIXED_NATIVE, KEY_HIDDEN, FN_number_is_finite},
    {A_isInteger, FIXED_NATIVE, KEY_HIDDEN, FN_is_integer},
    {A_isNaN, FIXED_NATIVE, KEY_HIDDEN, FN_number_is_nan},
    {A_isSafeInteger, FIXED_NATIVE, KEY_HIDDEN, FN_is_safe},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Number},
    {A_parseFloat, FIXED_NATIVE, KEY_HIDDEN, FN_parse_float},
    {A_parseInt, FIXED_NATIVE, KEY_HIDDEN, FN_parse_int},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_NUMBER_PROTO},
};
static const js_fixed_t number_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_NUMBER},
    {A_toFixed, FIXED_NATIVE, KEY_HIDDEN, FN_to_fixed},
    {A_toLocaleString, FIXED_NATIVE, KEY_HIDDEN, FN_number_text},
    {A_toPrecision, FIXED_NATIVE, KEY_HIDDEN, FN_to_precision},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_number_text},
    {A_valueOf, FIXED_NATIVE, KEY_HIDDEN, FN_number_value},
};
static const js_fixed_t boolean_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Boolean},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_BOOLEAN_PROTO},
};
static const js_fixed_t boolean_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_BOOLEAN},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_boolean_text},
    {A_valueOf, FIXED_NATIVE, KEY_HIDDEN, FN_boolean_value},
};
static const js_fixed_t symbol_table[] = {
    {A_for, FIXED_NATIVE, KEY_HIDDEN, FN_symbol_for},
    {A_hasInstance, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_has_instance},
    {A_iterator, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_iterator},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Symbol},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_SYMBOL_PROTO},
    {A_toPrimitive, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_to_primitive},
    {A_toStringTag, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_tag},
};
static const js_fixed_t regexp_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 2},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_RegExp},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_REGEXP_PROTO},
};
static const js_fixed_t regexp_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_REGEXP},
    {A_exec, FIXED_NATIVE, KEY_HIDDEN, FN_exec},
    {A_flags, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_flags},
    {A_global, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_global},
    {A_ignoreCase, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_ignore_case},
    {A_lastIndex, FIXED_INT, KEY_HIDDEN, 0},
    {A_multiline, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_multiline},
    {A_source, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_source},
    {A_test, FIXED_NATIVE, KEY_HIDDEN, FN_test},
    {A_toString, FIXED_LIBRARY, KEY_HIDDEN, LIB_regex_text},
};
static const js_fixed_t map_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Map},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_MAP_PROTO},
};
static const js_fixed_t map_proto_table[] = {
    {A_clear, FIXED_LIBRARY, KEY_HIDDEN, LIB_clear},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_MAP},
    {A_delete, FIXED_LIBRARY, KEY_HIDDEN, LIB_remove},
    {A_entries, FIXED_LIBRARY, KEY_HIDDEN, LIB_pairs},
    {A_forEach, FIXED_LIBRARY, KEY_HIDDEN, LIB_each},
    {A_get, FIXED_LIBRARY, KEY_HIDDEN, LIB_get},
    {A_has, FIXED_LIBRARY, KEY_HIDDEN, LIB_has},
    {A_keys, FIXED_LIBRARY, KEY_HIDDEN, LIB_keys_of},
    {A_set, FIXED_LIBRARY, KEY_HIDDEN, LIB_put},
    {A_size, FIXED_LIBRARY, KEY_HIDDEN | KEY_PAIR | KEY_CONST, LIB_size},
    {A_values, FIXED_LIBRARY, KEY_HIDDEN, LIB_values_of},
    {A_symbol_iterator, FIXED_LIBRARY, KEY_HIDDEN, LIB_pairs},
    {A_symbol_tag, FIXED_NAME, KEY_HIDDEN, A_Map},
};
static const js_fixed_t set_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Set},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_SET_PROTO},
};
static const js_fixed_t set_proto_table[] = {
    {A_add, FIXED_LIBRARY, KEY_HIDDEN, LIB_add},
    {A_clear, FIXED_LIBRARY, KEY_HIDDEN, LIB_clear},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_SET},
    {A_delete, FIXED_LIBRARY, KEY_HIDDEN, LIB_remove},
    {A_entries, FIXED_LIBRARY, KEY_HIDDEN, LIB_pairs},
    {A_forEach, FIXED_LIBRARY, KEY_HIDDEN, LIB_each},
    {A_has, FIXED_LIBRARY, KEY_HIDDEN, LIB_has},
    {A_keys, FIXED_LIBRARY, KEY_HIDDEN, LIB_values_of},
    {A_size, FIXED_LIBRARY, KEY_HIDDEN | KEY_PAIR | KEY_CONST, LIB_size},
    {A_values, FIXED_LIBRARY, KEY_HIDDEN, LIB_values_of},
    {A_symbol_iterator, FIXED_LIBRARY, KEY_HIDDEN, LIB_values_of},
    {A_symbol_tag, FIXED_NAME, KEY_HIDDEN, A_Set},
};
static const js_fixed_t weak_map_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_WeakMap},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_WEAK_MAP_PROTO},
};
static const js_fixed_t weak_map_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_WEAK_MAP},
    {A_delete, FIXED_LIBRARY, KEY_HIDDEN, LIB_remove},
    {A_get, FIXED_LIBRARY, KEY_HIDDEN, LIB_get},
    {A_has, FIXED_LIBRARY, KEY_HIDDEN, LIB_has},
    {A_set, FIXED_LIBRARY, KEY_HIDDEN, LIB_put},
    {A_symbol_tag, FIXED_NAME, KEY_HIDDEN, A_WeakMap},
};
static const js_fixed_t weak_set_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_WeakSet},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_WEAK_SET_PROTO},
};
static const js_fixed_t weak_set_proto_table[] = {
    {A_add, FIXED_LIBRARY, KEY_HIDDEN, LIB_add},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_WEAK_SET},
    {A_delete, FIXED_LIBRARY, KEY_HIDDEN, LIB_remove},
    {A_has, FIXED_LIBRARY, KEY_HIDDEN, LIB_has},
    {A_symbol_tag, FIXED_NAME, KEY_HIDDEN, A_WeakSet},
};
static const js_fixed_t promise_table[] = {
    {A_all, FIXED_LIBRARY, KEY_HIDDEN, LIB_all},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Promise},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_PROMISE_PROTO},
    {A_race, FIXED_LIBRARY, KEY_HIDDEN, LIB_race},
    {A_reject, FIXED_LIBRARY, KEY_HIDDEN, LIB_rejected},
    {A_resolve, FIXED_LIBRARY, KEY_HIDDEN, LIB_resolved},
};
static const js_fixed_t promise_proto_table[] = {
    {A_catch, FIXED_LIBRARY, KEY_HIDDEN, LIB_catch},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_PROMISE},
    {A_finally, FIXED_LIBRARY, KEY_HIDDEN, LIB_finally},
    {A_then, FIXED_LIBRARY, KEY_HIDDEN, LIB_then},
    {A_symbol_tag, FIXED_NAME, KEY_HIDDEN, A_Promise},
};
static const js_fixed_t date_table[] = {
    {A_UTC, FIXED_NATIVE, KEY_HIDDEN, FN_date_utc},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 7},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Date},
    {A_now, FIXED_NATIVE, KEY_HIDDEN, FN_now},
    {A_parse, FIXED_NATIVE, KEY_HIDDEN, FN_date_parse},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_DATE_PROTO},
};
static const js_fixed_t date_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_DATE},
    {A_getDate, FIXED_NATIVE, KEY_HIDDEN, FN_get_day},
    {A_getDay, FIXED_NATIVE, KEY_HIDDEN, FN_get_weekday},
    {A_getFullYear, FIXED_NATIVE, KEY_HIDDEN, FN_get_year},
    {A_getHours, FIXED_NATIVE, KEY_HIDDEN, FN_get_hours},
    {A_getMilliseconds, FIXED_NATIVE, KEY_HIDDEN, FN_get_milliseconds},
    {A_getMinutes, FIXED_NATIVE, KEY_HIDDEN, FN_get_minutes},
    {A_getMonth, FIXED_NATIVE, KEY_HIDDEN, FN_get_month},
    {A_getSeconds, FIXED_NATIVE, KEY_HIDDEN, FN_get_seconds},
    {A_getTime, FIXED_NATIVE, KEY_HIDDEN, FN_number_value},
    {A_getTimezoneOffset, FIXED_NATIVE, KEY_HIDDEN, FN_date_zone},
    {A_getUTCDate, FIXED_NATIVE, KEY_HIDDEN, FN_get_utc_day},
    {A_getUTCDay, FIXED_NATIVE, KEY_HIDDEN, FN_get_utc_weekday},
    {A_getUTCFullYear, FIXED_NATIVE, KEY_HIDDEN, FN_get_utc_year},
    {A_getUTCHours, FIXED_NATIVE, KEY_HIDDEN, FN_get_utc_hours},
    {A_getUTCMilliseconds, FIXED_NATIVE, KEY_HIDDEN, FN_get_utc_milliseconds},
    {A_getUTCMinutes, FIXED_NATIVE, KEY_HIDDEN, FN_get_utc_minutes},
    {A_getUTCMonth, FIXED_NATIVE, KEY_HIDDEN, FN_get_utc_month},
    {A_getUTCSeconds, FIXED_NATIVE, KEY_HIDDEN, FN_get_utc_seconds},
    {A_setDate, FIXED_NATIVE, KEY_HIDDEN, FN_set_day},
    {A_setFullYear, FIXED_NATIVE, KEY_HIDDEN, FN_set_year},
    {A_setHours, FIXED_NATIVE, KEY_HIDDEN, FN_set_hours},
    {A_setMilliseconds, FIXED_NATIVE, KEY_HIDDEN, FN_set_milliseconds},
    {A_setMinutes, FIXED_NATIVE, KEY_HIDDEN, FN_set_minutes},
    {A_setMonth, FIXED_NATIVE, KEY_HIDDEN, FN_set_month},
    {A_setSeconds, FIXED_NATIVE, KEY_HIDDEN, FN_set_seconds},
    {A_setTime, FIXED_NATIVE, KEY_HIDDEN, FN_set_time},
    {A_toDateString, FIXED_NATIVE, KEY_HIDDEN, FN_date_text_date},
    {A_toGMTString, FIXED_NATIVE, KEY_HIDDEN, FN_date_utc_text},
    {A_toISOString, FIXED_NATIVE, KEY_HIDDEN, FN_date_iso},
    {A_toJSON, FIXED_NATIVE, KEY_HIDDEN, FN_date_json},
    {A_toLocaleDateString, FIXED_NATIVE, KEY_HIDDEN, FN_date_local_date},
    {A_toLocaleString, FIXED_NATIVE, KEY_HIDDEN, FN_date_local},
    {A_toLocaleTimeString, FIXED_NATIVE, KEY_HIDDEN, FN_date_local_time},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_date_text},
    {A_toUTCString, FIXED_NATIVE, KEY_HIDDEN, FN_date_utc_text},
    {A_valueOf, FIXED_NATIVE, KEY_HIDDEN, FN_number_value},
    {A_symbol_to_primitive, FIXED_LIBRARY, KEY_HIDDEN, LIB_date_primitive},
    {A_symbol_tag, FIXED_NAME, KEY_HIDDEN, A_Date},
};
static const js_fixed_t node_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Node},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_NODE_PROTO},
};
static const js_fixed_t node_proto_table[] = {
    {A_addEventListener, FIXED_LIBRARY, KEY_HIDDEN, LIB_listen},
    {A_after, FIXED_NATIVE, KEY_HIDDEN, FN_after},
    {A_append, FIXED_NATIVE, KEY_HIDDEN, FN_append},
    {A_appendChild, FIXED_NATIVE, KEY_HIDDEN, FN_append_child},
    {A_before, FIXED_NATIVE, KEY_HIDDEN, FN_before},
    {A_childNodes, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_child_nodes},
    {A_children, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_children},
    {A_cloneNode, FIXED_NATIVE, KEY_HIDDEN, FN_clone_node},
    {A_compareDocumentPosition, FIXED_NATIVE, KEY_HIDDEN, FN_compare_position},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_NODE},
    {A_contains, FIXED_NATIVE, KEY_HIDDEN, FN_contains},
    {A_data, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_text},
    {A_dispatchEvent, FIXED_LIBRARY, KEY_HIDDEN, LIB_dispatch},
    {A_firstChild, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_first_child},
    {A_firstElementChild, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_first_element},
    {A_getElementById, FIXED_NATIVE, KEY_HIDDEN, FN_by_id},
    {A_getElementsByClassName, FIXED_NATIVE, KEY_HIDDEN, FN_by_class},
    {A_getElementsByName, FIXED_NATIVE, KEY_HIDDEN, FN_by_name},
    {A_getElementsByTagName, FIXED_NATIVE, KEY_HIDDEN, FN_by_tag},
    {A_getRootNode, FIXED_NATIVE, KEY_HIDDEN, FN_root},
    {A_innerText, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_text},
    {A_insertBefore, FIXED_NATIVE, KEY_HIDDEN, FN_insert_before},
    {A_isConnected, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_is_connected},
    {A_lastChild, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_last_child},
    {A_lastElementChild, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_last_element},
    {A_localName, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_local_name},
    {A_nextElementSibling, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_next_element},
    {A_nextSibling, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_next_sibling},
    {A_nodeName, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_node_name},
    {A_nodeType, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_node_type},
    {A_nodeValue, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_text},
    {A_normalize, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_ownerDocument, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_owner},
    {A_parentElement, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_parent_element},
    {A_parentNode, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_parent},
    {A_prepend, FIXED_NATIVE, KEY_HIDDEN, FN_prepend},
    {A_previousElementSibling, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_previous_element},
    {A_previousSibling, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_previous_sibling},
    {A_querySelector, FIXED_NATIVE, KEY_HIDDEN, FN_query},
    {A_querySelectorAll, FIXED_NATIVE, KEY_HIDDEN, FN_query_all},
    {A_remove, FIXED_NATIVE, KEY_HIDDEN, FN_remove_node},
    {A_removeChild, FIXED_NATIVE, KEY_HIDDEN, FN_remove_child},
    {A_removeEventListener, FIXED_LIBRARY, KEY_HIDDEN, LIB_unlisten},
    {A_replaceChild, FIXED_NATIVE, KEY_HIDDEN, FN_replace_child},
    {A_replaceChildren, FIXED_NATIVE, KEY_HIDDEN, FN_replace_children},
    {A_replaceWith, FIXED_NATIVE, KEY_HIDDEN, FN_replace_with},
    {A_tagName, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_node_name},
    {A_textContent, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_text},
};
static const js_fixed_t element_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Element},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_ELEMENT_PROTO},
};
static const js_fixed_t element_proto_table[] = {
    {A_action, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_action},
    {A_alt, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_alt},
    {A_async, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, NATIVE_ID + 1 + A_async},
    {A_attributes, FIXED_LIBRARY, KEY_HIDDEN | KEY_PAIR | KEY_CONST, LIB_attributes},
    {A_blur, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_checked, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, NATIVE_ID + 1 + A_checked},
    {A_classList, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_classes},
    {A_className, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_class},
    {A_click, FIXED_LIBRARY, KEY_HIDDEN, LIB_click},
    {A_clientHeight, FIXED_INT, KEY_HIDDEN | KEY_CONST, 135},
    {A_clientWidth, FIXED_INT, KEY_HIDDEN | KEY_CONST, 240},
    {A_closest, FIXED_NATIVE, KEY_HIDDEN, FN_closest},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_ELEMENT},
    {A_content, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_content},
    {A_dataset, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_dataset},
    {A_defaultValue, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_value},
    {A_defer, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, NATIVE_ID + 1 + A_defer},
    {A_dir, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_dir},
    {A_disabled, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, NATIVE_ID + 1 + A_disabled},
    {A_elements, FIXED_LIBRARY, KEY_HIDDEN | KEY_PAIR | KEY_CONST, LIB_options},
    {A_focus, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_form, FIXED_LIBRARY, KEY_HIDDEN | KEY_PAIR | KEY_CONST, LIB_form},
    {A_getAttribute, FIXED_NATIVE, KEY_HIDDEN, FN_get_attribute},
    {A_getAttributeNames, FIXED_NATIVE, KEY_HIDDEN, FN_attribute_names},
    {A_getBoundingClientRect, FIXED_LIBRARY, KEY_HIDDEN, LIB_box},
    {A_getClientRects, FIXED_LIBRARY, KEY_HIDDEN, LIB_none},
    {A_hasAttribute, FIXED_NATIVE, KEY_HIDDEN, FN_has_attribute},
    {A_hash, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_hash},
    {A_hidden, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, NATIVE_ID + 1 + A_hidden},
    {A_host, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_host},
    {A_hostname, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_hostname},
    {A_href, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_href},
    {A_htmlFor, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_for},
    {A_id, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_id},
    {A_innerHTML, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_html},
    {A_insertAdjacentElement, FIXED_LIBRARY, KEY_HIDDEN, LIB_adjacent},
    {A_insertAdjacentHTML, FIXED_LIBRARY, KEY_HIDDEN, LIB_adjacent},
    {A_lang, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_lang},
    {A_matches, FIXED_NATIVE, KEY_HIDDEN, FN_matches},
    {A_media, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_media},
    {A_method, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_method},
    {A_name, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_name},
    {A_offsetHeight, FIXED_INT, KEY_HIDDEN | KEY_CONST, 135},
    {A_offsetLeft, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_offsetTop, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_offsetWidth, FIXED_INT, KEY_HIDDEN | KEY_CONST, 240},
    {A_options, FIXED_LIBRARY, KEY_HIDDEN | KEY_PAIR | KEY_CONST, LIB_options},
    {A_outerHTML, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_outer_html},
    {A_pathname, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_pathname},
    {A_placeholder, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_placeholder},
    {A_port, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_port},
    {A_protocol, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_protocol},
    {A_rel, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_rel},
    {A_removeAttribute, FIXED_NATIVE, KEY_HIDDEN, FN_remove_attribute},
    {A_scrollHeight, FIXED_INT, KEY_HIDDEN | KEY_CONST, 135},
    {A_scrollIntoView, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_scrollLeft, FIXED_INT, KEY_HIDDEN, 0},
    {A_scrollTop, FIXED_INT, KEY_HIDDEN, 0},
    {A_scrollWidth, FIXED_INT, KEY_HIDDEN | KEY_CONST, 240},
    {A_search, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_search_part},
    {A_selected, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, NATIVE_ID + 1 + A_selected},
    {A_selectedIndex, FIXED_LIBRARY, KEY_HIDDEN | KEY_PAIR, LIB_chosen},
    {A_setAttribute, FIXED_NATIVE, KEY_HIDDEN, FN_set_attribute},
    {A_src, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_src},
    {A_style, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_style},
    {A_submit, FIXED_NATIVE, KEY_HIDDEN, FN_submit},
    {A_target, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_target},
    {A_text, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_text},
    {A_title, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_title},
    {A_type, FIXED_ATTRIBUTE, KEY_HIDDEN | KEY_PAIR, A_type},
    {A_value, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_value},
};
static const js_fixed_t document_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Document},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_DOCUMENT_PROTO},
};
static const js_fixed_t document_proto_table[] = {
    {A_URL, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_href_text},
    {A_activeElement, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_body},
    {A_baseURI, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_href_text},
    {A_body, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_body},
    {A_close, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_DOCUMENT},
    {A_cookie, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_createComment, FIXED_NATIVE, KEY_HIDDEN, FN_create_comment},
    {A_createDocumentFragment, FIXED_NATIVE, KEY_HIDDEN, FN_create_fragment},
    {A_createElement, FIXED_NATIVE, KEY_HIDDEN, FN_create_element},
    {A_createElementNS, FIXED_NATIVE, KEY_HIDDEN, FN_create_in_space},
    {A_createEvent, FIXED_LIBRARY, KEY_HIDDEN, LIB_create_event},
    {A_createHTMLDocument, FIXED_NATIVE, KEY_HIDDEN, FN_new_document},
    {A_createTextNode, FIXED_NATIVE, KEY_HIDDEN, FN_create_text},
    {A_currentScript, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_current_script},
    {A_defaultView, FIXED_BUILTIN, KEY_HIDDEN, B_GLOBAL},
    {A_documentElement, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_document_element},
    {A_domain, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_hostname},
    {A_head, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_head},
    {A_implementation, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_owner},
    {A_importNode, FIXED_LIBRARY, KEY_HIDDEN, LIB_import_node},
    {A_location, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR, FN_location},
    {A_open, FIXED_NATIVE, KEY_HIDDEN, FN_nothing},
    {A_parseFromString, FIXED_NATIVE, KEY_HIDDEN, FN_parse_document},
    {A_readyState, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_ready_state},
    {A_referrer, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_scrollingElement, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_document_element},
    {A_title, FIXED_LIBRARY, KEY_HIDDEN | KEY_PAIR, LIB_title},
    {A_visibilityState, FIXED_NAME, KEY_HIDDEN, A_visible},
    {A_write, FIXED_LIBRARY, KEY_HIDDEN, LIB_write_all},
    {A_writeln, FIXED_LIBRARY, KEY_HIDDEN, LIB_write_all},
};
static const js_fixed_t style_proto_table[] = {
    {A_getPropertyValue, FIXED_NATIVE, KEY_HIDDEN, FN_get_property},
    {A_removeProperty, FIXED_NATIVE, KEY_HIDDEN, FN_remove_property},
    {A_setProperty, FIXED_NATIVE, KEY_HIDDEN, FN_set_property},
};
static const js_fixed_t classes_proto_table[] = {
    {A_add, FIXED_NATIVE, KEY_HIDDEN, FN_class_add},
    {A_contains, FIXED_NATIVE, KEY_HIDDEN, FN_class_contains},
    {A_remove, FIXED_NATIVE, KEY_HIDDEN, FN_class_remove},
    {A_toggle, FIXED_NATIVE, KEY_HIDDEN, FN_class_toggle},
};
static const js_fixed_t symbol_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_SYMBOL},
    {A_description, FIXED_NATIVE, KEY_HIDDEN | KEY_PAIR | KEY_CONST, FN_description},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_symbol_text},
    {A_valueOf, FIXED_NATIVE, KEY_HIDDEN, FN_itself},
};
static const js_fixed_t error_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Error},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_ERROR_PROTO},
};
static const js_fixed_t error_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_ERROR},
    {A_message, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Error},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_error_text},
};
static const js_fixed_t type_error_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_TypeError},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_TYPE_ERROR_PROTO},
};
static const js_fixed_t type_error_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_TYPE_ERROR},
    {A_message, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_TypeError},
};
static const js_fixed_t range_error_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_RangeError},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_RANGE_ERROR_PROTO},
};
static const js_fixed_t range_error_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_RANGE_ERROR},
    {A_message, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_RangeError},
};
static const js_fixed_t reference_error_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_ReferenceError},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_REFERENCE_ERROR_PROTO},
};
static const js_fixed_t reference_error_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_REFERENCE_ERROR},
    {A_message, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_ReferenceError},
};
static const js_fixed_t syntax_error_table[] = {
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_SyntaxError},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_SYNTAX_ERROR_PROTO},
};
static const js_fixed_t syntax_error_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_SYNTAX_ERROR},
    {A_message, FIXED_NAME, KEY_HIDDEN, NAME_EMPTY},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_SyntaxError},
};
/* end of the tables */

static const js_fixed_t nothing_table[1];

/* clang-format off */
static const struct {
    const js_fixed_t *table;
    uint8_t count;
    int8_t proto;
    int16_t call; /* -1: none */
} builtins[JS_BUILTINS] = {
#define T(table) table##_table, sizeof table##_table / sizeof *table##_table
#define PAIR(id, name, proto, call) \
    [id] = {T(name), proto, call}, [id + 1] = {T(name##_proto), B_OBJECT_PROTO, -1}
    [B_GLOBAL] = {T(global), B_OBJECT_PROTO, -1},
    [B_INTERNAL] = {T(internal), -1, -1},
    [B_MATH] = {T(math), B_OBJECT_PROTO, -1},
    [B_JSON] = {T(json), B_OBJECT_PROTO, -1},
    [B_ITERATOR_PROTO] = {T(iterator_proto), B_OBJECT_PROTO, -1},
    [B_CURSOR_PROTO] = {T(cursor_proto), B_ITERATOR_PROTO, -1},
    [B_GENERATOR_PROTO] = {T(generator_proto), B_ITERATOR_PROTO, -1},
    [B_OBJECT] = {T(object), B_FUNCTION_PROTO, FN_object},
    [B_OBJECT_PROTO] = {T(object_proto), -1, -1},
    PAIR(B_FUNCTION, function, B_FUNCTION_PROTO, FN_function),
    PAIR(B_ARRAY, array, B_FUNCTION_PROTO, FN_array),
    PAIR(B_STRING, string, B_FUNCTION_PROTO, FN_string),
    PAIR(B_NUMBER, number, B_FUNCTION_PROTO, FN_number),
    PAIR(B_BOOLEAN, boolean, B_FUNCTION_PROTO, FN_boolean),
    PAIR(B_SYMBOL, symbol, B_FUNCTION_PROTO, FN_symbol),
    PAIR(B_REGEXP, regexp, B_FUNCTION_PROTO, FN_regexp),
    PAIR(B_MAP, map, B_FUNCTION_PROTO, FN_map),
    PAIR(B_SET, set, B_FUNCTION_PROTO, FN_set),
    PAIR(B_WEAK_MAP, weak_map, B_FUNCTION_PROTO, FN_weak_map),
    PAIR(B_WEAK_SET, weak_set, B_FUNCTION_PROTO, FN_weak_set),
    PAIR(B_PROMISE, promise, B_FUNCTION_PROTO, FN_promise),
    PAIR(B_DATE, date, B_FUNCTION_PROTO, FN_date),
    PAIR(B_ERROR, error, B_FUNCTION_PROTO, FN_error),
#define KIND(id, name) \
    [id] = {T(name), B_ERROR, FN_error}, [id + 1] = {T(name##_proto), B_ERROR_PROTO, -1}
    KIND(B_TYPE_ERROR, type_error),
    KIND(B_RANGE_ERROR, range_error),
    KIND(B_REFERENCE_ERROR, reference_error),
    KIND(B_SYNTAX_ERROR, syntax_error),
    PAIR(B_NODE, node, B_FUNCTION_PROTO, FN_node),
    [B_ELEMENT] = {T(element), B_NODE, FN_node}, [B_ELEMENT_PROTO] = {T(element_proto), B_NODE_PROTO, -1},
    [B_DOCUMENT] = {T(document), B_NODE, FN_node},
    [B_DOCUMENT_PROTO] = {T(document_proto), B_NODE_PROTO, -1},
    [B_STYLE_PROTO] = {T(style_proto), B_OBJECT_PROTO, -1},
    [B_CLASSES_PROTO] = {T(classes_proto), B_OBJECT_PROTO, -1},
    PAIR(B_EVENT, event, B_FUNCTION_PROTO, FN_event),
    PAIR(B_OBSERVER, observer, B_FUNCTION_PROTO, FN_observer),
    [B_BROWSER] = {T(browser), B_OBJECT_PROTO, -1},
    [B_STORAGE] = {T(storage), B_OBJECT_PROTO, -1},
    PAIR(B_URL, url, B_FUNCTION_PROTO, FN_url),
    PAIR(B_PARAMS, params, B_FUNCTION_PROTO, FN_params),
    PAIR(B_REQUEST, request, B_FUNCTION_PROTO, FN_request),
    [B_LOCATION] = {T(location), B_URL_PROTO, -1},
    [B_PAGE] = {nothing_table, 0, B_OBJECT_PROTO, -1}, /* or the document of a page */
};
/* clang-format on */

const js_fixed_t *js_fixed(unsigned builtin, uint32_t *count)
{
    *count = builtins[builtin].count;
    return builtins[builtin].table;
}

int js_builtin_proto(unsigned builtin)
{
    return builtins[builtin].proto;
}

int js_builtin_call(unsigned builtin)
{
    return builtins[builtin].call;
}

val_t js_fixed_value(js_vm_t *vm, const js_fixed_t *f)
{
    switch (f->what) {
    case FIXED_NATIVE:
        return NATIVE(f->value);
    case FIXED_LIBRARY:
        return (val_t)f->value << 8 | V_LIBRARY;
    case FIXED_BUILTIN:
        return js_builtin(vm, (unsigned)f->value);
    case FIXED_INT:
        return from_int(f->value);
    case FIXED_DOUBLE:
        return js_number(vm, doubles[f->value]);
    case FIXED_NAME:
        return NAME(f->value);
    case FIXED_ATTRIBUTE:
        return NATIVE(f->value >= FIXED_CLASS ? FN_node : FN_reflect) |
               (val_t)(f->value % FIXED_CLASS) << REFLECT_SHIFT;
    default:
        return NAME(f->value) | V_SYMBOL;
    }
}

/* --- The library in JavaScript --- */

js_source_t js_library(void)
{
    return (js_source_t){.src = (const char *)&library, .size = offsetof(__typeof__(library), end)};
}

/* As a table has it, where the name of an internal one is 0. */
uint32_t js_library_name(uint32_t id)
{
    for (unsigned i = 0; i < JS_BUILTINS; i++) {
        uint32_t n;
        for (const js_fixed_t *f = js_fixed(i, &n); n--; f++)
            if (f->what == FIXED_LIBRARY && f->value == id && f->name)
                return f->name;
    }
    return NAME_EMPTY;
}

static val_t library_info(js_vm_t *vm, uint32_t id, unsigned name, unsigned more)
{
    return js_info(vm, functions[id], functions[id + 1] - 1u, F_METHOD, name, more | INFO_STRICT);
}

val_t js_library_info(js_vm_t *vm, uint32_t id)
{
    val_t *at = &cell(vm, vm->root[ROOT_LIBRARY])[1 + id];
    if (!*at)
        *at = library_info(vm, id, js_library_name(id), 0);
    return *at;
}

val_t js_default_constructor(js_vm_t *vm, bool derived, uint32_t name, unsigned more)
{
    return library_info(vm, derived ? LIB_derived : LIB_base, name, more);
}
