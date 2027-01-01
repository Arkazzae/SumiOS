/* What a script finds there from the start: functions in C, those in JavaScript from js_library.h,
 * and the tables that say where they are. The tables stay in flash. An object of a script only takes
 * memory for what the script changes in it. */
#include "js_scan.h"
#include "js_vm.h"
#include <float.h>
#include <math.h>

static val_t argument(const val_t *args, int count, int i)
{
    return i < count ? args[-i] : V_UNDEFINED;
}

static val_t type_error(js_vm_t *vm, const char *text, val_t what)
{
    js_throw(vm, B_TYPE_ERROR, text, what);
    return V_NONE;
}

/* A place counted from the start or, when it is negative, from the end. */
static bool place_argument(js_vm_t *vm, val_t *args, int count, int i, uint32_t length,
                           uint32_t otherwise, uint32_t *to)
{
    double x;
    *to = otherwise;
    if (i >= count || args[-i] == V_UNDEFINED)
        return true;
    if (!js_to_number(vm, &args[-i], &x))
        return false;
    x = isnan(x) ? 0 : trunc(x);
    if (x < 0)
        x += length;
    *to = x < 0 ? 0 : x > length ? length : (uint32_t)x;
    return true;
}

static bool is_array(const js_vm_t *vm, val_t v)
{
    return is_kind(vm, v, C_ARRAY) || is_kind(vm, v, C_ARGUMENTS);
}

static uint32_t length_of(const js_vm_t *vm, val_t array)
{
    return (uint32_t)to_int(cell(vm, array)[ARRAY_LENGTH]);
}

/* --- For everything --- */

static val_t n_print(js_vm_t *vm, val_t *args, int count)
{
    for (int i = 0; i < count; i++)
        if (!js_to_string(vm, &args[-i]))
            return V_NONE;
    for (int i = 0; i < count; i++) {
        js_text_t t = js_text(vm, args[-i]);
        if (i)
            vm->host->print(vm->of_host, " ", 1);
        vm->host->print(vm->of_host, t.p, t.n);
    }
    vm->host->print(vm->of_host, "\n", 1);
    return V_UNDEFINED;
}

static val_t n_parse_int(js_vm_t *vm, val_t *args, int count)
{
    double x = 0, base = 0;
    if (!count)
        return js_number(vm, (double)NAN);
    if (is_int(args[0]) && count < 2)
        return args[0];
    if (!js_to_string(vm, &args[0]) || (count > 1 && !js_to_number(vm, &args[-1], &base)))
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
    for (stop = p; stop < end && *stop != '_' && *stop != '.'; stop++) /* These do not count here. */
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

static val_t n_parse_float(js_vm_t *vm, val_t *args, int count)
{
    double x = 0;
    if (!count)
        return js_number(vm, (double)NAN);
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

static val_t n_is_nan(js_vm_t *vm, val_t *args, int count)
{
    double x = NAN;
    return !count || js_to_number(vm, &args[0], &x) ? BOOL(isnan(x)) : V_NONE;
}

static val_t n_is_finite(js_vm_t *vm, val_t *args, int count)
{
    double x = NAN;
    return !count || js_to_number(vm, &args[0], &x) ? BOOL(isfinite(x)) : V_NONE;
}

static val_t n_is_object(js_vm_t *vm, val_t *args, int count)
{
    return BOOL(is_thing(vm, argument(args, count, 0)));
}

/* --- Objects --- */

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

static val_t n_object(js_vm_t *vm, val_t *args, int count)
{
    val_t v = argument(args, count, 0), target = vm->root[ROOT_TARGET];
    if (is_nullish(v) || (target != V_UNDEFINED && target != args[1]))
        return new_object(vm, B_OBJECT_PROTO);
    if (is_thing(vm, v))
        return v;
    return wrapped(vm,
                   is_symbol(v)          ? B_SYMBOL_PROTO
                   : is_string(vm, v)    ? B_STRING_PROTO
                   : is_number(vm, v)    ? B_NUMBER_PROTO
                                         : B_BOOLEAN_PROTO,
                   v);
}

static val_t keys_of(js_vm_t *vm, val_t v, unsigned what)
{
    return is_nullish(v) ? type_error(vm, "Cannot convert %s to object", v) : js_keys(vm, v, what);
}

static val_t n_keys(js_vm_t *vm, val_t *args, int count)
{
    return keys_of(vm, argument(args, count, 0), 0);
}

static val_t n_names(js_vm_t *vm, val_t *args, int count)
{
    return keys_of(vm, argument(args, count, 0), KEYS_HIDDEN);
}

/* With the symbols, for copies. */
static val_t n_all_keys(js_vm_t *vm, val_t *args, int count)
{
    val_t v = argument(args, count, 0), keys = keys_of(vm, v, 0), more;
    if (!keys || !is_object(vm, v) || !(more = js_keys(vm, v, KEYS_SYMBOLS)))
        return keys;
    for (uint32_t i = 0; i < length_of(vm, more); i++)
        if (!js_append(vm, keys, js_item(vm, cell(vm, more), i)))
            return V_NONE;
    return keys;
}

static val_t n_create(js_vm_t *vm, val_t *args, int count)
{
    val_t proto = argument(args, count, 0);
    if (proto != V_NULL && !is_object(vm, proto))
        return type_error(vm, "Object prototype may only be an Object or null: %s", proto);
    return js_object(vm, C_OBJECT, O_WORDS, proto == V_NULL ? V_NONE : proto);
}

static val_t n_get_proto(js_vm_t *vm, val_t *args, int count)
{
    val_t v = argument(args, count, 0);
    if (is_nullish(v))
        return type_error(vm, "Cannot convert %s to object", v);
    v = js_proto_of(vm, v);
    return v ? v : vm->step ? V_NONE : V_NULL;
}

static bool set_proto(js_vm_t *vm, val_t of, val_t proto)
{
    if (!is_object(vm, of))
        return true;
    for (val_t p = is_object(vm, proto) ? proto : V_NONE; p; p = cell(vm, p)[O_PROTO])
        if (p == of) {
            type_error(vm, "Cyclic __proto__ value", V_NONE);
            return false;
        }
    cell(vm, of)[O_PROTO] = is_object(vm, proto) ? proto : V_NONE;
    return true;
}

static val_t n_set_proto(js_vm_t *vm, val_t *args, int count)
{
    val_t of = argument(args, count, 0), proto = argument(args, count, 1);
    if (is_nullish(of) || (proto != V_NULL && !is_thing(vm, proto)))
        return type_error(vm, "Object prototype may only be an Object or null: %s", proto);
    return set_proto(vm, of, proto) ? of : V_NONE;
}

static val_t n_proto(js_vm_t *vm, val_t *args, int count)
{
    if (!count) {
        args[0] = args[2];
        return n_get_proto(vm, args, 1);
    }
    if (args[0] != V_NULL && !is_thing(vm, args[0]))
        return V_UNDEFINED;
    return set_proto(vm, args[2], args[0]) ? V_UNDEFINED : V_NONE;
}

/* An own property as it is, for $define(o, k, v). */
static val_t n_set_own(js_vm_t *vm, val_t *args, int count)
{
    val_t key;
    return count == 3 && js_to_key(vm, &args[-1], &key) &&
                   js_define(vm, args[0], key, args[-2], 0)
               ? V_UNDEFINED
               : V_NONE;
}

static val_t n_define(js_vm_t *vm, val_t *args, int count)
{
    static const struct {
        uint16_t name, flag;
    } bits[] = {{A_writable, KEY_CONST}, {A_enumerable, KEY_HIDDEN}, {A_configurable, KEY_FIXED}};
    js_found_t own = {V_UNDEFINED, KEY_CONST | KEY_HIDDEN | KEY_FIXED}, found;
    val_t key, of = argument(args, count, 0), how = argument(args, count, 2);
    if (!is_object(vm, of))
        return is_thing(vm, of) ? of : type_error(vm, "%s is not an object", of);
    if (!is_thing(vm, how))
        return type_error(vm, "Property description must be an object: %s", how);
    if (!js_to_key(vm, &args[-1], &key))
        return V_NONE;
    bool there = js_own(vm, of, key, &own);
    unsigned flags = own.flags & KEY_FLAGS;
    val_t value = own.value, part[2];
    bool given[2];
    for (unsigned i = 0; i < 3 && !vm->step; i++)
        if (js_lookup(vm, how, NAME(bits[i].name), &found))
            flags = js_truth(vm, found.value) ? flags & ~(unsigned)bits[i].flag
                                              : flags | bits[i].flag;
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
        return type_error(vm, "Cannot redefine property: %s", args[-1]);
    if ((!there && *cell(vm, of) & HEAD_BIT))
        return type_error(vm, "Cannot define property %s, object is not extensible", args[-1]);
    return js_define(vm, of, key, value, flags) ? of : V_NONE;
}

static val_t n_describe(js_vm_t *vm, val_t *args, int count)
{
    val_t key, of = argument(args, count, 0), o;
    js_found_t own;
    if (is_nullish(of))
        return type_error(vm, "Cannot convert %s to object", of);
    if (count < 2)
        return V_UNDEFINED;
    if (!js_to_key(vm, &args[-1], &key))
        return V_NONE;
    if (!js_own(vm, of, key, &own))
        return vm->step ? V_NONE : V_UNDEFINED;
    if (!(o = new_object(vm, B_OBJECT_PROTO)) || !js_expect(vm, o, 4))
        return V_NONE;
    bool frozen = is_object(vm, of) && *cell(vm, of) & HEAD_BIT;
    if (own.flags & KEY_PAIR) {
        const uint32_t *pair = is_cell(own.value) ? cell(vm, own.value) : NULL;
        val_t get = pair ? pair[PAIR_GET] : own.value, set = pair ? pair[PAIR_SET] : V_NONE;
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

static val_t n_freeze(js_vm_t *vm, val_t *args, int count)
{
    val_t v = argument(args, count, 0);
    if (is_object(vm, v))
        *cell(vm, v) |= HEAD_BIT;
    return v;
}

static val_t n_is_frozen(js_vm_t *vm, val_t *args, int count)
{
    val_t v = argument(args, count, 0);
    return BOOL(!is_object(vm, v) || *cell(vm, v) & HEAD_BIT);
}

static val_t has_own(js_vm_t *vm, val_t of, val_t *at, unsigned not)
{
    js_found_t own;
    val_t key;
    if (is_nullish(of))
        return type_error(vm, "Cannot convert %s to object", of);
    if (!js_to_key(vm, at, &key))
        return V_NONE;
    bool there = js_own(vm, of, key, &own);
    return vm->step ? V_NONE : BOOL(there && !(own.flags & not));
}

static val_t n_has_own(js_vm_t *vm, val_t *args, int count)
{
    return count < 2 ? V_FALSE : has_own(vm, args[0], &args[-1], 0);
}

static val_t n_has_own_property(js_vm_t *vm, val_t *args, int count)
{
    return !count ? V_FALSE : has_own(vm, args[2], &args[0], 0);
}

static val_t n_is_enumerable(js_vm_t *vm, val_t *args, int count)
{
    return !count ? V_FALSE : has_own(vm, args[2], &args[0], KEY_HIDDEN);
}

static val_t n_is_proto_of(js_vm_t *vm, val_t *args, int count)
{
    val_t v = argument(args, count, 0);
    for (v = is_thing(vm, v) ? js_proto_of(vm, v) : V_NONE; v; v = cell(vm, v)[O_PROTO])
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

static val_t n_object_text(js_vm_t *vm, val_t *args, int count)
{
    val_t v = args[2];
    js_found_t found;
    const char *name = "Object";
    (void)count;
    if (!is_nullish(v) && js_lookup(vm, v, NAME(A_symbol_tag) | V_SYMBOL, &found) &&
        is_string(vm, found.value)) {
        val_t text[] = {js_string(vm, "[object ", 8), found.value, NAME(']')};
        return joined(vm, text, 3);
    }
    if (vm->step)
        return V_NONE;
    if (is_kind(vm, v, C_WRAPPER))
        v = cell(vm, v)[WRAPPER_VALUE];
    if (is_nullish(v))
        name = v == V_NULL ? "Null" : "Undefined";
    else if (js_callable(vm, v))
        name = "Function";
    else if (is_number(vm, v))
        name = "Number";
    else if (is_string(vm, v) && !is_symbol(v))
        name = "String";
    else if (v == V_TRUE || v == V_FALSE)
        name = "Boolean";
    else if (is_cell(v)) {
        unsigned kind = kind_of(cell(vm, v));
        name = kind == C_ARRAY       ? "Array"
               : kind == C_ERROR     ? "Error"
               : kind == C_ARGUMENTS ? "Arguments"
                                     : name;
    }
    char text[32] = "[object ";
    uint32_t n = 8 + (uint32_t)strlen(name);
    memcpy(text + 8, name, n - 8);
    text[n++] = ']';
    return js_string(vm, text, n);
}

static val_t n_itself(js_vm_t *vm, val_t *args, int count)
{
    (void)vm, (void)count;
    return args[2];
}

/* --- Functions --- */

static val_t n_function(js_vm_t *vm, val_t *args, int count)
{
    (void)args, (void)count;
    return type_error(vm, "Code from text is not supported", V_NONE);
}

static val_t n_function_text(js_vm_t *vm, val_t *args, int count)
{
    val_t f = args[2], name = NAME(NAME_EMPTY), behind = V_NONE;
    js_found_t found;
    bool method = false;
    (void)count;
    if (!js_callable(vm, f))
        return type_error(vm, "%s is not a function", f);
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

static bool needs_array(js_vm_t *vm, const val_t *args, bool change)
{
    if (!is_array(vm, args[2])) {
        type_error(vm, "%s is not an array", args[2]);
        return false;
    }
    if (change && *cell(vm, args[2]) & HEAD_BIT) {
        type_error(vm, "This array is frozen", V_NONE);
        return false;
    }
    return true;
}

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

static val_t n_array(js_vm_t *vm, val_t *args, int count)
{
    val_t array;
    if (count == 1 && is_number(vm, args[0])) {
        double n = js_double(vm, args[0]);
        if (n < 0 || n != floor(n) || n >= 1 << 30) {
            js_throw(vm, B_RANGE_ERROR, "Invalid array length", V_NONE);
            return V_NONE;
        }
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

static val_t n_is_array(js_vm_t *vm, val_t *args, int count)
{
    return BOOL(is_kind(vm, argument(args, count, 0), C_ARRAY));
}

static val_t n_push(js_vm_t *vm, val_t *args, int count)
{
    if (!needs_array(vm, args, true))
        return V_NONE;
    uint32_t n = length_of(vm, args[2]);
    for (int i = 0; i < count; i++)
        if (!js_append(vm, args[2], args[-i])) {
            js_set_length(vm, args[2], n);
            return V_NONE;
        }
    return from_int((int32_t)length_of(vm, args[2]));
}

static val_t n_pop(js_vm_t *vm, val_t *args, int count)
{
    (void)count;
    if (!needs_array(vm, args, true))
        return V_NONE;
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

static val_t n_shift(js_vm_t *vm, val_t *args, int count)
{
    (void)count;
    if (!needs_array(vm, args, true))
        return V_NONE;
    uint32_t n = length_of(vm, args[2]);
    if (!n)
        return V_UNDEFINED;
    if (!whole(vm, args[2], n))
        return V_NONE;
    val_t *p = items(vm, args[2]), v = *p;
    memmove(p, p + 1, 4 * (n - 1));
    p[n - 1] = V_NONE;
    cell(vm, args[2])[ARRAY_LENGTH] = from_int((int32_t)n - 1);
    vm->steps -= (int32_t)(n / 64);
    return v ? v : V_UNDEFINED;
}

static val_t n_unshift(js_vm_t *vm, val_t *args, int count)
{
    if (!needs_array(vm, args, true))
        return V_NONE;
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
    vm->steps -= (int32_t)(n / 64);
    return from_int((int32_t)(n + more));
}

static val_t n_slice(js_vm_t *vm, val_t *args, int count)
{
    uint32_t from, to;
    if (!needs_array(vm, args, false))
        return V_NONE;
    uint32_t n = length_of(vm, args[2]);
    if (!place_argument(vm, args, count, 0, n, 0, &from) ||
        !place_argument(vm, args, count, 1, n, n, &to))
        return V_NONE;
    val_t array = array_with(vm, to > from ? to - from : 0);
    for (uint32_t i = from; i < to && array; i++)
        items(vm, array)[i - from] = js_item(vm, cell(vm, args[2]), i);
    vm->steps -= to > from ? (int32_t)((to - from) / 32) : 0;
    return array;
}

static val_t n_splice(js_vm_t *vm, val_t *args, int count)
{
    uint32_t from, gone;
    double x = 0;
    if (!needs_array(vm, args, true))
        return V_NONE;
    uint32_t n = length_of(vm, args[2]), new = count > 2 ? (uint32_t)count - 2 : 0;
    if (!place_argument(vm, args, count, 0, n, 0, &from) ||
        (count > 1 && !js_to_number(vm, &args[-1], &x)))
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
    vm->steps -= (int32_t)(n / 64);
    return array;
}

static val_t n_concat(js_vm_t *vm, val_t *args, int count)
{
    uint32_t n = 0, at = 0;
    if (!needs_array(vm, args, false))
        return V_NONE;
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
    vm->steps -= (int32_t)(n / 32);
    return array;
}

static val_t join(js_vm_t *vm, val_t *args, val_t between)
{
    char number[32];
    if (is_string(vm, args[2])) /* js_replace put the result there. */
        return args[2];
    if (!needs_array(vm, args, false))
        return V_NONE;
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
        char *to = (char *)(all + 1);
        for (uint32_t i = 0; i < n; i++) {
            val_t v = js_item(vm, cell(vm, args[2]), i);
            js_text_t t = {"", 0, false};
            if (is_thing(vm, v))
                return js_replace(vm, &args[2], LIB_join, between), V_NONE;
            if (is_symbol(v))
                return type_error(vm, "Cannot convert a Symbol value to a string", V_NONE);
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
        vm->steps -= (int32_t)(n / 8);
    }
    return from_cell(vm, all);
}

/* $join(array) says whether the array is not in the middle of its join() already, as one that holds
 * itself would be. $join() ends the last one. */
static val_t n_joining(js_vm_t *vm, val_t *args, int count)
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

static val_t n_join(js_vm_t *vm, val_t *args, int count)
{
    if (count && args[0] != V_UNDEFINED) {
        if (!js_to_string(vm, &args[0]))
            return V_NONE;
        return join(vm, args, args[0]);
    }
    return join(vm, args, NAME(','));
}

static val_t n_array_text(js_vm_t *vm, val_t *args, int count)
{
    (void)count;
    return join(vm, args, NAME(','));
}

static val_t n_reverse(js_vm_t *vm, val_t *args, int count)
{
    (void)count;
    if (!needs_array(vm, args, true))
        return V_NONE;
    uint32_t n = length_of(vm, args[2]);
    if (!whole(vm, args[2], n))
        return V_NONE;
    for (uint32_t i = 0; i < n / 2; i++) {
        val_t *p = items(vm, args[2]), v = p[i];
        p[i] = p[n - 1 - i];
        p[n - 1 - i] = v;
    }
    vm->steps -= (int32_t)(n / 32);
    return args[2];
}

enum { MOST_WORK = 1 << 23 }; /* bytes that one search compares */

static val_t search(js_vm_t *vm, val_t *args, int count, bool includes)
{
    uint32_t i;
    if (!needs_array(vm, args, false))
        return V_NONE;
    uint32_t length = length_of(vm, args[2]), n = js_used(vm, cell(vm, args[2])), from, work = 0;
    val_t what = argument(args, count, 0);
    if (!place_argument(vm, args, count, 1, length, 0, &from))
        return V_NONE;
    for (i = from; i < n; i++) {
        val_t v = js_item(vm, cell(vm, args[2]), i);
        bool same = false;
        /* Long strings that differ at the end only could take seconds. */
        if (v && v != what && is_string(vm, v) && is_string(vm, what)) {
            uint32_t size = js_text(vm, v).n;
            work += size == js_text(vm, what).n ? size : 0;
            if (work > MOST_WORK) {
                js_throw(vm, B_RANGE_ERROR, "This search takes too long", V_NONE);
                return V_NONE;
            }
        }
        if (!v)
            same = includes && what == V_UNDEFINED;
        else if (!js_same(vm, &items(vm, args[2])[i], &what, &same))
            return V_NONE;
        if (!same && includes && v && is_number(vm, v) && is_number(vm, what))
            same = isnan(js_double(vm, v)) && isnan(js_double(vm, what));
        if (same)
            break;
    }
    if (i >= n && includes && what == V_UNDEFINED && from < length && n < length)
        return V_TRUE;
    vm->steps -= i > from ? (int32_t)((i - from) / 16 + work / 64) : 0;
    return includes ? BOOL(i < n) : from_int(i < n ? (int32_t)i : -1);
}

static val_t n_index_of(js_vm_t *vm, val_t *args, int count)
{
    return search(vm, args, count, false);
}

static val_t n_includes(js_vm_t *vm, val_t *args, int count)
{
    return search(vm, args, count, true);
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

static val_t n_array_keys(js_vm_t *vm, val_t *args, int count)
{
    (void)count;
    return needs_array(vm, args, false) ? cursor(vm, args[2], OF_KEYS) : V_NONE;
}

static val_t n_array_values(js_vm_t *vm, val_t *args, int count)
{
    (void)count;
    return needs_array(vm, args, false) ? cursor(vm, args[2], OF_VALUES) : V_NONE;
}

static val_t n_array_entries(js_vm_t *vm, val_t *args, int count)
{
    (void)count;
    return needs_array(vm, args, false) ? cursor(vm, args[2], OF_ENTRIES) : V_NONE;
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

static val_t n_next(js_vm_t *vm, val_t *args, int count)
{
    (void)count;
    if (!is_kind(vm, args[2], C_CURSOR))
        return type_error(vm, "next was called on %s", args[2]);
    val_t o = new_object(vm, B_OBJECT_PROTO);
    if (!o || !js_expect(vm, o, 2))
        return V_NONE;
    val_t v = js_cursor_next(vm, cell(vm, args[2]));
    if (vm->step)
        return V_NONE;
    js_define(vm, o, NAME(A_value), v ? v : V_UNDEFINED, 0);
    js_define(vm, o, NAME(A_done), BOOL(!v), 0);
    return o;
}

/* --- Strings --- */

static bool needs_string(js_vm_t *vm, val_t *args)
{
    if (is_nullish(args[2])) {
        type_error(vm, "This method was called on %s", args[2]);
        return false;
    }
    return js_to_string(vm, &args[2]);
}

static val_t symbol_text(js_vm_t *vm, val_t symbol)
{
    js_text_t t = js_text(vm, symbol);
    val_t text[] = {js_string(vm, "Symbol(", 7), js_string(vm, t.p, t.n), NAME(')')};
    return text[0] ? joined(vm, text, 3) : V_NONE;
}

static val_t n_string(js_vm_t *vm, val_t *args, int count)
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

static val_t n_from_char_code(js_vm_t *vm, val_t *args, int count)
{
    double x;
    for (int i = 0; i < count; i++)
        if (!is_int(args[-i]) && (!js_to_number(vm, &args[-i], &x) ||
                                  !(args[-i] = from_int(js_bits(x) & 0xffff))))
            return V_NONE;
    uint32_t *all = js_bytes(vm, C_STRING, 3 * (uint32_t)count), n = 0;
    if (!all)
        return V_NONE;
    char *to = (char *)(all + 1);
    for (int i = 0; i < count; i++) {
        uint32_t code = (uint32_t)to_int(args[-i]) & 0xffff;
        uint32_t low = i + 1 < count ? (uint32_t)to_int(args[-i - 1]) & 0xffff : 0;
        if (code >= 0xd800 && code < 0xdc00 && low >= 0xdc00 && low < 0xe000) {
            code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
            i++;
        }
        n += js_utf8(code, to + n);
    }
    vm->free = (char *)all; /* The final string is at most as long and comes to the same place. */
    memmove(to + 4, to, n);
    return js_string(vm, to + 4, n);
}

static val_t n_char_at(js_vm_t *vm, val_t *args, int count)
{
    double x = 0;
    if (!needs_string(vm, args) || (count && !js_to_number(vm, &args[0], &x)))
        return V_NONE;
    x = isnan(x) ? 0 : trunc(x);
    if (x < 0 || x >= js_length(vm, args[2]))
        return NAME(NAME_EMPTY);
    return js_slice(vm, args[2], (uint32_t)x, (uint32_t)x + 1);
}

static val_t n_char_code_at(js_vm_t *vm, val_t *args, int count)
{
    double x = 0;
    if (!needs_string(vm, args) || (count && !js_to_number(vm, &args[0], &x)))
        return V_NONE;
    x = isnan(x) ? 0 : trunc(x);
    int unit = x < 0 || x >= 1 << 30 ? -1 : js_unit(vm, args[2], (uint32_t)x);
    return unit < 0 ? js_number(vm, (double)NAN) : from_int(unit);
}

/* The same for something long, where trying each place by itself could take seconds: the sums of all
 * pieces of that length, each from the one before. */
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
    while ((size_t)(end - p) >= what.n && (p = memchr(p, *what.p, (size_t)(end - p) - what.n + 1))) {
        if (!memcmp(p, what.p, what.n))
            return p;
        p++;
    }
    return NULL;
}

static val_t n_string_index_of(js_vm_t *vm, val_t *args, int count)
{
    uint32_t from;
    if (!needs_string(vm, args))
        return V_NONE;
    if (!count)
        args[0] = NAME(A_undefined), count = 1;
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    uint32_t n = js_length(vm, args[2]);
    if (count > 1 && is_int(args[-1]) && to_int(args[-1]) < 0)
        args[-1] = from_int(0);
    if (!place_argument(vm, args, count, 1, n, 0, &from))
        return V_NONE;
    js_text_t t = js_text(vm, args[2]), what = js_text(vm, args[0]);
    vm->steps -= (int32_t)(t.n / 64);
    const char *at = find_text(vm, t.p + js_byte_of(vm, args[2], from), t.p + t.n, what);
    return from_int(at ? (int32_t)js_units(vm, args[2], (uint32_t)(at - t.p)) : -1);
}

static val_t n_string_slice(js_vm_t *vm, val_t *args, int count)
{
    uint32_t from, to;
    if (!needs_string(vm, args))
        return V_NONE;
    uint32_t n = js_length(vm, args[2]);
    if (!place_argument(vm, args, count, 0, n, 0, &from) ||
        !place_argument(vm, args, count, 1, n, n, &to))
        return V_NONE;
    return js_slice(vm, args[2], from, to);
}

static val_t n_substring(js_vm_t *vm, val_t *args, int count)
{
    uint32_t at[2];
    if (!needs_string(vm, args))
        return V_NONE;
    uint32_t n = js_length(vm, args[2]);
    for (int i = 0; i < 2; i++) {
        double x = i ? n : 0;
        if (argument(args, count, i) != V_UNDEFINED && !js_to_number(vm, &args[-i], &x))
            return V_NONE;
        at[i] = !(x > 0) ? 0 : x > n ? n : (uint32_t)x;
    }
    return js_slice(vm, args[2], at[0] < at[1] ? at[0] : at[1], at[0] < at[1] ? at[1] : at[0]);
}

static val_t n_split(js_vm_t *vm, val_t *args, int count)
{
    double x = 4294967295.0;
    if (!needs_string(vm, args) ||
        (argument(args, count, 1) != V_UNDEFINED && !js_to_number(vm, &args[-1], &x)))
        return V_NONE;
    uint32_t limit = (uint32_t)js_bits(x);
    val_t array = js_array(vm, 1);
    if (!array || !limit)
        return array;
    if (argument(args, count, 0) == V_UNDEFINED)
        return js_append(vm, array, args[2]) ? array : V_NONE;
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    js_text_t t = js_text(vm, args[2]), by = js_text(vm, args[0]);
    vm->steps -= (int32_t)(t.n / 16);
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

static val_t n_string_text(js_vm_t *vm, val_t *args, int count)
{
    val_t v = inside(vm, args[2]);
    (void)count;
    return is_string(vm, v) ? v : type_error(vm, "%s is not a string", v);
}

static val_t n_string_values(js_vm_t *vm, val_t *args, int count)
{
    (void)count;
    return needs_string(vm, args) ? cursor(vm, args[2], OF_VALUES) : V_NONE;
}

/* --- Numbers, truths and symbols --- */

static val_t n_number(js_vm_t *vm, val_t *args, int count)
{
    double x = 0;
    if (count && !js_to_number(vm, &args[0], &x))
        return V_NONE;
    val_t v = js_number(vm, x);
    return !v || vm->root[ROOT_TARGET] == V_UNDEFINED ? v : wrapped(vm, B_NUMBER_PROTO, v);
}

/* With another base than 10. As many digits behind the point as tell the number from its neighbours,
 * as V8 does it. */
static val_t in_base(js_vm_t *vm, double x, unsigned base)
{
    enum { WHOLE = 1100, ALL = 2 * WHOLE };
    static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    uint32_t *cell_at = js_bytes(vm, C_STRING, ALL), from = WHOLE, to = WHOLE;
    if (!cell_at)
        return V_NONE;
    char *p = (char *)(cell_at + 1);
    bool minus = x < 0;
    x = fabs(x);
    double whole_part = floor(x), part = x - whole_part, next;
    uint64_t bits;
    memcpy(&bits, &x, sizeof bits);
    bits++;
    memcpy(&next, &bits, sizeof bits);
    double delta = 0.5 * (next - x);
    delta = delta > DBL_TRUE_MIN ? delta : DBL_TRUE_MIN;
    if (part >= delta) {
        p[to++] = '.';
        do {
            part *= base;
            delta *= base;
            unsigned digit = (unsigned)part;
            p[to++] = digits[digit];
            part -= digit;
            if ((part > 0.5 || (part == 0.5 && digit & 1)) && part + delta > 1) {
                for (;;) { /* The digits before may all have to go up. */
                    if (--to == WHOLE) {
                        whole_part++;
                        break;
                    }
                    digit = (unsigned)(p[to] > '9' ? p[to] - 'a' + 10 : p[to] - '0') + 1;
                    if (digit < base) {
                        p[to++] = digits[digit];
                        break;
                    }
                }
                break;
            }
        } while (part >= delta && to < ALL);
    }
    while (whole_part >= 9007199254740992.0) {
        whole_part /= base;
        p[--from] = '0';
    }
    do {
        double digit = fmod(whole_part, base);
        p[--from] = digits[(unsigned)digit];
        whole_part = (whole_part - digit) / base;
    } while (whole_part > 0);
    if (minus)
        p[--from] = '-';
    vm->free = (char *)cell_at; /* The string is shorter and comes to the same place. */
    uint32_t n = to - from;
    return js_string(vm, p + from, n);
}

static val_t n_number_text(js_vm_t *vm, val_t *args, int count)
{
    char text[32];
    val_t v = inside(vm, args[2]);
    double base = 10;
    if (!is_number(vm, v))
        return type_error(vm, "%s is not a number", v);
    if (argument(args, count, 0) != V_UNDEFINED && !js_to_number(vm, &args[0], &base))
        return V_NONE;
    if (!(base >= 2 && base < 37)) {
        js_throw(vm, B_RANGE_ERROR, "toString() radix must be between 2 and 36", V_NONE);
        return V_NONE;
    }
    double x = js_double(vm, v);
    if ((unsigned)base == 10 || !isfinite(x))
        return js_string(vm, text, js_print_number(x, text));
    return in_base(vm, x, (unsigned)base);
}

static val_t n_number_value(js_vm_t *vm, val_t *args, int count)
{
    val_t v = inside(vm, args[2]);
    (void)count;
    return is_number(vm, v) ? v : type_error(vm, "%s is not a number", v);
}

static val_t n_is_integer(js_vm_t *vm, val_t *args, int count)
{
    val_t v = argument(args, count, 0);
    double x = is_number(vm, v) ? js_double(vm, v) : (double)NAN;
    return BOOL(isfinite(x) && x == floor(x));
}

static val_t n_number_is_nan(js_vm_t *vm, val_t *args, int count)
{
    val_t v = argument(args, count, 0);
    return BOOL(is_number(vm, v) && isnan(js_double(vm, v)));
}

static val_t n_number_is_finite(js_vm_t *vm, val_t *args, int count)
{
    val_t v = argument(args, count, 0);
    return BOOL(is_number(vm, v) && isfinite(js_double(vm, v)));
}

static val_t n_boolean(js_vm_t *vm, val_t *args, int count)
{
    val_t v = BOOL(js_truth(vm, argument(args, count, 0)));
    return vm->root[ROOT_TARGET] == V_UNDEFINED ? v : wrapped(vm, B_BOOLEAN_PROTO, v);
}

static val_t n_boolean_value(js_vm_t *vm, val_t *args, int count)
{
    val_t v = inside(vm, args[2]);
    (void)count;
    return v == V_TRUE || v == V_FALSE ? v : type_error(vm, "%s is not a boolean", v);
}

static val_t n_boolean_text(js_vm_t *vm, val_t *args, int count)
{
    val_t v = n_boolean_value(vm, args, count);
    return v ? NAME(v == V_TRUE ? A_true : A_false) : v;
}

static val_t n_symbol(js_vm_t *vm, val_t *args, int count)
{
    if (argument(args, count, 0) == V_UNDEFINED)
        return js_symbol(vm, NAME(NAME_EMPTY));
    return js_to_string(vm, &args[0]) ? js_symbol(vm, args[0]) : V_NONE;
}

static val_t n_symbol_text(js_vm_t *vm, val_t *args, int count)
{
    val_t v = inside(vm, args[2]);
    (void)count;
    return is_symbol(v) ? symbol_text(vm, v) : type_error(vm, "%s is not a symbol", v);
}

static val_t n_description(js_vm_t *vm, val_t *args, int count)
{
    val_t v = inside(vm, args[2]);
    (void)count;
    if (!is_symbol(v))
        return type_error(vm, "%s is not a symbol", v);
    js_text_t t = js_text(vm, v);
    return js_string(vm, t.p, t.n);
}

/* --- Errors --- */

static val_t n_error(js_vm_t *vm, val_t *args, int count)
{
    unsigned id = (unsigned)to_int(cell(vm, args[1])[BUILTIN_ID]);
    val_t proto, error, how = argument(args, count, 1);
    js_found_t found;
    if (argument(args, count, 0) != V_UNDEFINED && !js_to_string(vm, &args[0]))
        return V_NONE;
    if (!(proto = js_builtin(vm, id + 1)) || !(error = js_object(vm, C_ERROR, O_WORDS, proto)) ||
        !js_expect(vm, error, 2))
        return V_NONE;
    if (argument(args, count, 0) != V_UNDEFINED)
        js_define(vm, error, NAME(A_message), args[0], KEY_HIDDEN);
    if (is_object(vm, how) && js_lookup(vm, how, NAME(A_cause), &found))
        js_define(vm, error, NAME(A_cause), found.value, KEY_HIDDEN);
    return vm->step ? V_NONE : error;
}

static val_t n_error_text(js_vm_t *vm, val_t *args, int count)
{
    js_found_t found[2] = {{NAME(A_Error), 0}, {NAME(NAME_EMPTY), 0}};
    (void)count;
    if (!is_thing(vm, args[2]))
        return type_error(vm, "%s is not an object", args[2]);
    for (int i = 0; i < 2; i++) {
        js_lookup(vm, args[2], NAME(i ? A_message : A_name), &found[i]);
        if (vm->step)
            return V_NONE;
        if (!is_string(vm, found[i].value))
            found[i].value = is_thing(vm, found[i].value) ? js_type(vm, found[i].value)
                                                          : found[i].value;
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
    return whole_part || x >= 0 ? whole_part : -0.0;
}

static double sign_of(double x)
{
    return x > 0 ? 1 : x < 0 ? -1 : x;
}

static double absolute(double x)
{
    return fabs(x);
}

static val_t math(js_vm_t *vm, val_t *args, int count, double (*f)(double))
{
    double x = NAN;
    return !count || js_to_number(vm, &args[0], &x) ? js_number(vm, f(x)) : V_NONE;
}

#define MATH(name, f)                                                                              \
    static val_t n_##name(js_vm_t *vm, val_t *args, int count)                                     \
    {                                                                                              \
        return math(vm, args, count, f);                                                           \
    }
MATH(abs, absolute)
MATH(ceil, ceil)
MATH(floor, floor)
MATH(round, rounded)
MATH(trunc, trunc)
MATH(sign, sign_of)
MATH(sqrt, sqrt)
#undef MATH

static val_t n_pow(js_vm_t *vm, val_t *args, int count)
{
    double x = NAN, y = NAN;
    if ((count && !js_to_number(vm, &args[0], &x)) ||
        (count > 1 && !js_to_number(vm, &args[-1], &y)))
        return V_NONE;
    return js_number(vm, isnan(y) || (fabs(x) == 1 && isinf(y)) ? (double)NAN : pow(x, y));
}

static val_t most_of(js_vm_t *vm, val_t *args, int count, double sign)
{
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

static val_t n_max(js_vm_t *vm, val_t *args, int count)
{
    return most_of(vm, args, count, 1);
}

static val_t n_min(js_vm_t *vm, val_t *args, int count)
{
    return most_of(vm, args, count, -1);
}

static val_t n_random(js_vm_t *vm, val_t *args, int count)
{
    uint32_t part[2];
    (void)args, (void)count;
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
static val_t never(js_vm_t *vm, val_t *args, int count)
{
    (void)args, (void)count;
    return type_error(vm, "This function cannot be used here", V_NONE);
}
#define n_call   never
#define n_apply  never
#define n_invoke never

/* clang-format off */
const js_native_info_t js_natives[] = {
#define F(id, name, length, flags) {n_##id, name, length, flags},
#include "js_natives.h"
#undef F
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
static const struct { uint16_t at, size, name; } functions[] = {
#define L(id, name, length, text) {offsetof(__typeof__(library), id), sizeof text - 1, name},
#include "js_library.h"
#undef L
};

enum {
    D_INFINITY, D_NEGATIVE, D_NAN, D_E, D_LN10, D_LN2, D_LOG10E, D_LOG2E, D_PI, D_SQRT1_2, D_SQRT2,
    D_EPSILON, D_MAX_SAFE, D_MIN_SAFE, D_MAX, D_MIN
};
static const double doubles[] = {
    INFINITY, -INFINITY, NAN, 2.718281828459045, 2.302585092994046, 0.6931471805599453,
    0.4342944819032518, 1.4426950408889634, 3.141592653589793, 0.7071067811865476,
    1.4142135623730951, 2.220446049250313e-16, 9007199254740991, -9007199254740991, DBL_MAX,
    DBL_TRUE_MIN
};
/* clang-format on */

/* By rising names, as js_object.c looks for one by halves. tests/test_js_run.c checks it. */
/* tables */
static const js_fixed_t global_table[] = {
    {A_Array, FIXED_BUILTIN, KEY_HIDDEN, B_ARRAY},
    {A_Boolean, FIXED_BUILTIN, KEY_HIDDEN, B_BOOLEAN},
    {A_Error, FIXED_BUILTIN, KEY_HIDDEN, B_ERROR},
    {A_Function, FIXED_BUILTIN, KEY_HIDDEN, B_FUNCTION},
    {A_Infinity, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_INFINITY},
    {A_Math, FIXED_BUILTIN, KEY_HIDDEN, B_MATH},
    {A_NaN, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_NAN},
    {A_Number, FIXED_BUILTIN, KEY_HIDDEN, B_NUMBER},
    {A_Object, FIXED_BUILTIN, KEY_HIDDEN, B_OBJECT},
    {A_RangeError, FIXED_BUILTIN, KEY_HIDDEN, B_RANGE_ERROR},
    {A_ReferenceError, FIXED_BUILTIN, KEY_HIDDEN, B_REFERENCE_ERROR},
    {A_String, FIXED_BUILTIN, KEY_HIDDEN, B_STRING},
    {A_Symbol, FIXED_BUILTIN, KEY_HIDDEN, B_SYMBOL},
    {A_SyntaxError, FIXED_BUILTIN, KEY_HIDDEN, B_SYNTAX_ERROR},
    {A_TypeError, FIXED_BUILTIN, KEY_HIDDEN, B_TYPE_ERROR},
    {A_globalThis, FIXED_BUILTIN, KEY_HIDDEN, B_GLOBAL},
    {A_isFinite, FIXED_NATIVE, KEY_HIDDEN, FN_is_finite},
    {A_isNaN, FIXED_NATIVE, KEY_HIDDEN, FN_is_nan},
    {A_parseFloat, FIXED_NATIVE, KEY_HIDDEN, FN_parse_float},
    {A_parseInt, FIXED_NATIVE, KEY_HIDDEN, FN_parse_int},
    {A_print, FIXED_NATIVE, KEY_HIDDEN, FN_print},
};
static const js_fixed_t internal_table[] = {
    {A_d_TypeError, FIXED_BUILTIN, KEY_HIDDEN, B_TYPE_ERROR},
    {A_d_apply, FIXED_NATIVE, KEY_HIDDEN, FN_apply},
    {A_d_call, FIXED_NATIVE, KEY_HIDDEN, FN_invoke},
    {A_d_define, FIXED_NATIVE, KEY_HIDDEN, FN_set_own},
    {A_d_defineProperty, FIXED_NATIVE, KEY_HIDDEN, FN_define},
    {A_d_hasInstance, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_has_instance},
    {A_d_join, FIXED_NATIVE, KEY_HIDDEN, FN_joining},
    {A_d_keys, FIXED_NATIVE, KEY_HIDDEN, FN_all_keys},
    {A_d_make, FIXED_NATIVE, KEY_HIDDEN, FN_create},
    {A_d_object, FIXED_NATIVE, KEY_HIDDEN, FN_is_object},
    {A_d_toPrimitive, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_to_primitive},
};
static const js_fixed_t math_table[] = {
    {'E', FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_E},
    {A_LN10, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_LN10},
    {A_LN2, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_LN2},
    {A_LOG10E, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_LOG10E},
    {A_LOG2E, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_LOG2E},
    {A_PI, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_PI},
    {A_SQRT1_2, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_SQRT1_2},
    {A_SQRT2, FIXED_DOUBLE, KEY_HIDDEN | KEY_CONST | KEY_FIXED, D_SQRT2},
    {A_abs, FIXED_NATIVE, KEY_HIDDEN, FN_abs},
    {A_ceil, FIXED_NATIVE, KEY_HIDDEN, FN_ceil},
    {A_floor, FIXED_NATIVE, KEY_HIDDEN, FN_floor},
    {A_max, FIXED_NATIVE, KEY_HIDDEN, FN_max},
    {A_min, FIXED_NATIVE, KEY_HIDDEN, FN_min},
    {A_pow, FIXED_NATIVE, KEY_HIDDEN, FN_pow},
    {A_random, FIXED_NATIVE, KEY_HIDDEN, FN_random},
    {A_round, FIXED_NATIVE, KEY_HIDDEN, FN_round},
    {A_sign, FIXED_NATIVE, KEY_HIDDEN, FN_sign},
    {A_sqrt, FIXED_NATIVE, KEY_HIDDEN, FN_sqrt},
    {A_trunc, FIXED_NATIVE, KEY_HIDDEN, FN_trunc},
};
static const js_fixed_t iterator_proto_table[] = {
    {A_symbol_iterator, FIXED_NATIVE, KEY_HIDDEN, FN_itself},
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
    {A_getOwnPropertyDescriptor, FIXED_NATIVE, KEY_HIDDEN, FN_describe},
    {A_getOwnPropertyNames, FIXED_NATIVE, KEY_HIDDEN, FN_names},
    {A_getPrototypeOf, FIXED_NATIVE, KEY_HIDDEN, FN_get_proto},
    {A_hasOwn, FIXED_NATIVE, KEY_HIDDEN, FN_has_own},
    {A_isFrozen, FIXED_NATIVE, KEY_HIDDEN, FN_is_frozen},
    {A_keys, FIXED_NATIVE, KEY_HIDDEN, FN_keys},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Object},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_OBJECT_PROTO},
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
    {A_isArray, FIXED_NATIVE, KEY_HIDDEN, FN_is_array},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Array},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_ARRAY_PROTO},
};
static const js_fixed_t array_proto_table[] = {
    {A_concat, FIXED_NATIVE, KEY_HIDDEN, FN_concat},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_ARRAY},
    {A_entries, FIXED_NATIVE, KEY_HIDDEN, FN_array_entries},
    {A_filter, FIXED_LIBRARY, KEY_HIDDEN, LIB_filter},
    {A_forEach, FIXED_LIBRARY, KEY_HIDDEN, LIB_for_each},
    {A_includes, FIXED_NATIVE, KEY_HIDDEN, FN_includes},
    {A_indexOf, FIXED_NATIVE, KEY_HIDDEN, FN_index_of},
    {A_join, FIXED_NATIVE, KEY_HIDDEN, FN_join},
    {A_keys, FIXED_NATIVE, KEY_HIDDEN, FN_array_keys},
    {A_map, FIXED_LIBRARY, KEY_HIDDEN, LIB_map},
    {A_pop, FIXED_NATIVE, KEY_HIDDEN, FN_pop},
    {A_push, FIXED_NATIVE, KEY_HIDDEN, FN_push},
    {A_reduce, FIXED_LIBRARY, KEY_HIDDEN, LIB_reduce},
    {A_reverse, FIXED_NATIVE, KEY_HIDDEN, FN_reverse},
    {A_shift, FIXED_NATIVE, KEY_HIDDEN, FN_shift},
    {A_slice, FIXED_NATIVE, KEY_HIDDEN, FN_slice},
    {A_splice, FIXED_NATIVE, KEY_HIDDEN, FN_splice},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_array_text},
    {A_unshift, FIXED_NATIVE, KEY_HIDDEN, FN_unshift},
    {A_values, FIXED_NATIVE, KEY_HIDDEN, FN_array_values},
    {A_symbol_iterator, FIXED_NATIVE, KEY_HIDDEN, FN_array_values},
};
static const js_fixed_t string_table[] = {
    {A_fromCharCode, FIXED_NATIVE, KEY_HIDDEN, FN_from_char_code},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_String},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_STRING_PROTO},
};
static const js_fixed_t string_proto_table[] = {
    {A_charAt, FIXED_NATIVE, KEY_HIDDEN, FN_char_at},
    {A_charCodeAt, FIXED_NATIVE, KEY_HIDDEN, FN_char_code_at},
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_STRING},
    {A_indexOf, FIXED_NATIVE, KEY_HIDDEN, FN_string_index_of},
    {A_slice, FIXED_NATIVE, KEY_HIDDEN, FN_string_slice},
    {A_split, FIXED_NATIVE, KEY_HIDDEN, FN_split},
    {A_substring, FIXED_NATIVE, KEY_HIDDEN, FN_substring},
    {A_toString, FIXED_NATIVE, KEY_HIDDEN, FN_string_text},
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
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 1},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Number},
    {A_parseFloat, FIXED_NATIVE, KEY_HIDDEN, FN_parse_float},
    {A_parseInt, FIXED_NATIVE, KEY_HIDDEN, FN_parse_int},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_NUMBER_PROTO},
};
static const js_fixed_t number_proto_table[] = {
    {A_constructor, FIXED_BUILTIN, KEY_HIDDEN, B_NUMBER},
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
    {A_hasInstance, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_has_instance},
    {A_iterator, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_iterator},
    {A_length, FIXED_INT, KEY_HIDDEN | KEY_CONST, 0},
    {A_name, FIXED_NAME, KEY_HIDDEN, A_Symbol},
    {A_prototype, FIXED_BUILTIN, KEY_HIDDEN | KEY_CONST | KEY_FIXED, B_SYMBOL_PROTO},
    {A_toPrimitive, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_to_primitive},
    {A_toStringTag, FIXED_SYMBOL, KEY_HIDDEN | KEY_CONST | KEY_FIXED, A_symbol_tag},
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
    int8_t proto, call; /* -1: none */
} builtins[JS_BUILTINS] = {
#define T(table) table##_table, sizeof table##_table / sizeof *table##_table
#define PAIR(id, name, proto, call) [id] = {T(name), proto, call}, [id + 1] = {T(name##_proto), B_OBJECT_PROTO, -1}
    [B_GLOBAL] = {T(global), B_OBJECT_PROTO, -1},
    [B_INTERNAL] = {T(internal), -1, -1},
    [B_MATH] = {T(math), B_OBJECT_PROTO, -1},
    [B_ITERATOR_PROTO] = {T(iterator_proto), B_OBJECT_PROTO, -1},
    [B_CURSOR_PROTO] = {T(cursor_proto), B_ITERATOR_PROTO, -1},
    [B_GENERATOR_PROTO] = {nothing_table, 0, B_ITERATOR_PROTO, -1},
    [B_OBJECT] = {T(object), B_FUNCTION_PROTO, FN_object},
    [B_OBJECT_PROTO] = {T(object_proto), -1, -1},
    PAIR(B_FUNCTION, function, B_FUNCTION_PROTO, FN_function),
    PAIR(B_ARRAY, array, B_FUNCTION_PROTO, FN_array),
    PAIR(B_STRING, string, B_FUNCTION_PROTO, FN_string),
    PAIR(B_NUMBER, number, B_FUNCTION_PROTO, FN_number),
    PAIR(B_BOOLEAN, boolean, B_FUNCTION_PROTO, FN_boolean),
    PAIR(B_SYMBOL, symbol, B_FUNCTION_PROTO, FN_symbol),
    PAIR(B_ERROR, error, B_FUNCTION_PROTO, FN_error),
#define KIND(id, name) [id] = {T(name), B_ERROR, FN_error}, [id + 1] = {T(name##_proto), B_ERROR_PROTO, -1}
    KIND(B_TYPE_ERROR, type_error),
    KIND(B_RANGE_ERROR, range_error),
    KIND(B_REFERENCE_ERROR, reference_error),
    KIND(B_SYNTAX_ERROR, syntax_error),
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
    default:
        return NAME(f->value) | V_SYMBOL;
    }
}

/* --- The library in JavaScript --- */

js_source_t js_library(void)
{
    return (js_source_t){(const char *)&library, offsetof(__typeof__(library), end), false};
}

uint32_t js_library_name(uint32_t id)
{
    return functions[id].name;
}

static val_t library_info(js_vm_t *vm, uint32_t id, uint32_t name, unsigned more)
{
    uint32_t at = functions[id].at;
    return js_info(vm, at, at + functions[id].size, F_METHOD, name, more | INFO_STRICT);
}

val_t js_library_info(js_vm_t *vm, uint32_t id)
{
    val_t *at = &cell(vm, vm->root[ROOT_LIBRARY])[1 + id];
    if (!*at)
        *at = library_info(vm, id, functions[id].name, 0);
    return *at;
}

val_t js_default_constructor(js_vm_t *vm, bool derived, uint32_t name, unsigned more)
{
    return library_info(vm, derived ? LIB_derived : LIB_base, name, more);
}
