/* What scripts see of the document: the functions in C of nodes and elements. js_node.c has the
 * tree itself. */
#include "js_small.h"
#include "js_vm.h"

static unsigned id_of(const val_t *args)
{
    return args[1] >> 8 & NATIVE_ID;
}

/* What is set on an element becomes text, and null none. */
static bool to_text(js_vm_t *vm, val_t *at)
{
    if (*at == V_NULL)
        *at = NAME(NAME_EMPTY);
    return js_to_string(vm, at);
}

/* So much in one step is enough, as it cannot be stopped halfway. */
static bool too_long(const js_vm_t *vm)
{
    return vm->charge > vm->steps + (1 << 14);
}

/* --- The way through the tree --- */

/* What is in a template has no parent that a script could see. */
static val_t above(const js_vm_t *vm, val_t node)
{
    return node_tag(vm, node) == A_n_fragment ? V_NONE : js_parent(vm, node);
}

static val_t element_above(const js_vm_t *vm, val_t node)
{
    val_t v = above(vm, node);
    return v && is_element(vm, v) ? v : V_NONE;
}

/* `all`: what is in a template is in it as well. */
static bool is_inside(js_vm_t *vm, val_t node, val_t top, bool all)
{
    uint32_t n = 0;
    for (; node && node != top; n++)
        node = all ? js_parent(vm, node) : above(vm, node);
    vm->charge += (int32_t)(n / 16);
    return node;
}

/* Where the children of a node are. A template has one fragment, always, and they are in there. */
static val_t holder(const js_vm_t *vm, val_t node)
{
    return node_tag(vm, node) == A_template ? js_first(vm, node) : node;
}

static val_t element_before(js_vm_t *vm, val_t v)
{
    do
        v = js_before(vm, v);
    while (v && !is_element(vm, v));
    return v;
}

static val_t or_null(const js_vm_t *vm, val_t v)
{
    return v && node_tag(vm, v) != A_n_fragment ? v : V_NULL;
}

/* The first, the last, the next and the one before, and then the same of elements alone. */
FUNCTION(first_child)
{
    const unsigned what = id_of(args) - FN_first_child;
    bool go = what & 2;
    val_t v = args[2];
    if (!go)
        v = what & 1 ? js_last(vm, v) : js_first(vm, v);
    for (uint32_t n = 1; v && (go || (what & 4 && !is_element(vm, v))); go = false, n++) {
        v = what & 1 ? js_before(vm, v) : js_next(vm, v);
        vm->charge += !(n & 15);
    }
    return or_null(vm, v);
}

FUNCTION(parent) /* parentElement and getRootNode() */
{
    const unsigned id = id_of(args);
    val_t v = args[2], up = id == FN_parent_element ? element_above(vm, v) : above(vm, v);
    if (id != FN_root)
        return up ? up : V_NULL;
    for (; up; up = above(vm, v))
        v = up;
    return v;
}

FUNCTION(children) /* and childNodes. A page that changes does not change them. */
{
    val_t all = js_array(vm, 0);
    for (val_t v = js_first(vm, args[2]); all && v; v = js_next(vm, v))
        if ((is_element(vm, v) || (id_of(args) != FN_children && or_null(vm, v) == v)) &&
            !js_append(vm, all, v))
            return V_NONE;
        else
            vm->charge++;
    return all;
}

FUNCTION(contains) /* and isConnected */
{
    if (id_of(args) == FN_is_connected)
        return BOOL(is_inside(vm, args[2], vm->root[ROOT_DOCUMENT], false));
    return BOOL(is_kind(vm, args[0], C_NODE) && is_inside(vm, args[0], args[2], false));
}

/* 2: the other one comes before, 4: behind, and with that 8: this one is in it, 16: it is in here.
 * 1: one of them is somewhere else. */
FUNCTION(compare_position)
{
    val_t v = args[2], other = args[0];
    if (!is_kind(vm, other, C_NODE))
        return js_refuse(vm, E_NODE, other);
    if (v == other)
        return from_int(0);
    if (is_inside(vm, v, other, false))
        return from_int(10);
    if (is_inside(vm, other, v, false))
        return from_int(20);
    for (val_t up; (up = above(vm, v)) && !too_long(vm); v = up)
        if (is_inside(vm, other, up, false)) {
            while ((v = js_next(vm, v)) && !is_inside(vm, other, v, false))
                vm->charge++;
            return from_int(v ? 4 : 2);
        }
    return from_int(1 | 2 | 32);
}

FUNCTION(node_type)
{
    unsigned tag = node_tag(vm, args[2]);
    return from_int(tag == A_n_text       ? 3
                    : tag == A_n_comment  ? 8
                    : tag == A_n_document ? 9
                    : tag == A_n_fragment ? 11
                                          : 1);
}

FUNCTION(node_name) /* and localName */
{
    char name[LONG_NAME];
    val_t v = NAME(node_tag(vm, args[2]));
    js_text_t t = js_text(vm, v);
    if (id_of(args) != FN_node_name || !is_element(vm, args[2]))
        return v;
    for (uint32_t i = 0; i < t.n; i++)
        name[i] = t.p[i] >= 'a' && t.p[i] <= 'z' ? t.p[i] & ~32 : t.p[i];
    return js_string(vm, name, t.n);
}

/* --- Changes of the tree --- */

static void empty(js_vm_t *vm, val_t node)
{
    for (val_t v; (v = js_first(vm, node));)
        js_unlink(vm, v);
}

/* Puts a node, or what is in a fragment, in front of another one or behind all. */
static void put(js_vm_t *vm, val_t to, val_t node, val_t before)
{
    const bool all = node_tag(vm, node) == A_n_fragment;
    for (val_t v = node; v && (v = all ? js_first(vm, node) : node); v = all ? v : V_NONE) {
        js_unlink(vm, v);
        js_link(vm, to, v, before);
    }
}

/* appendChild(), insertBefore() and replaceChild(), which take a node, and then those that take any
 * number of nodes and texts. */
FUNCTION(append_child)
{
    const unsigned id = id_of(args);
    const bool single = id <= FN_replace_child;
    val_t to = holder(vm, args[2]), before = V_NONE, old = V_NONE, v;
    if (single) {
        if (!is_kind(vm, args[0], C_NODE))
            return js_refuse(vm, E_NODE, args[0]);
        count = 1;
        if (id != FN_append_child && !is_nullish(args[-1])) {
            before = args[-1];
            if (!is_kind(vm, before, C_NODE) || js_parent(vm, before) != to)
                return js_refuse(vm, E_NODE, before);
        }
        if (id == FN_replace_child)
            old = before;
    } else if (id == FN_prepend)
        before = js_first(vm, to);
    else if (id >= FN_before) { /* before(), after() and replaceWith() */
        if (!(to = above(vm, args[2])))
            return V_UNDEFINED;
        before = args[2];
        if (id == FN_replace_with)
            old = before;
    }
    if (old || id == FN_after)
        before = js_next(vm, before);
    for (int i = 0; i < count; i++) {
        val_t *at = &args[-i];
        if (!is_kind(vm, *at, C_NODE)) {
            if (!js_to_string(vm, at) || !(v = js_text_node(vm, A_n_text, *at)))
                return V_NONE;
            *at = v;
        }
        if (!js_has_children(vm, to) || too_long(vm) || is_inside(vm, to, *at, true))
            return js_refuse(vm, E_NODE, *at);
    }
    for (int i = is_inside(vm, to, vm->root[ROOT_DOCUMENT], false) ? 0 : count; i < count; i++)
        for (v = args[-i]; v; v = js_following(vm, args[-i], v, node_tag(vm, v) != A_template)) {
            vm->charge++;
            if (node_tag(vm, v) == A_script && !js_queue(vm, v, QUEUE_ADDED))
                return V_NONE;
        }
    /* Nothing can go wrong any more. */
    for (int i = 0; i < count; i++)
        if (args[-i] == before) {
            before = js_next(vm, before);
            i = -1;
        }
    if (id == FN_replace_children)
        empty(vm, to);
    if (old)
        js_unlink(vm, old);
    for (int i = 0; i < count; i++)
        put(vm, to, args[-i], before);
    return !single ? V_UNDEFINED : old ? old : args[0];
}

FUNCTION(remove_node) /* and removeChild() */
{
    const bool child = id_of(args) == FN_remove_child;
    val_t v = args[child ? 0 : 2];
    if (child && (!is_kind(vm, v, C_NODE) || above(vm, v) != holder(vm, args[2])))
        return js_refuse(vm, E_NODE, v);
    if (above(vm, v))
        js_unlink(vm, v);
    return child ? v : V_UNDEFINED;
}

static val_t copy_node(js_vm_t *vm, val_t node)
{
    const uint32_t *from = cell(vm, node), n = props_of(from);
    val_t new = js_object(vm, C_NODE, (*from >> 8 & 0xff) + 1, from[NODE_TAG]);
    if (!new)
        return V_NONE;
    if (!js_has_children(vm, node)) {
        cell(vm, new)[NODE_TEXT] = *js_text_place(vm, node);
        return new;
    }
    if (!js_expect(vm, new, n))
        return V_NONE;
    const val_t *at = n ? cell(vm, from[O_PROPS]) + 1 : NULL;
    for (uint32_t i = 0; i < n; i++, at += 2)
        if (*at & V_ATTRIBUTE && at[1] &&
            !js_set_attribute(vm, new, *at & ~(KEY_FLAGS | V_ATTRIBUTE), at[1]))
            return V_NONE;
    return new;
}

FUNCTION(clone_node)
{
    val_t v = args[2], copy = copy_node(vm, v), top = copy, next, new;
    const bool deep = js_truth(vm, args[0]);
    bool down = true;
    while (copy) {
        next = down && (deep || node_tag(vm, v) == A_template) ? js_first(vm, v) : V_NONE;
        if (!next) { /* What is beside it, or beside what is above */
            if (v == args[2])
                return top;
            next = js_next(vm, v);
            copy = js_parent(vm, copy);
            if (!next) {
                v = js_parent(vm, v);
                down = false;
                continue;
            }
        }
        if (!(new = copy_node(vm, next)))
            break;
        js_link(vm, copy, new, V_NONE);
        vm->charge++;
        down = true;
        v = next;
        copy = new;
    }
    return V_NONE;
}

/* --- New nodes --- */

FUNCTION(node) /* new Node() and the like, which no script can use */
{
    return js_refuse(vm, E_NOT_CONSTRUCTOR, NAME(A_Node));
}

/* The name of an element or an attribute. What would not be one in HTML is refused. */
static val_t to_name(js_vm_t *vm, val_t *at)
{
    if (!js_to_string(vm, at))
        return V_NONE;
    js_text_t t = js_text(vm, *at);
    bool well = t.n;
    for (uint32_t i = 0; i < t.n; i++)
        well = well && !js_is_space(t.p[i]) && !strchr("\"'<>/=", t.p[i]);
    return well ? js_lower_name(vm, t.p, t.n) : js_refuse(vm, E_NODE, *at);
}

/* createElement(), then with the space of its name first, and the others. */
FUNCTION(create_element)
{
    const unsigned id = id_of(args);
    val_t *at = &args[id == FN_create_in_space ? -1 : 0], name = NAME(A_img);
    if (id == FN_create_fragment)
        return js_node(vm, NAME(A_n_fragment));
    if (id == FN_create_text || id == FN_create_comment)
        return js_to_string(vm, at)
                   ? js_text_node(vm, id == FN_create_text ? A_n_text : A_n_comment, *at)
                   : V_NONE;
    if (id != FN_image && !(name = to_name(vm, at)))
        return V_NONE;
    const char first = js_text(vm, name).p[0];
    return first > '9' ? js_node(vm, name) : js_refuse(vm, E_NODE, name);
}

/* --- Texts --- */

FUNCTION(text) /* textContent, innerText, data and nodeValue */
{
    val_t node = holder(vm, args[2]), v = V_NONE;
    if (!count)
        return js_content(vm, node);
    if (!to_text(vm, &args[0]))
        return V_NONE;
    if (!js_has_children(vm, node)) {
        *js_text_place(vm, node) = args[0];
        return V_UNDEFINED;
    }
    if (args[0] != NAME(NAME_EMPTY) && !(v = js_text_node(vm, A_n_text, args[0])))
        return V_NONE;
    empty(vm, node);
    if (v)
        js_link(vm, node, v, V_NONE);
    return V_UNDEFINED;
}

/* A fragment or a document with what HTML says. */
static val_t parsed(js_vm_t *vm, val_t *args, unsigned tag)
{
    val_t v, reader;
    if (!to_text(vm, &args[0]) || !(v = js_node(vm, NAME(tag))) || !(reader = js_reader(vm, v)))
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    vm->charge += (int32_t)(t.n / 16);
    return js_read_text(vm, reader, t.p, t.n) == t.n && js_read_over(vm, reader) ? v : V_NONE;
}

FUNCTION(parse_html)
{
    return parsed(vm, args, A_n_fragment);
}

/* document.implementation.createHTMLDocument(), and parseFromString() of a DOMParser. Both are the
 * document itself, which saves two objects. */
FUNCTION(new_document)
{
    if (id_of(args) == FN_new_document)
        args[0] = NAME(NAME_EMPTY); /* No script misses the title. */
    return parsed(vm, args, A_n_document);
}

FUNCTION(html) /* innerHTML and outerHTML */
{
    val_t node = args[2], v;
    const bool whole = id_of(args) == FN_outer_html;
    if (!count)
        return js_html(vm, node, whole);
    if (!whole && js_is_raw(vm, node))
        return js_n_text(vm, args, count);
    if (!(v = js_n_parse_html(vm, args, count)))
        return V_NONE;
    if (!whole) {
        node = holder(vm, node);
        empty(vm, node);
        put(vm, node, v, V_NONE);
    } else if (above(vm, node)) {
        put(vm, above(vm, node), v, node);
        js_unlink(vm, node);
    }
    return V_UNDEFINED;
}

/* --- Attributes --- */

static val_t attribute(const js_vm_t *vm, val_t node, unsigned name)
{
    const val_t *at = js_attribute(vm, node, NAME(name));
    return at ? js_piece(vm, *at) : V_NONE;
}

static val_t set_attribute(js_vm_t *vm, val_t node, unsigned name, val_t v)
{
    return v && js_set_attribute(vm, node, NAME(name), v) ? V_UNDEFINED : V_NONE;
}

static val_t remove_attribute(js_vm_t *vm, val_t node, unsigned name)
{
    return js_delete(vm, node, NAME(name) | V_ATTRIBUTE) ? V_UNDEFINED : V_NONE;
}

FUNCTION(get_attribute)
{
    const unsigned id = id_of(args);
    val_t name = to_name(vm, &args[0]), v;
    if (!name)
        return V_NONE;
    if (!is_element(vm, args[2]))
        return js_refuse(vm, E_NOT_THIS, args[2]);
    if (id == FN_set_attribute)
        return js_to_string(vm, &args[-1]) ? set_attribute(vm, args[2], name_id(name), args[-1])
                                           : V_NONE;
    if (id == FN_remove_attribute)
        return remove_attribute(vm, args[2], name_id(name));
    v = attribute(vm, args[2], name_id(name));
    return id == FN_has_attribute ? BOOL(v) : v ? v : V_NULL;
}

FUNCTION(attribute_names)
{
    val_t all = js_array(vm, 0);
    const uint32_t *p = cell(vm, args[2]), n = props_of(p);
    const val_t *at = n ? cell(vm, p[O_PROPS]) + 1 : NULL;
    for (uint32_t i = 0; all && i < n; i++, at += 2)
        if (*at & V_ATTRIBUTE && at[1] && !js_append(vm, all, *at & ~(KEY_FLAGS | V_ATTRIBUTE)))
            return V_NONE;
    return all;
}

/* A property that stands for an attribute, whose name is in the number of the function. */
FUNCTION(reflect)
{
    const unsigned what = args[1] >> REFLECT_SHIFT, name = what & NATIVE_ID;
    const bool yes = what > NATIVE_ID; /* It is there or not. */
    val_t node = args[2], v = attribute(vm, node, name);
    if (!count) {
        if (name == A_content && node_tag(vm, node) == A_template)
            return js_first(vm, node);
        if (name == A_src)
            return js_address(vm, node, NAME(A_src));
        return yes ? BOOL(v) : v ? v : NAME(NAME_EMPTY);
    }
    if (yes) {
        if (!js_truth(vm, args[0]))
            return remove_attribute(vm, node, name);
        args[0] = NAME(NAME_EMPTY);
    }
    return js_to_string(vm, &args[0]) ? set_attribute(vm, node, name, args[0]) : V_NONE;
}

static val_t option_value(js_vm_t *vm, val_t option)
{
    val_t v = attribute(vm, option, A_value);
    return v ? v : js_content(vm, option);
}

FUNCTION(value)
{
    val_t node = args[2], chosen = V_NONE, v = node;
    const unsigned tag = node_tag(vm, node);
    if (tag == A_textarea)
        return js_n_text(vm, args, count);
    if (count && !to_text(vm, &args[0]))
        return V_NONE;
    while (tag == A_select && (v = js_following(vm, node, v, true))) {
        if (node_tag(vm, v) != A_option)
            continue;
        if (!count) {
            if (!chosen || attribute(vm, v, A_selected))
                chosen = v;
            continue;
        }
        val_t is = option_value(vm, v);
        if (!is ||
            !(js_same_text(vm, is, args[0]) ? set_attribute(vm, v, A_selected, NAME(NAME_EMPTY))
                                            : remove_attribute(vm, v, A_selected)))
            return V_NONE;
    }
    if (count)
        return tag == A_select ? V_UNDEFINED : set_attribute(vm, node, A_value, args[0]);
    if (chosen || tag == A_option)
        return option_value(vm, chosen ? chosen : node);
    v = attribute(vm, node, A_value);
    return v ? v : NAME(NAME_EMPTY);
}

/* --- Selectors --- */

enum { MOST_PARTS = 32, LONG_SELECTOR = 2000 };
typedef struct {
    char kind;  /* T for a tag, [ for an attribute, : or what stands between two */
    char how;   /* how the attribute is compared, or a number of `states` */
    bool other; /* in :not() */
    val_t name; /* V_NONE: any */
    js_text_t is;
} part_t;

static const char states[] = "\1first-child\2last-child\3checked\4disabled\5enabled\6empty\7root"
                             "\10focus\10hover\10active";

/* Where in a text another one stands that fits `how` it has to. */
static const char *find(js_text_t t, js_text_t is, char how)
{
    for (const char *p = t.p, *last = p + t.n - is.n; t.n >= is.n && p <= last; p++) {
        if (memcmp(p, is.p, is.n))
            continue;
        const bool first = p == t.p, end = p == last;
        if ((first && end) ||
            (is.n &&
             (how == '*' || (first && how == '^') || (end && how == '$') ||
              (first && how == '|' && p[is.n] == '-') ||
              (how == '~' && (first || js_is_space(p[-1])) && (end || js_is_space(p[is.n]))))))
            return p;
    }
    return NULL;
}

static const char *over_space(const char *p, const char *end)
{
    while (p < end && js_is_space(*p))
        p++;
    return p;
}

/* A name, which loses its \\ on the spot: a text with one is a copy. */
static js_text_t word_at(const char **p, const char *end)
{
    const char *from = *p;
    uint32_t n = 0;
    for (;; ++*p, n++) {
        const char c = *p < end ? **p : ' ';
        if (c == '\\' && *p + 1 < end)
            ((char *)from)[n] = *++*p;
        else if (!(is_digit(c) || (c | 32) >= 'a' || c == '-' || (signed char)c < 0) ||
                 strchr("[\\]^`{|}~", c))
            return (js_text_t){from, n, false};
        else if (from + n != *p)
            ((char *)from)[n] = c;
    }
}

/* The parts of a selector, in the order in which they stand there. How many, or 0 when it throws.
 */
static int parse_selector(js_vm_t *vm, val_t selector, part_t *part)
{
    js_text_t t = js_text(vm, selector);
    if (memchr(t.p, '\\', t.n)) {
        char *copy = js_bytes(vm, C_STRING, t.n);
        if (!copy)
            return 0;
        t.p = memcpy(copy + 4, t.p, t.n);
    }
    const char *p = t.p, *const end = p + t.n;
    int n = 0;
    bool other = false, open = true; /* open: it cannot end here. */
    while (p < end) {
        char c = *p, sign = ' ';
        part_t *s = &part[n];
        if (n == MOST_PARTS || t.n > LONG_SELECTOR)
            goto wrong;
        if (js_is_space(c) || strchr(">+~,", c)) {
            for (; p < end && (js_is_space(*p) || (sign == ' ' && strchr(">+~,", *p))); p++)
                sign = js_is_space(*p) ? sign : *p;
            if (sign == ' ' && (open || p == end || *p == ')'))
                continue;
            if (open || (other && sign != ','))
                goto wrong;
            open = true;
            if (!other)
                part[n++] = (part_t){.kind = sign};
            continue;
        }
        if (other && c == ')' && !open) {
            other = false;
            p++;
            continue;
        }
        *s = (part_t){.kind = '[', .how = '=', .other = other, .name = NAME(A_id)};
        p += c == '#' || c == '.' || c == '[' || c == ':' || c == '*';
        if (c == '[')
            p = over_space(p, end);
        s->is = word_at(&p, end);
        if (!s->is.n != (c == '*'))
            goto wrong;
        if (c == '.') {
            s->how = '~';
            s->name = NAME(A_class);
        } else if (c == '*')
            *s = (part_t){.kind = 'T', .other = other};
        else if (c == ':') {
            if (p < end && *p == '(' && s->is.n == 3 && !memcmp(s->is.p, "not", 3) && !other) {
                p++;
                other = open = true;
                continue;
            }
            s->kind = ':';
            s->how = (char)js_look_up(states, s->is);
            if (!s->how)
                goto wrong;
        } else if (c != '#') {
            s->name = js_lower_name(vm, s->is.p, s->is.n);
            if (!s->name)
                return 0;
            s->kind = c == '[' ? '[' : 'T';
        }
        if (c == '[') {
            p = over_space(p, end);
            s->how = 0;
            if (p < end && *p != ']') {
                s->how = *p++;
                p += s->how != '=' && p < end && *p == '=';
                if (!strchr("~^$*|=", s->how) || p[-1] != '=')
                    goto wrong;
                p = over_space(p, end);
                const char quote = p < end && (*p == '"' || *p == '\'') ? *p++ : 0;
                if (quote) {
                    for (s->is.p = p; p < end && *p != quote; p++)
                        ;
                    s->is.n = (uint32_t)(p - s->is.p);
                    p += p < end;
                } else
                    s->is = word_at(&p, end);
                p = over_space(p, end);
                p += p < end && *p == 'i';
            }
            if (p == end || *p++ != ']')
                goto wrong;
        }
        open = false;
        n++;
    }
    if (!open && !other)
        return n;
wrong:
    return js_throw(vm, E_SELECTOR, selector);
}

static bool fits(js_vm_t *vm, val_t v, const part_t *s)
{
    val_t is;
    if (s->kind == 'T')
        return !s->name || s->name == NAME(node_tag(vm, v));
    if (s->kind == '[') {
        if (!(is = attribute(vm, v, name_id(s->name))))
            return false;
        js_text_t t = js_text(vm, is);
        vm->charge += (int32_t)(t.n / 256);
        return !s->how || find(t, s->is, s->how);
    }
    switch (s->how) {
    case 1:
        return !element_before(vm, v);
    case 2:
        while ((v = js_next(vm, v)) && !is_element(vm, v))
            ;
        return !v;
    case 3:
        return attribute(vm, v, A_checked) || attribute(vm, v, A_selected);
    case 4:
    case 5:
        return !attribute(vm, v, A_disabled) == (s->how == 5);
    case 6:
        return !js_first(vm, v);
    case 7:
        return node_tag(vm, v) == A_html;
    default:
        return false;
    }
}

/* From the last part of a selector to the first one. Where there is a choice among those above or
 * beside an element, the nearest comes first, and the others when a part does not fit. */
static bool matches(js_vm_t *vm, const part_t *part, int n, val_t of)
{
    for (int i = n - 1; i >= 0; i--) {
        val_t v = of, again[2] = {V_NONE, V_NONE};
        int from[2] = {0, 0};
        for (;;) {
            if (i < 0 || part[i].kind == ',')
                return true;
            const char c = part[i].kind;
            if (c == 'T' || c == '[' || c == ':') {
                if (fits(vm, v, &part[i]) != part[i].other) {
                    i--;
                    continue;
                }
                const int k = again[1] ? 1 : 0;
                if (!again[k] || too_long(vm))
                    break;
                v = again[k];
                i = from[k];
                continue;
            }
            const bool up = c == ' ' || c == '>';
            vm->charge++;
            v = up ? element_above(vm, v) : element_before(vm, v);
            if (!v) {
                again[1] = V_NONE;
                if (up || !again[0])
                    break;
                v = again[0];
                i = from[0];
                continue;
            }
            if (c == ' ' || c == '~') {
                again[c == '~'] = v;
                from[c == '~'] = i;
            }
            if (up)
                again[1] = V_NONE;
            i--;
        }
        while (i >= 0 && part[i].kind != ',')
            i--;
    }
    return false;
}

/* All that looks for elements. */
FUNCTION(query)
{
    const unsigned id = id_of(args);
    const bool all = id >= FN_query_all;
    part_t part[MOST_PARTS];
    val_t node = args[2], v = node, list = V_NULL;
    int n = 1;
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    part[0] = (part_t){.kind = '[', .how = '=', .name = NAME(A_id), .is = t};
    if (id == FN_by_name)
        part[0].name = NAME(A_name);
    else if (id == FN_by_tag) {
        part[0] = (part_t){.kind = 'T'};
        if (args[0] != NAME('*') && !(part[0].name = js_lower_name(vm, t.p, t.n)))
            return V_NONE;
    } else if (id == FN_by_class) {
        const char *p = t.p, *const end = p + t.n;
        for (n = 0; (p = over_space(p, end)) < end && n < MOST_PARTS; n++) {
            const char *from = p;
            while (p < end && !js_is_space(*p))
                p++;
            part[n] = part[0];
            part[n].how = '~';
            part[n].name = NAME(A_class);
            part[n].is = (js_text_t){from, (uint32_t)(p - from), false};
        }
    } else if (id != FN_by_id && !(n = parse_selector(vm, args[0], part)))
        return V_NONE;
    if (id == FN_matches)
        return BOOL(matches(vm, part, n, v));
    if (all && !(list = js_array(vm, 0)))
        return V_NONE;
    for (uint32_t seen = 1;; seen++) {
        if (id != FN_closest)
            v = js_following(vm, node, v, node_tag(vm, v) != A_template);
        else if (seen > 1)
            v = element_above(vm, v);
        if (!v)
            return list;
        vm->charge += !(seen & 15);
        if (too_long(vm))
            return js_refuse(vm, E_LONG, V_NONE);
        if (!is_element(vm, v) || !matches(vm, part, n, v))
            continue;
        if (!all)
            return v;
        if (!js_append(vm, list, v))
            return V_NONE;
    }
}

/* --- Parts of elements that are objects themselves --- */

/* `style`, `dataset` and `classList` are made when a script asks for them. They know their element,
 * and everything is in its attributes. */
static val_t new_view(js_vm_t *vm, val_t node, unsigned what)
{
    val_t proto = js_builtin(vm, what), v;
    if (!is_kind(vm, node, C_NODE))
        return js_refuse(vm, E_NODE, node);
    if (!proto || !(v = js_object(vm, C_VIEW, VIEW_WORDS, proto)))
        return V_NONE;
    cell(vm, v)[VIEW_OF] = node;
    cell(vm, v)[VIEW_WHAT] = from_int((int32_t)what);
    return v;
}

FUNCTION(style) /* dataset, classList, and getComputedStyle() */
{
    static const uint8_t whats[] = {B_STYLE_PROTO, B_OBJECT_PROTO, B_CLASSES_PROTO};
    if (id_of(args) == FN_computed_style)
        return new_view(vm, args[0], B_STYLE_PROTO);
    if (count) /* element.style = '...' */
        return js_to_string(vm, &args[0]) ? set_attribute(vm, args[2], A_style, args[0]) : V_NONE;
    return new_view(vm, args[2], whats[id_of(args) - FN_style]);
}

/* Where a property of CSS stands in a style, up to behind the ; and its value. */
static bool find_css(js_text_t t, js_text_t name, js_text_t *whole, js_text_t *value)
{
    const char *p = t.p, *const end = p + t.n;
    while (p < end) {
        const char *from = p = over_space(p, end);
        while (p < end && *p != ':' && *p != ';')
            p++;
        const bool same = (uint32_t)(p - from) >= name.n && !memcmp(from, name.p, name.n) &&
                          over_space(from + name.n, p) == p;
        const char *begin = p < end && *p == ':' ? over_space(p + 1, end) : p;
        char quote = 0;
        for (p = begin; p < end && (quote || *p != ';'); p++)
            if (quote ? *p == quote : *p == '"' || *p == '\'' || *p == '(')
                quote = quote ? 0 : *p == '(' ? ')' : *p;
        if (same) {
            *whole = (js_text_t){from, (uint32_t)(p - from) + (p < end), false};
            while (p > begin && js_is_space(p[-1]))
                p--;
            *value = (js_text_t){begin, (uint32_t)(p - begin), false};
            return true;
        }
        p += p < end;
    }
    return false;
}

static char *join(char *to, js_text_t t, char behind)
{
    memcpy(to, t.p, t.n);
    to[t.n] = behind;
    return to + t.n + 1;
}

/* What a view has under any other name: VIEW_KEY. Then setProperty() and the like of a style. */
FUNCTION(view)
{
    const uint32_t *p = cell(vm, args[2]);
    const unsigned id = id_of(args);
    const bool style = p[VIEW_WHAT] == from_int(B_STYLE_PROTO);
    val_t node = p[VIEW_OF], *new = count ? &args[0] : NULL, old;
    js_text_t name, value = {"", 0, false}, whole = {NULL, 0, false};
    char buffer[LONG_NAME + 2];
    if (id == FN_view) {
        uint32_t n = style ? 0 : 5;
        memcpy(buffer, "data-", 5);
        name = js_text(vm, p[VIEW_KEY]);
        for (uint32_t i = 0; i < name.n && n < LONG_NAME; i++) { /* backgroundColor */
            const char c = name.p[i];
            const bool big = c >= 'A' && c <= 'Z';
            if (big)
                buffer[n++] = '-';
            buffer[n++] = big ? c | 32 : c;
        }
        name = (js_text_t){buffer, n, false};
    } else {
        if (!js_to_string(vm, &args[0]))
            return V_NONE;
        name = js_text(vm, args[0]);
        new = id == FN_get_property ? NULL : &args[-1];
        if (id == FN_remove_property)
            args[-1] = V_NULL;
    }
    if (new && !to_text(vm, new))
        return V_NONE;
    if (!style || (id == FN_view && p[VIEW_KEY] == NAME(A_cssText))) { /* a whole attribute */
        val_t key = style ? NAME(A_style) : js_lower_name(vm, name.p, name.n);
        if (!key)
            return V_NONE;
        if (new)
            return set_attribute(vm, node, name_id(key), *new);
        old = attribute(vm, node, name_id(key));
        return old ? old : style ? NAME(NAME_EMPTY) : V_UNDEFINED;
    }
    old = attribute(vm, node, A_style);
    js_text_t t = js_text(vm, old ? old : NAME(NAME_EMPTY));
    vm->charge += (int32_t)(t.n / 32);
    const bool there = find_css(t, name, &whole, &value);
    if (!new)
        return js_string(vm, value.p, value.n);
    js_text_t is = js_text(vm, *new);
    uint32_t *copy = js_bytes(vm, C_STRING, t.n + name.n + is.n + 4);
    if (!copy)
        return V_NONE;
    char *const from = (char *)(copy + 1), *to = from;
    memcpy(to, t.p, t.n);
    to += t.n;
    if (there) {
        char *at = from + (whole.p - t.p);
        memmove(at, at + whole.n, (size_t)(to - at) - whole.n);
        to -= whole.n;
    }
    if (is.n) {
        if (to > from && to[-1] != ';')
            *to++ = ';';
        to = join(join(to, name, ':'), is, ';');
    }
    return set_attribute(vm, node, A_style, js_cut(vm, copy, from, (uint32_t)(to - from)));
}

FUNCTION(class_add) /* remove(), toggle() and contains() */
{
    const unsigned id = id_of(args);
    val_t node = cell(vm, args[2])[VIEW_OF];
    bool there = false;
    for (int i = 0; i < count && (!i || id <= FN_class_remove); i++) {
        if (!js_to_string(vm, &args[-i]))
            return V_NONE;
        val_t old = attribute(vm, node, A_class);
        js_text_t t = js_text(vm, old ? old : NAME(NAME_EMPTY)), word = js_text(vm, args[-i]);
        vm->charge += (int32_t)(t.n / 64);
        if (too_long(vm))
            return js_refuse(vm, E_LONG, V_NONE);
        const char *at = word.n ? find(t, word, '~') : NULL;
        there = at;
        if (id == FN_class_contains || !word.n)
            continue;
        const bool want = id == FN_class_toggle ? count > 1 ? js_truth(vm, args[-1]) : !there
                                                : id == FN_class_add;
        if (want == there)
            continue;
        uint32_t *copy = js_bytes(vm, C_STRING, t.n + word.n + 2);
        if (!copy)
            return V_NONE;
        char *const from = (char *)(copy + 1), *to = from + t.n;
        memcpy(from, t.p, t.n);
        if (want) {
            if (t.n)
                *to++ = ' ';
            to = join(to, word, 0) - 1;
        } else {
            char *out = from + (at - t.p), *behind = out + word.n;
            behind += behind < to; /* with a space */
            memmove(out, behind, (size_t)(to - behind));
            to -= behind - out;
            to -= to == out && to > from; /* or the one before */
        }
        if (!set_attribute(vm, node, A_class, js_cut(vm, copy, from, (uint32_t)(to - from))))
            return V_NONE;
        there = want;
    }
    return id >= FN_class_toggle ? BOOL(there) : V_UNDEFINED;
}

/* --- The document --- */

FUNCTION(nothing)
{
    return V_UNDEFINED;
}

FUNCTION(document_element) /* head and body, and ownerDocument of any node */
{
    const unsigned id = id_of(args);
    if (id == FN_owner || id == FN_parser)
        return vm->root[ROOT_DOCUMENT];
    val_t v = js_child(vm, args[2], A_html);
    if (v && id != FN_document_element)
        v = js_child(vm, v, id == FN_head ? A_head : A_body);
    return v ? v : V_NULL;
}

FUNCTION(ready_state)
{
    return NAME(vm->page < PAGE_READ   ? A_loading
                : vm->page < PAGE_DONE ? A_interactive
                                       : A_complete);
}

FUNCTION(current_script)
{
    val_t v = vm->root[ROOT_SCRIPT];
    return v == V_UNDEFINED ? V_NULL : v;
}
