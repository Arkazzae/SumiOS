/* What a page does one after the other: its scripts, events and timers. */
#include "js_small.h"
#include "js_vm.h"

bool js_page(js_vm_t *vm, const char *address)
{
    static const uint8_t needed[] = {B_NODE_PROTO, B_ELEMENT_PROTO, B_DOCUMENT_PROTO};
    val_t *root = vm->root, reader;
    vm->step = STEP_ON;
    for (unsigned i = 0; i < sizeof needed; i++)
        if (!js_builtin(vm, needed[i])) /* js_node_proto() expects them. */
            return false;
    root[ROOT_ADDRESS] = js_string(vm, address, (uint32_t)strlen(address));
    root[ROOT_DOCUMENT] = js_node(vm, NAME(A_n_document));
    root[ROOT_EVENT] = V_NONE;
    vm->began = vm->host->now ? vm->host->now(vm->of_host) : 0;
    if (vm->step || !(reader = js_reader(vm, root[ROOT_DOCUMENT])))
        return false;
    root[ROOT_READER] = reader;
    vm->page = PAGE_READING;
    return true;
}

bool js_read_end(js_vm_t *vm)
{
    vm->step = STEP_ON;
    while (!js_read_over(vm, vm->root[ROOT_READER]))
        if (vm->step != STEP_ROOM || !js_make_room(vm))
            return false;
    vm->page = PAGE_READ;
    return true;
}

/* --- Scripts --- */

static bool ends(js_text_t t, const char *with)
{
    size_t n = strlen(with);
    return t.n >= n && !memcmp(t.p + t.n - n, with, n);
}

bool js_queue(js_vm_t *vm, val_t script, unsigned from)
{
    uint32_t *tag = &cell(vm, script)[NODE_TAG];
    const val_t *type = js_attribute(vm, script, NAME(A_type));
    const bool outside = js_attribute(vm, script, NAME(A_src));
    js_text_t t = js_text(vm, type ? js_piece(vm, *type) : NAME(NAME_EMPTY));
    const bool module = ends(t, "module");
    if (*tag & NODE_STARTED)
        return true;
    if (from != QUEUE_NEVER) {
        if ((t.n && !module && !ends(t, "javascript")) ||
            js_attribute(vm, script, NAME(A_nomodule)) ||
            (from == QUEUE_ADDED && !outside && !js_first(vm, script)))
            return true;
        if (!js_append(vm, vm->root[ROOT_SCRIPTS], script))
            return false;
    }
    *tag |= NODE_STARTED;
    if (from == QUEUE_ADDED ? outside
                            : js_attribute(vm, script, NAME(A_async)) && (outside || module))
        *tag |= NODE_SOON;
    else if (from == QUEUE_NEVER || module || (outside && js_attribute(vm, script, NAME(A_defer))))
        *tag |= NODE_LATER;
    return true;
}

bool js_holds_up(const js_vm_t *vm, val_t script)
{
    return (cell(vm, script)[NODE_TAG] & (NODE_STARTED | NODE_LATER | NODE_SOON)) == NODE_STARTED;
}

/* Gets the source of a script. False with a step, or when there is none. */
static bool load(js_vm_t *vm, val_t script)
{
    const val_t *src = js_attribute(vm, script, NAME(A_src)), *type;
    js_source_t *s = js_free_source(vm); /* which moves everything */
    js_source_t new = {.src = NULL};
    size_t size = 0;
    script = vm->root[ROOT_SCRIPT];
    src = js_attribute(vm, script, NAME(A_src));
    type = js_attribute(vm, script, NAME(A_type));
    new.module = type &&ends(js_text(vm, js_piece(vm, *type)), "module");
    if (!s)
        return false;
    if (src) {
        js_text_t t = js_text(vm, js_piece(vm, *src));
        new.src = vm->host->script ? vm->host->script(vm->of_host, t.p, t.n, &size) : NULL;
        new.size = (uint32_t)size;
    } else {
        val_t v = js_content(vm, script);
        if (!v)
            return false;
        js_text_t t = js_text(vm, v);
        new.size = t.n;
        new.src = vm->host->keep ? vm->host->keep(vm->of_host, t.p, t.n) : NULL;
        if (!new.src) {
            char *copy = js_bytes(vm, C_STRING, t.n + JS_PAD);
            if (!copy)
                return false;
            memcpy(copy + 4, t.p, t.n);
            memset(copy + 4 + t.n, 0, JS_PAD);
            new.cell = from_cell(vm, copy);
            new.src = copy + 4;
        }
        *s = new;
        /* The node has the text in there from now on, if there is room for the name. */
        val_t only = js_first(vm, script);
        uint32_t at = (uint32_t)(s - vm->source) << 24;
        v = only && !js_next(vm, only) ? js_intern(vm, new.src, new.size, at, 0) : V_NONE;
        if (v)
            *js_text_place(vm, only) = v;
        vm->step = STEP_ON;
    }
    *s = new;
    vm->next = new.src ? (uint8_t)(s - vm->source) : 0;
    return new.src;
}

/* --- Timers --- */

/* The one that comes next, or NULL. */
static val_t *next_timer(const js_vm_t *vm)
{
    const uint32_t *all = cell(vm, vm->root[ROOT_TIMERS]);
    val_t *at = js_item_place(vm, all, 0), *next = NULL;
    for (val_t *end = at + to_int(all[ARRAY_LENGTH]); at < end; at += TIMER_WORDS)
        if (!next || to_int(at[TIMER_DUE]) < to_int(next[TIMER_DUE]))
            next = at;
    return next;
}

static void drop_timer(js_vm_t *vm, val_t *at)
{
    val_t all = vm->root[ROOT_TIMERS];
    const uint32_t n = (uint32_t)to_int(cell(vm, all)[ARRAY_LENGTH]);
    memmove(at, at + TIMER_WORDS,
            4 * (n - TIMER_WORDS) -
                (size_t)((char *)at - (char *)js_item_place(vm, cell(vm, all), 0)));
    js_set_length(vm, all, n - TIMER_WORDS);
}

/* setInterval() and requestAnimationFrame(), and for the library what comes as soon as the page is
 * read, without any time. */
FUNCTION(set_timeout)
{
    const bool again = args[1] == NATIVE(FN_set_interval), frame = args[1] == NATIVE(FN_frame);
    const bool soon = args[1] == NATIVE(FN_soon);
    const int32_t least = again ? 4 : !soon;
    val_t all = vm->root[ROOT_TIMERS];
    double x = 16;
    if (!js_callable(vm, args[0]))
        return js_refuse(vm, E_NOT_FUNCTION, args[0]);
    if (!frame && !js_to_number(vm, &args[-1], &x))
        return V_NONE;
    const int32_t wait = x >= least ? x < 1e9 ? (int32_t)x : 1000000000 : least;
    const uint32_t n = (uint32_t)to_int(cell(vm, all)[ARRAY_LENGTH]);
    if (n >= MOST_TIMERS * TIMER_WORDS)
        return js_refuse(vm, E_LONG, V_NONE);
    if (!js_array_set(vm, all, n + TIMER_WITH, frame ? from_int(vm->clock + wait) : args[-2]))
        return V_NONE;
    val_t *at = js_item_place(vm, cell(vm, all), n);
    at[TIMER_DUE] = from_int(vm->clock + wait);
    at[TIMER_EVERY] = from_int(again ? wait : 0);
    at[TIMER_CALL] = args[0];
    /* No script can guess the number of what the library waits for. */
    return at[TIMER_ID] = from_int(soon ? -(1 << 29) : ++vm->timers);
}

FUNCTION(clear_timeout)
{
    val_t all = vm->root[ROOT_TIMERS];
    for (uint32_t i = TIMER_ID; i < js_used(vm, cell(vm, all)); i += TIMER_WORDS)
        if (js_item(vm, cell(vm, all), i) == args[0])
            drop_timer(vm, js_item_place(vm, cell(vm, all), i - TIMER_ID));
    return V_UNDEFINED;
}

int32_t js_wait(const js_vm_t *vm)
{
    const val_t *at = next_timer(vm);
    const int32_t wait = at ? to_int(at[TIMER_DUE]) - vm->clock : -1;
    return at && wait < 0 ? 0 : wait;
}

void js_forward(js_vm_t *vm, int32_t ms)
{
    vm->clock += vm->clock < 1 << 28 ? ms : 0;
}

/* --- Events --- */

static bool tell(js_vm_t *vm, val_t what, unsigned type)
{
    return js_begin(vm, (val_t)LIB_send << 8 | V_LIBRARY, what, NAME(type));
}

bool js_event(js_vm_t *vm, uint32_t element, const char *type)
{
    val_t *root = vm->root;
    vm->step = STEP_ON;
    vm->prevented = false;
    while (!(root[ROOT_TYPE] = js_intern(vm, type, (uint32_t)strlen(type), ~0u, 0)))
        if (!js_make_room(vm))
            return false;
    root[ROOT_EVENT] = js_element(vm, element);
    return root[ROOT_EVENT];
}

bool js_prevented(const js_vm_t *vm)
{
    return vm->prevented;
}

/* --- Addresses --- */

/* Where the parts of an address begin. The first one is its scheme, which ends at HOST, before the
 * slashes, and is empty when the address needs another one before it. */
enum { SCHEME, SLASHES, HOST, PORT, PATH, QUERY, HASH, END, PARTS };

static uint32_t up_to(js_text_t t, uint32_t i, const char *signs)
{
    while (i < t.n && !strchr(signs, t.p[i]))
        i++;
    return i;
}

static void split(js_text_t t, uint32_t at[PARTS])
{
    uint32_t i = up_to(t, 0, ":/?#");
    at[SCHEME] = 0;
    at[SLASHES] = i = i < t.n && t.p[i] == ':' ? i + 1 : 0;
    i += i + 1 < t.n && t.p[i] == '/' && t.p[i + 1] == '/' ? 2 : 0;
    at[HOST] = i;
    if (i > at[SLASHES])
        i = up_to(t, i, "/?#");
    at[PATH] = i;
    i = up_to(t, at[HOST], ":/?#");
    at[PORT] = i < at[PATH] ? i : at[PATH];
    at[QUERY] = i = up_to(t, at[PATH], "?#");
    at[HASH] = up_to(t, i, "#");
    at[END] = t.n;
}

/* The address `to` as it stands on a page with the address `from`. */
static val_t resolve(js_vm_t *vm, val_t from, val_t to)
{
    js_text_t t = js_text(vm, to), base = js_text(vm, from);
    uint32_t at[PARTS], of[PARTS], keep = 0, n, size;
    bool slash = false;
    for (; t.n && js_is_space(*t.p); t.n--)
        t.p++;
    while (t.n && js_is_space(t.p[t.n - 1]))
        t.n--;
    split(t, at);
    split(base, of);
    if (!at[SLASHES]) {
        if (!of[SLASHES])
            return js_refuse(vm, E_URL, to);
        keep = of[at[HOST] ? SLASHES : at[QUERY] ? PATH : at[HASH] ? QUERY : HASH];
        if (at[QUERY] && !at[HOST] && *t.p != '/') {
            slash = true;
            for (uint32_t i = keep; i < of[QUERY]; i++)
                if (base.p[i] == '/') {
                    keep = i + 1;
                    slash = false;
                }
        }
    }
    uint32_t *copy = js_bytes(vm, C_STRING, keep + t.n + 2);
    if (!copy)
        return V_NONE;
    char *const out = (char *)(copy + 1);
    memcpy(out, base.p, keep);
    out[keep] = '/';
    memcpy(out + keep + slash, t.p, t.n);
    size = keep + slash + t.n;
    vm->charge += (int32_t)(size / 64);
    split((js_text_t){out, size, false}, at);
    char *const path = out + at[PATH], *const end = out + at[QUERY], *dot = path;
    if (at[HOST] > at[SLASHES] && path == end) {
        memmove(path + 1, path, size++ - at[PATH]);
        *path = '/';
    } else if (at[HOST] > at[SLASHES]) { /* without /./ and /../ */
        for (const char *p = path; p < end; p += n) {
            for (n = 1; p + n < end && p[n] != '/'; n++)
                ;
            const bool up = n == 3 && p[1] == '.' && p[2] == '.';
            if (up)
                while (dot > path && *--dot != '/')
                    ;
            else if (n != 2 || p[1] != '.') {
                memmove(dot, p, n);
                dot += n;
                continue;
            }
            if (p + n == end)
                *dot++ = '/';
        }
        memmove(dot, end, size - at[QUERY]);
        size -= (uint32_t)(end - dot);
    }
    return js_cut(vm, copy, out, size);
}

val_t js_address(js_vm_t *vm, val_t node, val_t name)
{
    const val_t *at = js_attribute(vm, node, name);
    return at ? resolve(vm, vm->root[ROOT_ADDRESS], js_piece(vm, *at)) : NAME(NAME_EMPTY);
}

FUNCTION(url) /* new URL(), which is a text with the functions below */
{
    val_t proto = js_builtin(vm, B_URL_PROTO), v;
    if (!js_to_string(vm, &args[0]) || (args[-1] != V_UNDEFINED && !js_to_string(vm, &args[-1])) ||
        !(v = proto ? js_object(vm, C_WRAPPER, WRAPPER_WORDS, proto) : V_NONE))
        return V_NONE;
    val_t all = resolve(vm, args[-1] == V_UNDEFINED ? NAME(NAME_EMPTY) : args[-1], args[0]);
    cell(vm, v)[WRAPPER_VALUE] = all ? all : V_UNDEFINED;
    return all ? v : V_NONE;
}

static val_t go(js_vm_t *vm, val_t to)
{
    val_t all = resolve(vm, vm->root[ROOT_ADDRESS], to);
    js_text_t t = js_text(vm, all);
    if (all && vm->host->go)
        vm->host->go(vm->of_host, t.p, t.n, 0);
    return all ? V_UNDEFINED : V_NONE;
}

/* The address of a URL, of a link or of the page, and its parts. A script that sets that of the
 * page only tells the host. */
FUNCTION(href)
{
    static const uint8_t parts[] = {SCHEME << 4 | END, SCHEME << 4 | SLASHES, HOST << 4 | PATH,
                                    HOST << 4 | PORT,  PORT << 4 | PATH,      PATH << 4 | QUERY,
                                    QUERY << 4 | HASH, HASH << 4 | END,       SCHEME << 4 | PATH,
                                    SCHEME << 4 | END};
    static const char signs[] = "\0\0\0\0:/?#\0";
    const unsigned what = (args[1] >> 8) - FN_href;
    const bool set = count && what + FN_href != FN_href_text;
    const bool node = is_element(vm, args[2]), own = is_kind(vm, args[2], C_WRAPPER);
    val_t all = node  ? js_address(vm, args[2], NAME(A_href))
                : own ? cell(vm, args[2])[WRAPPER_VALUE]
                      : vm->root[ROOT_ADDRESS];
    uint32_t at[PARTS];
    if (!all || (set && !js_to_string(vm, &args[0])))
        return V_NONE;
    js_text_t t = js_text(vm, all), v = js_text(vm, set ? args[0] : NAME(NAME_EMPTY));
    split(t, at);
    const uint32_t from = at[parts[what] >> 4], to = at[parts[what] & 15];
    const char sign = signs[what];
    if (!set) {
        /* A ? or # alone is nothing, and neither is the : before a port. */
        const uint32_t skip = from < to && (sign == ':' || (what > 5 && to - from == 1));
        return js_string(vm, t.p + from + skip, to - from - skip);
    }
    if (!what)
        all = node ? args[0] : resolve(vm, all, args[0]);
    else {
        uint32_t *copy = js_bytes(vm, C_STRING, t.n + v.n + 1);
        if (!copy)
            return V_NONE;
        char *const begin = (char *)(copy + 1), *out = begin + from;
        memcpy(begin, t.p, from);
        if (sign && v.n && *v.p != sign)
            *out++ = sign;
        memcpy(out, v.p, v.n);
        out += v.n;
        memcpy(out, t.p + to, t.n - to);
        all = js_cut(vm, copy, begin, (uint32_t)(out - begin) + t.n - to);
    }
    if (!all)
        return V_NONE;
    if (node)
        return js_set_attribute(vm, args[2], NAME(A_href), all) ? V_UNDEFINED : V_NONE;
    if (!own)
        return go(vm, all);
    cell(vm, args[2])[WRAPPER_VALUE] = all;
    return V_UNDEFINED;
}

/* location.assign(), replace() and reload(), and submit() of a form */
FUNCTION(go)
{
    const unsigned id = args[1] >> 8;
    if (id == FN_submit) {
        if (vm->host->go)
            vm->host->go(vm->of_host, NULL, 0, js_number_of(vm, args[2]));
        return V_UNDEFINED;
    }
    if (id == FN_reload)
        args[0] = vm->root[ROOT_ADDRESS];
    return js_to_string(vm, &args[0]) ? go(vm, args[0]) : V_NONE;
}

/* Of fetch() and XMLHttpRequest. With an address alone: the whole one, without its fragment. With
 * an array as well: it asks the host, and the array gets the text, the status and the type. The
 * text stays where the host has it, as that of a name. Null: it cannot be had. Undefined: nothing
 * is heard of it. */
FUNCTION(ask)
{
    enum { TYPE = 100 };
    js_got_t got = {0};
    js_gets_t went = JS_BROKEN;
    if (count < 2) {
        val_t all =
            js_to_string(vm, &args[0]) ? resolve(vm, vm->root[ROOT_ADDRESS], args[0]) : V_NONE;
        js_text_t t = js_text(vm, all ? all : NAME(NAME_EMPTY));
        return all ? js_string(vm, t.p, up_to(t, 0, "#")) : V_NONE;
    }
    /* All the room first, as the host is asked only once. */
    js_source_t *s = js_free_source(vm);
    uint32_t *type = js_names_room(vm) ? js_bytes(vm, C_STRING, TYPE) : NULL, n = 0;
    if (!type)
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    if (s && vm->host->get && t.n > 8 &&
        (!memcmp(t.p, "https://", 8) || !memcmp(t.p, "http://", 7)))
        went = vm->host->get(vm->of_host, t.p, t.n, &got);
    if (went != JS_GIVEN || got.size > JS_SIZE_MAX)
        return went == JS_LATER ? V_UNDEFINED : V_NULL;
    vm->charge += (int32_t)(got.size / 64);
    *s = (js_source_t){.src = got.text, .size = (uint32_t)got.size};
    const uint32_t mark = got.size > 2 && !memcmp(got.text, "\xef\xbb\xbf", 3) ? 3 : 0;
    val_t *to = js_item_place(vm, cell(vm, args[-1]), 0);
    to[0] = js_intern(vm, got.text + mark, (uint32_t)got.size - mark,
                      (uint32_t)(s - vm->source) << 24 | mark, 0);
    to[1] = from_int(got.status);
    while (n < TYPE && got.type[n])
        n++;
    memcpy(type + 1, got.type, n);
    to[2] = js_cut(vm, type, (const char *)(type + 1), n);
    return args[-1];
}

FUNCTION(push_state) /* and replaceState(). Only what the page knows of its address changes. */
{
    if (is_nullish(args[-2]))
        return V_UNDEFINED;
    if (!js_to_string(vm, &args[-2]))
        return V_NONE;
    val_t all = resolve(vm, vm->root[ROOT_ADDRESS], args[-2]);
    vm->root[ROOT_ADDRESS] = all ? all : vm->root[ROOT_ADDRESS];
    return all ? V_UNDEFINED : V_NONE;
}

FUNCTION(location)
{
    return count ? js_n_go(vm, args, count) : js_builtin(vm, B_LOCATION);
}

/* document.write(), which the library gives one text. What was read already stands in the place of
 * `this`, as it may take more than one collection. */
FUNCTION(write)
{
    if (!js_to_string(vm, &args[0]))
        return V_NONE;
    js_text_t t = js_text(vm, args[0]);
    uint32_t at = is_int(args[2]) ? (uint32_t)to_int(args[2]) : 0;
    if (vm->page == PAGE_READING)
        at += js_read_text(vm, vm->root[ROOT_READER], t.p + at, t.n - at);
    args[2] = from_int((int32_t)at);
    return vm->step ? V_NONE : V_UNDEFINED;
}

/* --- One thing after the other --- */

bool js_turn(js_vm_t *vm)
{
    val_t *root = vm->root;
    if (!vm->page)
        return false;
    if (root[ROOT_EVENT]) {
        vm->asked = tell(vm, root[ROOT_EVENT], name_id(root[ROOT_TYPE]));
        root[ROOT_EVENT] = vm->asked ? V_NONE : root[ROOT_EVENT];
        return vm->asked;
    }
    for (uint32_t i = 0;;) {
        val_t script = root[ROOT_SCRIPT];
        if (script != V_UNDEFINED) { /* It is over, or there was nothing to run. */
            if (js_attribute(vm, script, NAME(A_src)) &&
                !tell(vm, script, vm->missing ? A_error : A_load))
                return false;
            root[ROOT_SCRIPT] = V_UNDEFINED;
            if (vm->fp)
                return true;
        }
        uint32_t *all = cell(vm, root[ROOT_SCRIPTS]), n = (uint32_t)to_int(all[ARRAY_LENGTH]);
        if (i == n)
            break;
        val_t *at = js_item_place(vm, all, i);
        uint32_t word = cell(vm, *at)[NODE_TAG];
        if (vm->page < (word & NODE_SOON ? PAGE_READY : word & NODE_LATER ? PAGE_READ : 0)) {
            i++;
            continue;
        }
        root[ROOT_SCRIPT] = *at;
        vm->missing = !load(vm, *at);
        if (vm->step) {
            root[ROOT_SCRIPT] = V_UNDEFINED;
            return false;
        }
        all = cell(vm, root[ROOT_SCRIPTS]);
        at = js_item_place(vm, all, i);
        memmove(at, at + 1, 4 * (n - 1 - i));
        js_set_length(vm, root[ROOT_SCRIPTS], n - 1);
        if (!vm->missing)
            return true;
    }
    if (vm->page == PAGE_READ || vm->page == PAGE_READY) {
        const bool ready = vm->page == PAGE_READY;
        vm->page++; /* as document.readyState says it */
        if (tell(vm, root[ready ? ROOT_GLOBAL : ROOT_DOCUMENT],
                 ready ? A_load : A_DOMContentLoaded))
            return true;
        vm->page--;
        return false;
    }
    val_t *at = next_timer(vm);
    if (!at || vm->page == PAGE_READING || to_int(at[TIMER_DUE]) > vm->clock)
        return false;
    const bool well = js_begin(vm, at[TIMER_CALL], at[TIMER_WITH], V_UNDEFINED);
    if (vm->step == STEP_ROOM)
        return false;
    at = next_timer(vm); /* the same one, which may have moved */
    if (at[TIMER_EVERY] == from_int(0))
        drop_timer(vm, at);
    else
        at[TIMER_DUE] = from_int(vm->clock + to_int(at[TIMER_EVERY]));
    return well;
}
