/* Objects and arrays: their properties, and what they inherit. */
#include "js_small.h"
#include "js_vm.h"

/* A table has a key and a value for each property, in the order in which they came. A property that
 * is gone leaves an empty place until the table grows. Many properties get an index: for each
 * place in it the number of a property and 1, or 0. */
enum { MANY = 16, MOST = 0xfffe };

static uint32_t index_place(val_t key, uint32_t size)
{
    return ((key >> 8) * 0x9e3779b1u) >> 16 & (size - 1);
}

static uint32_t index_size(uint32_t room)
{
    uint32_t size = 2 * MANY;
    while (size < room * 2)
        size *= 2;
    return size;
}

val_t *js_find_own(const js_vm_t *vm, const uint32_t *object, val_t key)
{
    uint32_t n = props_of(object);
    if (!n)
        return NULL;
    uint32_t *props = cell(vm, object[O_PROPS]), *p = props + 1, words = *props >> 8;
    if (words & 1) {
        const uint16_t *index = (const uint16_t *)(const void *)(cell(vm, props[words]) + 1);
        uint32_t size = index_size(words / 2);
        for (uint32_t i = index_place(key, size); index[i]; i = (i + 1) & (size - 1)) {
            val_t *at = p + 2 * (index[i] - 1);
            if (is_key(*at, key))
                return at;
        }
        return NULL;
    }
    for (const val_t *end = p + 2 * n; p < end; p += 2)
        if (is_key(*p, key))
            return p;
    return NULL;
}

static void index_all(uint16_t *index, uint32_t size, const val_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        if (!p[2 * i])
            continue;
        uint32_t at = index_place(p[2 * i], size);
        while (index[at])
            at = (at + 1) & (size - 1);
        index[at] = (uint16_t)(i + 1);
    }
}

/* Room for more properties. What is gone is left out. */
static bool make_room(js_vm_t *vm, uint32_t *object, uint32_t room)
{
    uint32_t n = props_of(object), words = 2 * room + (room >= MANY), used = 0;
    uint32_t size = room >= MANY ? index_size(room) : 0;
    if (room > MOST)
        return js_dead(vm, "out of memory");
    if (!js_room(vm, 4 + 4 * words + (size ? 4 + 2 * size : 0)))
        return false;
    uint32_t *props = js_cell(vm, C_PROPS, words), *from = n ? cell(vm, object[O_PROPS]) + 1 : NULL;
    for (uint32_t i = 0; i < n; i++)
        if (from[2 * i]) {
            props[1 + 2 * used] = from[2 * i];
            props[2 + 2 * used++] = from[2 * i + 1];
        }
    if (size) {
        uint32_t *index = js_bytes(vm, C_INDEX, 2 * size);
        memset(index + 1, 0, 2 * size);
        props[words] = from_cell(vm, index);
        index_all((uint16_t *)(void *)(index + 1), size, props + 1, used);
    }
    object[O_PROPS] = from_cell(vm, props);
    *object = (*object & 0xffff) | used << 16;
    return true;
}

/* A new property behind the others. */
static bool add(js_vm_t *vm, uint32_t *object, val_t key, val_t value, unsigned flags)
{
    uint32_t n = props_of(object), room = n ? *cell(vm, object[O_PROPS]) >> 9 : 0;
    if (!n && object[O_PROPS]) {
        val_t text = object[O_PROPS];
        if (!is_kind(vm, text, C_PROPS)) { /* A text gets a property, and becomes one itself. */
            if (!make_room(vm, object, 2))
                return false;
            uint32_t *first = cell(vm, object[O_PROPS]) + 1;
            first[0] = JS_TEXT_KEY | KEY_HIDDEN;
            first[1] = text;
            *object += 1 << 16;
            n = 1;
        } /* Otherwise an empty object that waits for its properties. */
        room = *cell(vm, object[O_PROPS]) >> 9;
    }
    if (n == room) {
        /* An element has few attributes, and there are many elements. */
        uint32_t more = room >= 4 ? room / 2 : kind_of(object) == C_NODE ? 1 : 2;
        if (!make_room(vm, object, room + more))
            return false;
        n = props_of(object);
    }
    uint32_t *props = cell(vm, object[O_PROPS]), words = *props >> 8;
    props[1 + 2 * n] = key | flags;
    props[2 + 2 * n] = value;
    if (words & 1) {
        uint16_t *index = (uint16_t *)(void *)(cell(vm, props[words]) + 1);
        uint32_t size = index_size(words / 2), at = index_place(key, size);
        while (index[at])
            at = (at + 1) & (size - 1);
        index[at] = (uint16_t)(n + 1);
    }
    *object += 1 << 16;
    return true;
}

val_t js_object(js_vm_t *vm, unsigned kind, unsigned words, val_t proto)
{
    if (!js_room(vm, 4 * words))
        return V_NONE;
    uint32_t *p = (uint32_t *)(void *)vm->free;
    vm->free += 4 * words;
    memset(p, 0, 4 * words);
    *p = HEAD(kind, words - 1);
    p[O_PROTO] = proto;
    return from_cell(vm, p);
}

bool js_expect(js_vm_t *vm, val_t object, uint32_t room)
{
    return !room || make_room(vm, cell(vm, object), room);
}

/* --- Arrays --- */

static bool has_items(unsigned kind)
{
    return kind == C_ARRAY || kind == C_ARGUMENTS;
}

val_t js_array(js_vm_t *vm, uint32_t room)
{
    val_t proto = js_builtin(vm, B_ARRAY_PROTO);
    if (!proto || !js_room(vm, 4 * ARRAY_WORDS + 4 + 4 * room))
        return V_NONE;
    val_t array = js_object(vm, C_ARRAY, ARRAY_WORDS, proto);
    uint32_t *p = cell(vm, array);
    p[ARRAY_LENGTH] = from_int(0);
    if (room)
        p[ARRAY_ITEMS] = from_cell(vm, js_cell(vm, C_VALUES, room));
    return array;
}

static uint32_t room_of(const js_vm_t *vm, const uint32_t *array)
{
    return array[ARRAY_ITEMS] ? *cell(vm, array[ARRAY_ITEMS]) >> 8 : 0;
}

static bool grow(js_vm_t *vm, uint32_t *array, uint32_t room)
{
    uint32_t *items = array[ARRAY_ITEMS] ? cell(vm, array[ARRAY_ITEMS]) : NULL;
    uint32_t old = items ? *items >> 8 : 0;
    if (room >= 1 << 22)
        return js_dead(vm, "out of memory");
    if (items && (char *)(items + 1 + old) == vm->free) { /* The last cell just gets longer. */
        if (!js_room(vm, 4 * (room - old)))
            return false;
        memset(vm->free, 0, 4 * (room - old));
        vm->free += 4 * (room - old);
        *items = HEAD(C_VALUES, room);
        return true;
    }
    uint32_t *new = js_cell(vm, C_VALUES, room);
    if (!new)
        return false;
    if (old)
        memcpy(new + 1, items + 1, 4 * old);
    array[ARRAY_ITEMS] = from_cell(vm, new);
    return true;
}

bool js_array_set(js_vm_t *vm, val_t of, uint32_t at, val_t value)
{
    uint32_t *array = cell(vm, of), room = room_of(vm, array);
    if (at >= room && !grow(vm, array, at < room + room / 2 + 4 ? room + room / 2 + 4 : at + 1))
        return false;
    cell(vm, array[ARRAY_ITEMS])[1 + at] = value;
    if ((uint32_t)to_int(array[ARRAY_LENGTH]) <= at)
        array[ARRAY_LENGTH] = from_int((int32_t)at + 1);
    return true;
}

bool js_append(js_vm_t *vm, val_t array, val_t value)
{
    return js_array_set(vm, array, (uint32_t)to_int(cell(vm, array)[ARRAY_LENGTH]), value);
}

/* How many of its places an array can have values in. The length may be far more. */
uint32_t js_used(const js_vm_t *vm, const uint32_t *array)
{
    uint32_t n = (uint32_t)to_int(array[ARRAY_LENGTH]), room = room_of(vm, array);
    return n < room ? n : room;
}

val_t *js_item_place(const js_vm_t *vm, const uint32_t *array, uint32_t at)
{
    return at < room_of(vm, array) ? &cell(vm, array[ARRAY_ITEMS])[1 + at] : NULL;
}

val_t js_item(const js_vm_t *vm, const uint32_t *array, uint32_t at)
{
    return at < (uint32_t)to_int(array[ARRAY_LENGTH]) && at < room_of(vm, array)
               ? cell(vm, array[ARRAY_ITEMS])[1 + at]
               : V_NONE;
}

bool js_set_length(js_vm_t *vm, val_t of, uint32_t length)
{
    uint32_t *array = cell(vm, of), room = room_of(vm, array);
    for (uint32_t i = length, n = (uint32_t)to_int(array[ARRAY_LENGTH]); i < n && i < room; i++)
        cell(vm, array[ARRAY_ITEMS])[1 + i] = V_NONE;
    array[ARRAY_LENGTH] = from_int((int32_t)length);
    return true;
}

/* --- Keys --- */

val_t js_key(js_vm_t *vm, val_t string)
{
    if (is_symbol(string))
        return string;
    js_text_t t = js_text(vm, string);
    if (t.n && t.n <= 8 && t.p[0] >= '0' && t.p[0] <= '9') { /* A place in an array? */
        uint32_t at = 0, i = 0;
        while (i < t.n && t.p[i] >= '0' && t.p[i] <= '9')
            at = at * 10 + (uint32_t)(t.p[i++] - '0');
        if (i == t.n && (t.p[0] != '0' || t.n == 1) && at < 1 << 24)
            return at << 8 | V_INDEX;
    }
    return is_name(string) ? string : js_intern(vm, t.p, t.n, ~0u, 0);
}

/* The string that a key is, for a script that asks for the keys. */
val_t js_key_string(js_vm_t *vm, val_t key)
{
    char text[12];
    if ((key & 7) == V_NAME)
        return key & ~KEY_FLAGS;
    return js_string(vm, text, js_print_number(key >> 8, text));
}

/* --- What a value has --- */

val_t js_builtin(js_vm_t *vm, unsigned id)
{
    val_t *root = &vm->root[ROOT_BUILTIN + id];
    if (*root)
        return *root;
    int from = js_builtin_proto(id);
    val_t proto = from < 0 ? V_NONE : js_builtin(vm, (unsigned)from);
    if (from >= 0 && !proto)
        return V_NONE;
    val_t v = js_object(vm, C_BUILTIN, BUILTIN_WORDS, proto);
    if (v) {
        cell(vm, v)[BUILTIN_ID] = from_int((int32_t)id);
        *root = v;
    }
    return v;
}

val_t js_proto_of(js_vm_t *vm, val_t v)
{
    if (is_object(vm, v))
        return js_above(vm, cell(vm, v));
    unsigned id = is_symbol(v)                  ? B_SYMBOL_PROTO
                  : is_string(vm, v)            ? B_STRING_PROTO
                  : is_number(vm, v)            ? B_NUMBER_PROTO
                  : is_thing(vm, v)             ? B_FUNCTION_PROTO
                  : v == V_TRUE || v == V_FALSE ? B_BOOLEAN_PROTO
                                                : JS_BUILTINS;
    return id == JS_BUILTINS ? V_NONE : js_builtin(vm, id);
}

const js_fixed_t *js_find_fixed(unsigned builtin, val_t key)
{
    uint32_t low = 0, high, name = name_id(key);
    if (!is_name(key))
        return NULL;
    const js_fixed_t *table = js_fixed(builtin, &high);
    while (low < high) {
        uint32_t middle = (low + high) / 2;
        if (table[middle].name == name)
            return &table[middle];
        if (table[middle].name < name)
            low = middle + 1;
        else
            high = middle;
    }
    return NULL;
}

/* Whether a function has a prototype for what it makes. With new or, as generators do, without. */
bool js_makes(const js_info_t *info)
{
    const uint32_t flags = info->behind >> 24;
    return info->more & INFO_CLASS || flags & F_GENERATOR ||
           !(flags & (F_ARROW | F_METHOD | F_ASYNC));
}

static bool set_found(js_found_t *found, val_t value, unsigned flags)
{
    *found = (js_found_t){value, flags};
    return true;
}

/* The names of classes that say what they are: HTMLInputElement is the class of `input`, as a
 * function that knows the name of the element, and every ...Event is Event. Not attachEvent:
 * old scripts look for it to see what they run in. */
static bool class_of(js_vm_t *vm, val_t key, js_found_t *found)
{
    static const char html[] = "HTML", element[] = "Element", event[] = "Event";
    enum { HTML = sizeof html - 1, ELEMENT = sizeof element - 1, EVENT = sizeof event - 1 };
    if (!is_name(key))
        return false;
    js_text_t t = js_text(vm, key);
    const char *const end = t.p + t.n;
    if (t.n > EVENT && *t.p >= 'A' && *t.p <= 'Z' && !memcmp(end - EVENT, event, EVENT))
        return set_found(found, js_builtin(vm, B_EVENT), KEY_HIDDEN) && !vm->step;
    if (t.n <= HTML + ELEMENT || memcmp(t.p, html, HTML) || memcmp(end - ELEMENT, element, ELEMENT))
        return false;
    t.p += HTML;
    t.n -= HTML + ELEMENT;
    val_t tag = !memcmp(t.p, "An", 2)   ? NAME('a')
                : !memcmp(t.p, "Im", 2) ? NAME(A_img)
                                        : js_lower_name(vm, t.p, t.n);
    /* Of others it only says that nothing is one. */
    unsigned id = tag && name_id(tag) < NAMES_FIXED ? name_id(tag) : A_Element;
    return tag && set_found(found, NATIVE(FN_node) | id << REFLECT_SHIFT, KEY_HIDDEN);
}

/* What only objects of some kinds have, and is in no table. */
static bool own_special(js_vm_t *vm, val_t of, val_t key, js_found_t *found)
{
    uint32_t *p = cell(vm, of);
    const js_fixed_t *f;
    val_t v;
    switch (kind_of(p)) {
    case C_ARRAY:
    case C_ARGUMENTS:
        if ((key & 0xff) == V_INDEX) {
            v = js_item(vm, p, key >> 8);
            return v && set_found(found, v, *p & HEAD_BIT ? KEY_CONST | KEY_FIXED : 0);
        }
        return key == NAME(A_length) &&
               set_found(found, p[ARRAY_LENGTH],
                         KEY_HIDDEN | KEY_FIXED | (*p & HEAD_BIT ? KEY_CONST : 0));
    case C_FUNCTION: {
        const js_info_t *info = (const js_info_t *)(const void *)cell(vm, p[FUNCTION_INFO]);
        if (key == NAME(A_name))
            return set_found(found, NAME(info->name), KEY_HIDDEN | KEY_CONST);
        if (key == NAME(A_length)) {
            /* Only the compiled function knows, and until then nobody asks. */
            v = from_int(0);
            if (info->code)
                v = from_int(((const js_code_t *)(const void *)cell(vm, info->code))->length);
            else if (!js_compile(vm, p[FUNCTION_INFO], p[FUNCTION_SCOPE]))
                return false;
            else
                v = from_int(((const js_code_t *)(const void *)cell(vm, info->code))->length);
            return set_found(found, v, KEY_HIDDEN | KEY_CONST);
        }
        if (key != NAME(A_prototype) || !js_makes(info))
            return false;
        /* Made when somebody asks for it, as most functions are never used with new. */
        v = js_builtin(vm, info->behind >> 24 & F_GENERATOR ? B_GENERATOR_PROTO : B_OBJECT_PROTO);
        if (v)
            v = js_object(vm, C_OBJECT, O_WORDS, v);
        if (!v || (!(info->behind >> 24 & F_GENERATOR) &&
                   !js_define(vm, v, NAME(A_constructor), of, KEY_HIDDEN)))
            return false;
        return add(vm, p, key, v, KEY_HIDDEN | KEY_FIXED) &&
               set_found(found, v, KEY_HIDDEN | KEY_FIXED);
    }
    case C_BUILTIN:
        f = js_find_fixed((unsigned)to_int(p[BUILTIN_ID]), key);
        if (!f)
            return p[BUILTIN_ID] == from_int(B_GLOBAL) && class_of(vm, key, found);
        v = js_fixed_value(vm, f);
        return v && set_found(found, v, f->flags);
    case C_WRAPPER:
        v = p[WRAPPER_VALUE];
        return is_string(vm, v) && js_own(vm, v, key, found);
    case C_VIEW:
        if ((key & 7) != V_NAME || is_symbol(key) || p[VIEW_WHAT] == from_int(B_CLASSES_PROTO) ||
            js_find_fixed((unsigned)to_int(p[VIEW_WHAT]), key))
            return false;
        p[VIEW_KEY] = key & ~KEY_FLAGS;
        return set_found(found, NATIVE(FN_view), KEY_HIDDEN | KEY_PAIR);
    default:
        return false;
    }
}

bool js_own(js_vm_t *vm, val_t of, val_t key, js_found_t *found)
{
    if (is_object(vm, of)) {
        const val_t *at = js_find_own(vm, cell(vm, of), key);
        if (at)
            return at[1] && set_found(found, at[1], *at & KEY_FLAGS);
        return own_special(vm, of, key, found);
    }
    if (is_string(vm, of)) {
        val_t flat = of;
        if (key != NAME(A_length) && (key & 0xff) != V_INDEX)
            return false;
        if (js_text(vm, of).wide && !js_flat(vm, &flat)) /* ASCII needs no counting. */
            return false;
        if (key == NAME(A_length))
            return set_found(found, from_int((int32_t)js_length(vm, flat)),
                             KEY_HIDDEN | KEY_CONST | KEY_FIXED);
        if (!js_flat(vm, &flat) || key >> 8 >= js_length(vm, flat))
            return false;
        val_t v = js_slice(vm, flat, key >> 8, (key >> 8) + 1);
        return v && set_found(found, v, KEY_CONST | KEY_FIXED);
    }
    if ((of & 0xff) == V_NATIVE || (of & 0xff) == V_LIBRARY) {
        val_t v;
        bool library = (of & 0xff) == V_LIBRARY;
        const js_native_info_t *native = &js_natives[library ? 0 : of >> 8 & NATIVE_ID];
        if (key == NAME(A_name))
            return set_found(found, NAME(library ? js_library_name(of >> 8) : native->name),
                             KEY_HIDDEN | KEY_CONST);
        if (key == NAME(A_length))
            return set_found(found, from_int(library ? 1 : native->length), KEY_HIDDEN | KEY_CONST);
        v = !library && native == &js_natives[FN_node] ? of >> REFLECT_SHIFT : 0;
        if (key == NAME(A_prototype) && v)
            return set_found(found, js_node_proto(vm, NAME(v)), KEY_HIDDEN | KEY_CONST);
    }
    return false;
}

bool js_lookup(js_vm_t *vm, val_t of, val_t key, js_found_t *found)
{
    if (!is_object(vm, of)) {
        if (js_own(vm, of, key, found))
            return true;
        of = vm->step ? V_NONE : js_proto_of(vm, of);
    }
    for (uint32_t n = 1; of; of = js_above(vm, cell(vm, of)), n++) {
        vm->charge += !(n & 15); /* A script can make thousands of these in a row. */
        const uint32_t *p = cell(vm, of);
        const val_t *at = js_find_own(vm, p, key);
        if (at && at[1])
            return set_found(found, at[1], *at & KEY_FLAGS);
        if (!at && kind_of(p) != C_OBJECT) {
            if (own_special(vm, of, key, found))
                return true;
            if (vm->step)
                return false;
        }
    }
    return false;
}

bool js_define(js_vm_t *vm, val_t object, val_t key, val_t value, unsigned flags)
{
    uint32_t *p = cell(vm, object);
    val_t *at = js_find_own(vm, p, key);
    if (at) {
        *at = key | flags;
        at[1] = value;
        return true;
    }
    if (has_items(kind_of(p))) {
        if ((key & 0xff) == V_INDEX && !(flags & KEY_PAIR))
            return js_array_set(vm, object, key >> 8, value);
        if (key == NAME(A_length))
            return js_set_length(vm, object, (uint32_t)to_int(value));
    }
    return add(vm, p, key, value, flags);
}

/* False when the property has to stay. */
bool js_delete(js_vm_t *vm, val_t object, val_t key)
{
    uint32_t *p = cell(vm, object);
    val_t *at = js_find_own(vm, p, key);
    js_found_t found;
    if (at) {
        if (*at & KEY_FIXED)
            return false;
        if (kind_of(p) == C_BUILTIN && js_find_fixed((unsigned)to_int(p[BUILTIN_ID]), key)) {
            at[1] = V_NONE; /* Or the one from the start would be back. */
            return true;
        }
        /* The index still leads to this place, and there finds another key. */
        *at = at[1] = V_NONE;
        return true;
    }
    if (!own_special(vm, object, key, &found))
        return !vm->step;
    if (found.flags & KEY_FIXED)
        return false;
    if (has_items(kind_of(p))) {
        cell(vm, p[ARRAY_ITEMS])[1 + (key >> 8)] = V_NONE;
        return true;
    }
    return kind_of(p) != C_BUILTIN || add(vm, p, key, V_NONE, 0);
}

/* --- The keys of an object --- */

static bool add_key(js_vm_t *vm, val_t array, val_t key)
{
    val_t v = js_key_string(vm, key);
    return v && js_append(vm, array, v);
}

/* Whether an object before `end` on the way up has the key too. */
static bool hides(js_vm_t *vm, val_t of, val_t end, val_t key)
{
    js_found_t found;
    for (uint32_t n = 1; of != end; of = js_above(vm, cell(vm, of)), n++) {
        vm->charge += !(n & 15);
        if (js_own(vm, of, key, &found))
            return true;
    }
    return false;
}

/* The keys among `props` that are whole numbers, by size. */
static bool add_numbers(js_vm_t *vm, val_t array, val_t of, val_t o, const val_t *props, uint32_t n,
                        unsigned skip)
{
    uint32_t from = (uint32_t)to_int(cell(vm, array)[ARRAY_LENGTH]), gap = 1;
    for (uint32_t i = 0; i < n; i++) {
        val_t key = props[2 * i] & ~KEY_FLAGS;
        if ((key & 0xff) == V_INDEX && props[2 * i + 1] && !(props[2 * i] & skip) &&
            !hides(vm, of, o, key) && !js_append(vm, array, from_int((int32_t)(key >> 8))))
            return false;
    }
    n = (uint32_t)to_int(cell(vm, array)[ARRAY_LENGTH]) - from;
    if (!n)
        return true;
    val_t *at = js_item_place(vm, cell(vm, array), from);
    while (gap < n / 3)
        gap = 3 * gap + 1;
    for (; gap; gap /= 3) /* Shell's way to sort, which needs no memory. */
        for (uint32_t i = gap; i < n; i++) {
            val_t v = at[i];
            uint32_t j = i;
            for (; j >= gap && at[j - gap] > v; j -= gap)
                at[j] = at[j - gap];
            at[j] = v;
        }
    for (uint32_t i = 0; i < n; i++)
        if (!(at[i] = js_key_string(vm, (val_t)to_int(at[i]) << 8 | V_INDEX)))
            return false;
    return true;
}

/* The keys of its own, or with `all` of everything that for-in goes over. First the whole numbers,
 * by size, then the others in the order in which they came. */
val_t js_keys(js_vm_t *vm, val_t of, unsigned what)
{
    val_t array = js_array(vm, 0);
    if (!array)
        return V_NONE;
    unsigned skip = what & KEYS_HIDDEN ? 0 : KEY_HIDDEN;
    const bool strings = !(what & KEYS_SYMBOLS);
    const int32_t most = vm->charge + (1 << 14);
    for (val_t o = of; o; o = what & KEYS_ALL ? js_proto_of(vm, o) : V_NONE) {
        if (strings && (is_string(vm, o) || is_kind(vm, o, C_WRAPPER))) {
            val_t s = is_string(vm, o) ? o : cell(vm, o)[WRAPPER_VALUE];
            for (uint32_t i = 0, n = is_string(vm, s) ? js_length(vm, s) : 0; i < n; i++)
                if (!add_key(vm, array, i << 8 | V_INDEX))
                    return V_NONE;
        }
        if (!is_object(vm, o))
            continue;
        if (vm->charge > most) {
            js_throw(vm, E_LONG, V_NONE);
            return V_NONE;
        }
        const uint32_t *p = cell(vm, o);
        unsigned kind = kind_of(p);
        if (strings && has_items(kind)) {
            for (uint32_t i = 0, n = js_used(vm, p); i < n; i++)
                if (js_item(vm, p, i) && !hides(vm, of, o, i << 8 | V_INDEX) &&
                    !add_key(vm, array, i << 8 | V_INDEX))
                    return V_NONE;
            if (what & KEYS_HIDDEN && !add_key(vm, array, NAME(A_length)))
                return V_NONE;
        }
        uint32_t n = props_of(p);
        const val_t *props = n ? cell(vm, p[O_PROPS]) + 1 : NULL;
        if (n && strings && !add_numbers(vm, array, of, o, props, n, skip))
            return V_NONE;
        for (uint32_t i = 0; i < n; i++) {
            val_t key = props[2 * i];
            if ((key & 7) != V_NAME || key >= V_ATTRIBUTE || !props[2 * i + 1] || key & skip ||
                js_is_private(vm, key) || is_symbol(key) == strings)
                continue;
            if (!hides(vm, of, o, key & ~KEY_FLAGS) && !add_key(vm, array, key))
                return V_NONE;
        }
        if (strings && what & KEYS_HIDDEN && kind == C_BUILTIN) {
            uint32_t count;
            const js_fixed_t *f = js_fixed((unsigned)to_int(p[BUILTIN_ID]), &count);
            for (; count--; f++)
                if (f->name < NAMES_WORDS && !js_find_own(vm, p, NAME(f->name)) &&
                    !add_key(vm, array, NAME(f->name)))
                    return V_NONE;
        }
    }
    vm->charge += to_int(cell(vm, array)[ARRAY_LENGTH]) / 16;
    return array;
}
