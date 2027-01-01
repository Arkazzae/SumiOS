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
    root[ROOT_SCRIPTS] = js_array(vm, 4);
    if (vm->step || !(reader = js_reader(vm, root[ROOT_DOCUMENT])) ||
        !js_builtin(vm, B_INTERNAL) ||
        !js_define(vm, root[ROOT_GLOBAL], NAME(A_document), root[ROOT_DOCUMENT], KEY_HIDDEN) ||
        !js_define(vm, root[ROOT_BUILTIN + B_INTERNAL], NAME(A_d_document), root[ROOT_DOCUMENT], 0))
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

bool js_turn(js_vm_t *vm)
{
    val_t *root = vm->root;
    if (!vm->page)
        return false;
    root[ROOT_SCRIPT] = V_UNDEFINED;
    for (uint32_t i = 0;;) {
        uint32_t *all = cell(vm, root[ROOT_SCRIPTS]), n = (uint32_t)to_int(all[ARRAY_LENGTH]);
        if (i == n)
            return false;
        val_t *at = js_item_place(vm, all, i);
        uint32_t word = cell(vm, *at)[NODE_TAG];
        if (vm->page < (word & NODE_SOON ? PAGE_READY : word & NODE_LATER ? PAGE_READ : 0)) {
            i++;
            continue;
        }
        root[ROOT_SCRIPT] = *at;
        bool well = load(vm, *at);
        if (vm->step)
            return false;
        all = cell(vm, root[ROOT_SCRIPTS]);
        at = js_item_place(vm, all, i);
        memmove(at, at + 1, 4 * (n - 1 - i));
        js_set_length(vm, root[ROOT_SCRIPTS], n - 1);
        if (well)
            return true;
    }
}
