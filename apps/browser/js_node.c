/* The document: nodes, the reader that makes them from HTML and the writer that goes the other way.
 * js_engine.md says how a node lies in the block. */
#include "js_scan.h"
#include "js_small.h"
#include "js_vm.h"

/* --- What the reader knows about tags --- */

enum { /* What an element is, by its tag. */
       IS_VOID = 1,
       IN_HEAD = 2,
       ENDS_P = 4,  /* A paragraph ends where it begins. */
       IS_WALL = 8, /* An end inside of it does not reach what is around it. */
       IS_RAW = 16, /* It has text and no elements. */
       IS_LIST = 32 /* An item inside of it does not end one around it. */
};
/* In front of each name what it is, always less than a letter. h1 to h6 are not here. */
static const char tags[] =
    "\1area\1br\1col\1embed\1img\1input\1param\1source\1track\1wbr\5hr\3base\3link\3meta\22script"
    "\22style\22title\22noscript\12template\20textarea\20iframe\20noembed\20noframes\20svg\24xmp"
    "\4address\4article\4aside\4blockquote\4center\4details\4dialog\4dir\4div\4fieldset"
    "\4figcaption\4figure\4footer\4form\4header\4hgroup\4main\4menu\4nav\4p\4pre\4section\4summary"
    "\4li\4dt\4dd\44ul\44ol\44dl\40select\40button\14table\10td\10th\10caption\10object";
/* Of those that end each other: a group * 4 and a place in it. One ends what has the same place or
 * one before it. */
static const char items[] =
    "\5li\11dt\11dd\15option\16optgroup\21td\21th\22tr\23tbody\23thead\23tfoot";
enum { IN_TABLE = 16 };

unsigned js_look_up(const char *list, js_text_t t)
{
    while (*list) {
        unsigned what = (uint8_t)*list++;
        const char *name = list;
        while (*list >= '-')
            list++;
        if ((uint32_t)(list - name) == t.n && !memcmp(name, t.p, t.n))
            return what;
    }
    return 0;
}

static unsigned tag_kind(js_text_t t)
{
    return t.n == 2 && t.p[0] == 'h' && is_digit(t.p[1]) ? ENDS_P : js_look_up(tags, t);
}

/* What an open element has to say when others begin and end is in the word with its tag. */
enum { TAG_WALL = 1 << 24, TAG_LIST = 1 << 25, TAG_VOID = 1 << 26, TAG_ITEM = 27 };

/* --- Nodes --- */

val_t js_node_proto(const js_vm_t *vm, val_t tag)
{
    unsigned id = name_id(tag);
    return vm->root[ROOT_BUILTIN + (is_element_tag(id)   ? B_ELEMENT_PROTO
                                    : id == A_n_document ? B_DOCUMENT_PROTO
                                                         : B_NODE_PROTO)];
}

val_t js_node(js_vm_t *vm, val_t tag)
{
    unsigned id = name_id(tag);
    bool text = id == A_n_text || id == A_n_comment;
    js_text_t t = js_text(vm, tag);
    unsigned kind = text ? 0 : tag_kind(t);
    val_t node = js_object(vm, C_NODE, text ? TEXT_WORDS : NODE_WORDS,
                           tag | (kind & IS_WALL ? TAG_WALL : 0) | (kind & IS_LIST ? TAG_LIST : 0) |
                               (kind & IS_VOID ? TAG_VOID : 0) | js_look_up(items, t) << TAG_ITEM);
    if (id == A_template && node) { /* What is inside is not a part of the page. */
        val_t inside = js_object(vm, C_NODE, NODE_WORDS, NAME(A_n_fragment) | TAG_WALL);
        if (!inside)
            return V_NONE;
        js_link(vm, node, inside, V_NONE);
    }
    return node;
}

bool js_is_raw(const js_vm_t *vm, val_t node)
{
    unsigned tag = node_tag(vm, node);
    return is_element_tag(tag) && tag_kind(js_text(vm, NAME(tag))) & IS_RAW;
}

val_t js_text_node(js_vm_t *vm, unsigned tag, val_t text)
{
    val_t node = js_object(vm, C_NODE, TEXT_WORDS, NAME(tag));
    if (node)
        cell(vm, node)[NODE_TEXT] = text;
    return node;
}

val_t js_last(const js_vm_t *vm, val_t node)
{
    return node && js_has_children(vm, node) ? cell(vm, node)[NODE_LAST] : V_NONE;
}

val_t js_first(const js_vm_t *vm, val_t node)
{
    val_t last = js_last(vm, node);
    return last ? cell(vm, last)[NODE_NEXT] : V_NONE;
}

val_t js_next(const js_vm_t *vm, val_t node)
{
    const uint32_t *p = cell(vm, node);
    return p[NODE_PARENT] && cell(vm, p[NODE_PARENT])[NODE_LAST] != node ? p[NODE_NEXT] : V_NONE;
}

/* The one in front, which for the first is the last. */
static val_t around(js_vm_t *vm, val_t node)
{
    val_t v = cell(vm, cell(vm, node)[NODE_PARENT])[NODE_LAST], next;
    uint32_t n = 0;
    for (; (next = cell(vm, v)[NODE_NEXT]) != node; v = next)
        n++;
    vm->charge += (int32_t)(n / 16);
    return v;
}

val_t js_before(js_vm_t *vm, val_t node)
{
    val_t parent = cell(vm, node)[NODE_PARENT];
    return parent && js_first(vm, parent) != node ? around(vm, node) : V_NONE;
}

val_t js_following(const js_vm_t *vm, val_t top, val_t v, bool deep)
{
    val_t next = deep ? js_first(vm, v) : V_NONE;
    for (; !next && v != top; v = cell(vm, v)[NODE_PARENT])
        next = js_next(vm, v);
    return next;
}

void js_link(js_vm_t *vm, val_t parent, val_t node, val_t before)
{
    uint32_t *to = cell(vm, parent), *p = cell(vm, node);
    p[NODE_PARENT] = parent;
    p[NODE_NEXT] = node;
    if (to[NODE_LAST]) {
        val_t *at = &cell(vm, before ? around(vm, before) : to[NODE_LAST])[NODE_NEXT];
        p[NODE_NEXT] = *at;
        *at = node;
    }
    if (!before)
        to[NODE_LAST] = node;
}

void js_unlink(js_vm_t *vm, val_t node)
{
    uint32_t *p = cell(vm, node), *from = cell(vm, p[NODE_PARENT]);
    if (!p[NODE_PARENT])
        return;
    val_t before = around(vm, node);
    cell(vm, before)[NODE_NEXT] = p[NODE_NEXT];
    if (from[NODE_LAST] == node)
        from[NODE_LAST] = before == node ? V_NONE : before;
    p[NODE_PARENT] = p[NODE_NEXT] = V_NONE;
}

val_t js_child(const js_vm_t *vm, val_t node, unsigned tag)
{
    val_t v = js_first(vm, node);
    while (v && node_tag(vm, v) != tag)
        v = js_next(vm, v);
    return v;
}

val_t *js_attribute(const js_vm_t *vm, val_t node, val_t name)
{
    val_t *at = js_find_own(vm, cell(vm, node), name | V_ATTRIBUTE);
    return at && at[1] ? at + 1 : NULL;
}

bool js_set_attribute(js_vm_t *vm, val_t node, val_t name, val_t value)
{
    return js_define(vm, node, name | V_ATTRIBUTE, value, KEY_HIDDEN);
}

val_t *js_text_place(const js_vm_t *vm, val_t node)
{
    uint32_t *p = cell(vm, node);
    return props_of(p) ? js_find_own(vm, p, JS_TEXT_KEY) + 1 : &p[NODE_TEXT];
}

/* --- The reader --- */

/* All that it knows between two bytes. It lies in the block, so a collection can come there. */
typedef struct {
    uint32_t head;
    val_t top;     /* the document or the fragment */
    val_t open;    /* the innermost open element. The others are its parents. */
    val_t element; /* the one whose tag is not over yet, or whose text comes */
    val_t wait;    /* a text that has no node yet */
    val_t text;    /* the text or the tag so far */
    /* Whole numbers: */
    val_t how;  /* state | quote << 8 | R_LEFT | how many svg are open in one << 17 */
    val_t from; /* where the value or the text begins in the page, or -1 */
    val_t at;   /* how many bytes of the page were read */
} reader_t;
enum { READER_WORDS = sizeof(reader_t) / 4 - 1 };
enum { TEXT, LESS, TAG, RAW, REMARK };
enum { R_LEFT = 1 << 16, R_INSIDE = 2 << 16 }; /* R_LEFT: it is long, so it stays in the page. */

enum {
    MOST_DEPTH = 256,
    LONG_TEXT = 32,    /* More of a text that no script wants stays in the page, */
    LONG_VALUE = 1024, /* and more of the value of an attribute, such as a picture. */
    LONG_LETTER = 32,
    LONG_REMARK = 80,
    TAIL = 16,     /* So much of a text that stays there is known, to see its end. */
    BYTE_ROOM = 64 /* What one byte can take, but for tags. */
};
/* In the place of a value that stays there, with two numbers of 32 bits behind it. */
#define LEFT_VALUE '\1'

/* The same while it reads. The open text begins behind the last cell, where the next one would
 * come. So it has to end before there can be another one. */
typedef struct {
    js_vm_t *vm;
    reader_t *r;
    char *text; /* or NULL */
    uint32_t size, how;
    int32_t at, from;
    bool page;  /* It reads a document and not what a script gives to innerHTML. */
    bool stops; /* A script comes first. */
} read_t;

static void drop(read_t *r)
{
    r->text = NULL;
    r->size = 0;
}

static void add(read_t *r, char c)
{
    if (!r->text)
        r->text = r->vm->free + 4;
    r->text[r->size++] = c;
}

/* The open text becomes a cell that stays until the next time. */
static void keep_text(read_t *r)
{
    char *end = r->text + r->size;
    if (!r->text)
        return;
    while ((uintptr_t)end & 3)
        *end++ = 0;
    r->r->text = from_cell(r->vm, r->text - 4);
    *cell(r->vm, r->r->text) = HEAD(C_STRING, r->size);
    r->vm->free = end;
    drop(r);
}

/* Goes on with the text of the last time, which a script may have put something behind. */
static bool open_text(read_t *r)
{
    js_vm_t *vm = r->vm;
    if (!r->r->text)
        return true;
    uint32_t *old = cell(vm, r->r->text), size = *old >> 8;
    if ((char *)old + js_cell_bytes(*old) == vm->free)
        vm->free = (char *)old;
    else if (js_room(vm, size + BYTE_ROOM))
        memcpy(vm->free + 4, old + 1, size);
    else
        return false;
    r->text = vm->free + 4;
    r->size = size;
    r->r->text = V_NONE;
    return true;
}

static bool is_letter(char c)
{
    return (c | 32) >= 'a' && (c | 32) <= 'z';
}

/* The letter that stands between & and ; or 0. */
static uint32_t letter(const js_vm_t *vm, const char *p, uint32_t n)
{
    static const char names[] = "&amp\0<lt\0>gt\0\"quot\0'apos\0\xa0nbsp\0";
    char name[LONG_LETTER + 1];
    memcpy(name, p, n);
    name[n] = 0;
    if (*name == '#') {
        double x;
        bool hex = (name[1] | 32) == 'x';
        if (n < 2u + hex || js_read_base(name + 1 + hex, name + n, hex ? 16 : 10, &x) != name + n)
            return 0;
        return x < 1 || x > 0x10ffff || (x >= 0xd800 && x < 0xe000) ? 0xfffd : (uint32_t)x;
    }
    for (p = names; *p; p += strlen(p) + 1)
        if (!strcmp(p + 1, name))
            return (uint8_t)*p;
    return vm->host->entity && n > 1 ? vm->host->entity(vm->of_host, name) : 0;
}

/* Puts letters in the place of their names, which never take less. Returns what is left of `n`. */
static uint32_t unescape(const js_vm_t *vm, char *text, uint32_t n)
{
    char *to = text;
    for (const char *p = text, *const end = p + n; p < end;) {
        const char *q = p;
        while (*p == '&' && ++q < end && *q != ';' && q - p <= LONG_LETTER)
            ;
        uint32_t c = q > p && q < end && *q == ';' ? letter(vm, p + 1, (uint32_t)(q - p - 1)) : 0;
        if (c)
            to += js_utf8(c, to);
        else
            *to++ = *p;
        p = c ? q + 1 : p + 1;
    }
    return (uint32_t)(to - text);
}

/* The open text as a string, but for its last bytes. Nothing can go wrong, as there is room for it
 * already. */
static val_t take(read_t *r, uint32_t from, uint32_t behind, bool letters)
{
    js_vm_t *vm = r->vm;
    char *text = r->text + from;
    uint32_t n = r->size - from - behind;
    val_t v = NAME(NAME_EMPTY);
    if (r->text)
        v = js_cut(vm, (uint32_t *)(void *)(r->text - 4), text,
                   letters ? unescape(vm, text, n) : n);
    drop(r);
    return v;
}

val_t js_lower_name(js_vm_t *vm, const char *p, uint32_t n)
{
    char name[LONG_NAME];
    n = n < LONG_NAME ? n : LONG_NAME;
    for (uint32_t i = 0; i < n; i++)
        name[i] = p[i] >= 'A' && p[i] <= 'Z' ? p[i] | 32 : p[i];
    return js_intern(vm, name, n, ~0u, 0);
}

/* Finds `html`, `head` or `body`, and makes and opens it when nothing in the page did. A script can
 * have taken the open head out of the page. What belongs in it goes there all the same. */
static val_t part(read_t *r, unsigned what)
{
    js_vm_t *vm = r->vm;
    for (;;) {
        val_t open = r->r->open, html = js_child(vm, r->r->top, A_html), v;
        unsigned tag = node_tag(vm, open), child = tag == A_html ? what : A_html;
        if (tag == A_head && what == A_head)
            return open;
        if (tag == A_head && what == A_body) {
            r->r->open = html ? html : r->r->top;
            continue;
        }
        if (tag != A_n_document && (tag != A_html || what == A_html))
            return what == A_html || !html ? html : js_child(vm, html, what);
        if (child == A_body && !js_child(vm, open, A_head))
            child = A_head;
        if (!(v = js_child(vm, open, child))) {
            if (!(v = js_node(vm, NAME(child))))
                return V_NONE;
            js_link(vm, open, v, V_NONE);
        }
        if (child == A_head && what == A_body)
            continue;
        r->r->open = v;
        if (child == what)
            return v;
    }
}

/* Whether what comes has no body or head around it yet. */
static bool is_outside(const read_t *r)
{
    unsigned tag = node_tag(r->vm, r->r->open);
    return r->page && (tag == A_n_document || tag == A_html || tag == A_head);
}

/* The open text becomes a node. */
static bool end_text(read_t *r)
{
    js_vm_t *vm = r->vm;
    reader_t *s = r->r;
    if (r->text) {
        uint32_t i = 0;
        bool line = false;
        for (; i < r->size && js_is_space(r->text[i]); i++)
            line |= r->text[i] == '\n';
        val_t v = i == r->size && (line || is_outside(r)) ? s->open : V_NONE;
        while (v && node_tag(vm, v) != A_pre)
            v = js_parent(vm, v);
        if (i < r->size || v || !(line || is_outside(r)))
            s->wait = take(r, 0, 0, true);
        else if (!is_outside(r)) /* Between two tags it is only there for the eye. */
            s->wait = NAME('\n');
        drop(r);
    }
    if (!s->wait)
        return true;
    if (is_outside(r) && !part(r, A_body))
        return false;
    val_t node = js_text_node(vm, A_n_text, s->wait);
    if (node) {
        js_link(vm, s->open, node, V_NONE);
        s->wait = V_NONE;
    }
    return node;
}

/* A script can have taken an open element out of the page. What comes behind it goes in the body
 * then, or there is no page left for it. */
static void close_to(read_t *r, val_t node)
{
    val_t up = js_parent(r->vm, node);
    if (!up && (up = js_child(r->vm, r->r->top, A_html)))
        up = js_child(r->vm, up, A_body);
    if (up)
        r->r->open = up;
}

static bool start_tag(read_t *r, val_t name)
{
    js_vm_t *vm = r->vm;
    reader_t *s = r->r;
    unsigned id = name_id(name), kind;
    if (id == A_html || id == A_head || id == A_body) {
        s->element = r->page ? part(r, id) : V_NONE;
        return !vm->step;
    }
    kind = tag_kind(js_text(vm, name));
    if (is_outside(r) && !part(r, kind & IN_HEAD ? A_head : A_body))
        return false;
    val_t node = js_node(vm, name);
    if (!node)
        return false;
    uint32_t item = cell(vm, node)[NODE_TAG] >> TAG_ITEM;
    for (val_t v = s->open; v; v = js_parent(vm, v)) {
        uint32_t word = cell(vm, v)[NODE_TAG], other = word >> TAG_ITEM;
        unsigned tag = name_id(word);
        if ((kind & ENDS_P && tag == 'p') || (tag == 'a' && id == 'a') ||
            (item && (other ^ item) < 4 && other <= item))
            close_to(r, v);
        else if (word & (TAG_WALL | TAG_LIST))
            break;
    }
    js_link(vm, s->open, node, V_NONE);
    s->element = node;
    return true;
}

static void end_tag(read_t *r, val_t name)
{
    js_vm_t *vm = r->vm;
    unsigned id = name_id(name);
    js_text_t t = js_text(vm, name);
    bool through = tag_kind(t) & IS_WALL || js_look_up(items, t) > IN_TABLE;
    for (val_t v = id == A_html || id == A_body ? V_NONE : r->r->open; v; v = js_parent(vm, v)) {
        uint32_t word = cell(vm, v)[NODE_TAG];
        if (name_id(word) == id) {
            close_to(r, v);
            return;
        }
        if (word & TAG_WALL && id != A_template && (!through || name_id(word) == A_table))
            return;
    }
}

/* A part of the page, for what the block does not hold. */
static val_t piece(js_vm_t *vm, int32_t from, int32_t size)
{
    uint32_t *pair = js_cell(vm, C_PAIR, PAIR_WORDS - 1);
    if (!pair)
        return V_NONE;
    pair[PAIR_GET] = from_int(from);
    pair[PAIR_SET] = from_int(size);
    return from_cell(vm, pair);
}

static val_t value(js_vm_t *vm, val_t name, const char *p, uint32_t n)
{
    if (n && *p == LEFT_VALUE) {
        int32_t place[2];
        memcpy(place, p + 1, sizeof place);
        return piece(vm, place[0], place[1]);
    }
    char *copy = js_bytes(vm, C_STRING, n), *const end = vm->free;
    if (!copy)
        return V_NONE;
    char *text = copy + 4;
    memcpy(text, p, n);
    n = unescape(vm, text, n);
    if (name != NAME(A_class) && name != NAME(A_type))
        return js_cut(vm, (uint32_t *)(void *)copy, text, n);
    /* These come again and again, so there is one of each. */
    val_t v = js_intern(vm, text, n, ~0u, 0);
    if (vm->free == end)
        vm->free = copy;
    return v;
}

/* Reads the tag that is the open text. When there is no room it stays, and is read again. What is
 * there already is left alone then. */
static bool tag_done(read_t *r)
{
    js_vm_t *vm = r->vm;
    reader_t *s = r->r;
    const char *p = r->text, *name = p, *const end = p + r->size;
    keep_text(r);
    if (!s->element) {
        bool close = *p == '/';
        name += close;
        while (++p < end && !js_is_space(*p) && *p != '/')
            ;
        val_t tag = js_lower_name(vm, name, (uint32_t)(p - name));
        if (!tag)
            return false;
        if (close && p > name)
            end_tag(r, tag);
        else if (!close && !start_tag(r, tag))
            return false;
        if (!s->element)
            goto over;
    } else
        while (!js_is_space(*p) && *p != '/' && p < end)
            p++;
    for (;;) {
        const char *from = "";
        uint32_t n = 0;
        while (p < end && (js_is_space(*p) || *p == '/'))
            p++;
        if (p == end)
            break;
        name = p;
        while (++p < end && !js_is_space(*p) && *p != '/' && *p != '=')
            ;
        val_t key = js_lower_name(vm, name, (uint32_t)(p - name));
        if (!key)
            return false;
        while (p < end && js_is_space(*p))
            p++;
        if (p < end && *p == '=') {
            while (++p < end && js_is_space(*p))
                ;
            char quote = p < end && (*p == '"' || *p == '\'') ? *p++ : 0;
            from = p;
            if (quote && p < end && *p == LEFT_VALUE)
                p += 9;
            while (p < end && (quote ? *p != quote : !js_is_space(*p)))
                p++;
            n = (uint32_t)(p - from);
            p += quote && p < end;
        }
        if (js_attribute(vm, s->element, key)) /* The first one counts. */
            continue;
        val_t v = value(vm, key, from, n);
        if (!v || !js_set_attribute(vm, s->element, key, v))
            return false;
    }
    val_t v = s->element;
    unsigned id = node_tag(vm, v), kind = tag_kind(js_text(vm, NAME(id)));
    if (kind & IS_RAW && !(id == A_svg && end[-1] == '/')) {
        const val_t *type = js_attribute(vm, v, NAME(A_type));
        if (id == A_script &&
            !js_queue(vm, v, s->top == vm->root[ROOT_DOCUMENT] ? QUEUE_PAGE : QUEUE_NEVER))
            return false;
        r->from = vm->host->copy && id != A_title && id != A_textarea &&
                          (id != A_script || (type && *type == NAME(A_ld_json)))
                      ? r->at + 1
                      : -1;
        r->how = RAW;
        s->text = V_NONE;
        return true;
    }
    uint32_t depth = 0;
    for (val_t up = s->open; up; up = js_parent(vm, up))
        depth++;
    if (!(kind & (IS_VOID | IS_RAW)) && id != A_html && id != A_head && id != A_body &&
        depth < MOST_DEPTH) {
        s->open = id == A_template ? js_first(vm, v) : v;
    }
over:
    s->element = s->text = V_NONE;
    r->how = TEXT;
    return true;
}

/* The text of a script, a style and the like is over but for its last bytes. */
static void raw_done(read_t *r, uint32_t more)
{
    js_vm_t *vm = r->vm;
    val_t v = r->r->element, text;
    unsigned id = node_tag(vm, v);
    if (r->size > more) {
        if (r->how & R_LEFT) {
            drop(r);
            text = piece(vm, r->from, r->at - (int32_t)more - r->from);
        } else
            text = take(r, 0, more, id == A_title || id == A_textarea);
        js_link(vm, v, js_text_node(vm, A_n_text, text), V_NONE);
    }
    drop(r);
    r->r->element = V_NONE;
    r->stops = id == A_script && js_holds_up(vm, v);
}

/* Whether the text ends with these two. */
static bool ends_with(const read_t *r, const char *sign, js_text_t t)
{
    uint32_t n = (uint32_t)strlen(sign);
    if (r->size < n + t.n)
        return false;
    const char *p = r->text + r->size - t.n;
    for (uint32_t i = 0; i < t.n; i++)
        if ((p[i] | 32) != t.p[i])
            return false;
    return !memcmp(p - n, sign, n);
}

/* Takes one byte. False with STEP_ROOM: then the same byte comes again, and finds what of its work
 * was done. */
static bool take_byte(read_t *r, char c)
{
    js_vm_t *vm = r->vm;
    reader_t *s = r->r;
    for (;;)
        switch (r->how & 0xff) {
        case TEXT:
            if (c == '<')
                r->how = LESS;
            else
                add(r, c);
            return true;
        case LESS: {
            bool tag = is_letter(c) || c == '/';
            if (!tag && c != '!' && c != '?') {
                add(r, '<');
                r->how = TEXT;
                continue;
            }
            if (!end_text(r))
                return false;
            r->how = tag ? TAG : REMARK;
            add(r, c);
            return true;
        }
        case TAG: {
            char quote = (char)(r->how >> 8);
            if (!quote && c == '>')
                return tag_done(r);
            if (!quote && (c == '"' || c == '\'')) {
                uint32_t i = r->size;
                while (i && js_is_space(r->text[i - 1]))
                    i--;
                if (i && r->text[i - 1] == '=') {
                    r->how = TAG | (uint32_t)c << 8;
                    r->from = vm->host->copy ? r->at : -1;
                }
            } else if (quote && c == quote) {
                if (r->how & R_LEFT) {
                    int32_t place[2] = {r->from, r->at + 1 - r->from};
                    add(r, LEFT_VALUE);
                    memcpy(r->text + r->size, place, sizeof place);
                    r->size += sizeof place;
                }
                r->how = TAG;
            } else if (r->how & R_LEFT)
                return true;
            else if (quote && r->from >= 0 && r->at - r->from > LONG_VALUE) {
                r->how |= R_LEFT;
                r->size -= LONG_VALUE;
                return true;
            }
            add(r, c == LEFT_VALUE ? ' ' : c);
            return true;
        }
        case RAW: {
            unsigned id = node_tag(vm, s->element);
            js_text_t t = js_text(vm, NAME(id));
            if (js_is_space(c) || c == '/' || c == '>') {
                if (ends_with(r, "</", t)) {
                    if (r->how < R_INSIDE) {
                        raw_done(r, t.n + 2);
                        r->how = TAG; /* an end whose name is not needed any more */
                        add(r, '/');
                        continue;
                    }
                    r->how -= R_INSIDE;
                } else if (id == A_svg && ends_with(r, "<", t))
                    r->how += R_INSIDE;
            }
            add(r, c);
            if (r->from >= 0 && r->size > LONG_TEXT + TAIL) {
                r->how |= R_LEFT;
                memcpy(r->text, r->text + r->size - TAIL, TAIL);
                r->size = TAIL;
            }
            return true;
        }
        default: { /* <!-- -->, <!DOCTYPE> or <?xml?> */
            bool remark = r->size > 2 && !memcmp(r->text, "!--", 3);
            if (c == '>' && (!remark || !memcmp(r->text + r->size - 2, "--", 2))) {
                if (remark && r->size > 5 && !(r->how & R_LEFT))
                    js_link(vm, s->open, js_text_node(vm, A_n_comment, take(r, 3, 2, false)),
                            V_NONE);
                else if ((r->text[1] | 32) == 'd' && r->page)
                    cell(vm, vm->root[ROOT_DOCUMENT])[NODE_TAG] |= NODE_STARTED;
                drop(r);
                r->how = TEXT;
                return true;
            }
            if (r->size == LONG_REMARK) { /* Only its end is of interest then. */
                r->how |= R_LEFT;
                r->text[--r->size - 1] = r->text[LONG_REMARK - 1];
            }
            add(r, c);
            return true;
        }
        }
}

static read_t begin_read(js_vm_t *vm, val_t reader)
{
    reader_t *s = (reader_t *)(void *)cell(vm, reader);
    return (read_t){.vm = vm,
                    .r = s,
                    .how = (uint32_t)to_int(s->how),
                    .from = to_int(s->from),
                    .at = to_int(s->at),
                    .page = node_tag(vm, s->top) == A_n_document};
}

/* Reads some bytes and returns how many, less than there are with STEP_ROOM or when a script comes
 * first. `counts`: they are of the page itself. */
static uint32_t feed(js_vm_t *vm, val_t reader, const char *p, uint32_t n, bool counts, bool *stops)
{
    read_t r = begin_read(vm, reader);
    uint32_t i = 0;
    if (!open_text(&r))
        return 0;
    for (; i < n && !r.stops; i++, r.at += counts) {
        if (!js_room(vm, r.size + BYTE_ROOM) || !take_byte(&r, p[i]))
            break;
        if (!counts)
            r.from = -1;
    }
    keep_text(&r);
    r.r->how = from_int((int32_t)r.how);
    r.r->from = from_int(r.from);
    r.r->at = from_int(r.at);
    *stops = r.stops;
    return i;
}

val_t js_reader(js_vm_t *vm, val_t open)
{
    uint32_t *p = js_cell(vm, C_VALUES, READER_WORDS);
    if (!p)
        return V_NONE;
    reader_t *s = (reader_t *)(void *)p;
    s->top = s->open = open;
    s->how = s->at = s->from = from_int(0);
    return from_cell(vm, p);
}

bool js_read_over(js_vm_t *vm, val_t reader)
{
    read_t r = begin_read(vm, reader);
    unsigned state = r.how & 0xff;
    if (!open_text(&r))
        return false;
    if (!js_room(vm, r.size + BYTE_ROOM)) {
        keep_text(&r);
        return false;
    }
    if (state == RAW)
        raw_done(&r, 0);
    else if (state > LESS)
        drop(&r);
    r.r->how = from_int(TEXT);
    return end_text(&r) && (!r.page || part(&r, A_body) || !vm->step);
}

uint32_t js_read_text(js_vm_t *vm, val_t reader, const char *p, uint32_t n)
{
    bool stops = false;
    uint32_t i = 0;
    while (i < n && !vm->step) /* A script in it has to wait until the one that runs is over. */
        i += feed(vm, reader, p + i, n - i, false, &stops);
    return i;
}

js_state_t js_read(js_vm_t *vm, const char **html, const char *end)
{
    bool stops = false;
    vm->step = STEP_ON;
    while (*html < end && !stops) {
        uint32_t n = feed(vm, vm->root[ROOT_READER], *html, (uint32_t)(end - *html), true, &stops);
        *html += n;
        vm->turn += n != 0; /* As js_make_room() counts how often the same does not work. */
        if (vm->step && (vm->step != STEP_ROOM || !js_make_room(vm)))
            return JS_DEAD;
    }
    return stops ? JS_PAUSED : JS_RAN;
}

/* --- The writer --- */

/* Where the HTML goes: to the host, to `to`, or nowhere when it is only counted. */
typedef struct {
    js_vm_t *vm;
    char *to;
    uint32_t size;
    bool host, failed;
} sink_t;

static void say(sink_t *s, const char *p, uint32_t n)
{
    js_vm_t *vm = s->vm;
    if (s->host)
        s->failed = s->failed || (n && !vm->host->write(vm->of_host, p, n));
    else if (s->to)
        memcpy(s->to + s->size, p, n);
    s->size += n;
}

static void say_name(sink_t *s, const char *before, val_t name, const char *behind)
{
    js_text_t t = js_text(s->vm, NAME(name_id(name)));
    say(s, before, (uint32_t)strlen(before));
    say(s, t.p, t.n);
    say(s, behind, (uint32_t)strlen(behind));
}

/* A text, or the value of an attribute, or with `raw` a text as it is. */
static void say_text(sink_t *s, val_t v, bool value, bool raw)
{
    js_vm_t *vm = s->vm;
    if (is_kind(vm, v, C_PAIR)) { /* A value has its quotes there. */
        const uint32_t *pair = cell(vm, v);
        if (s->host)
            s->failed = s->failed || !vm->host->copy(vm->of_host, (uint32_t)to_int(pair[PAIR_GET]),
                                                     (uint32_t)to_int(pair[PAIR_SET]));
        else if (value)
            say(s, "\"\"", 2);
        return;
    }
    js_text_t t = js_text(vm, v);
    const char *from = t.p, *p = from, *const end = p + t.n;
    if (value)
        say(s, "\"", 1);
    while (p < end && !raw) {
        const char *to = *p == '&'            ? "&amp;"
                         : *p == '"' && value ? "&quot;"
                         : value              ? NULL
                         : *p == '<'          ? "&lt;"
                         : *p == '>'          ? "&gt;"
                                              : NULL;
        uint32_t n = 1;
        if (*p == '\xc2' && end - p > 1 && p[1] == '\xa0') {
            to = "&nbsp;";
            n = 2;
        }
        if (to) {
            say(s, from, (uint32_t)(p - from));
            say(s, to, (uint32_t)strlen(to));
            from = p + n;
        }
        p += n;
    }
    say(s, from, (uint32_t)(end - from));
    if (value)
        say(s, "\"", 1);
}

static bool is_left_out(const js_vm_t *vm, val_t node)
{
    unsigned tag = node_tag(vm, node);
    return tag == A_script || tag == A_noscript;
}

static void write_tree(sink_t *s, val_t top, bool whole, bool scripts)
{
    js_vm_t *vm = s->vm;
    for (val_t v = top, next;; v = next) {
        const uint32_t *p = cell(vm, v);
        unsigned tag = node_tag(vm, v);
        next = V_NONE;
        if (tag == A_n_text) {
            val_t in = p[NODE_PARENT];
            unsigned name = in ? node_tag(vm, in) : 0;
            say_text(s, *js_text_place(vm, v), false,
                     in && name != A_title && name != A_textarea && js_is_raw(vm, in));
        } else if (tag == A_n_comment) {
            say(s, "<!--", 4);
            say_text(s, *js_text_place(vm, v), false, true);
            say(s, "-->", 3);
        } else if (scripts || !is_left_out(vm, v)) {
            if (is_element_tag(tag) && (whole || v != top)) {
                say_name(s, "<", p[NODE_TAG], "");
                const val_t *at = props_of(p) ? cell(vm, p[O_PROPS]) + 1 : NULL;
                for (uint32_t i = 0; i < props_of(p); i++, at += 2)
                    if (*at & V_ATTRIBUTE && at[1]) {
                        say_name(s, " ", *at, "=");
                        say_text(s, at[1], true, false);
                    }
                say(s, ">", 1);
            }
            next = js_first(vm, v);
        }
        while (!next) { /* Up to where something follows */
            uint32_t word = cell(vm, v)[NODE_TAG];
            if (is_element_tag(name_id(word)) && !(word & TAG_VOID) && (whole || v != top) &&
                (scripts || !is_left_out(vm, v)))
                say_name(s, "</", word, ">");
            if (v == top)
                return;
            next = js_next(vm, v);
            v = js_parent(vm, v);
        }
    }
}

bool js_write(js_vm_t *vm, bool scripts)
{
    sink_t s = {.vm = vm, .host = true};
    val_t document = vm->root[ROOT_DOCUMENT];
    if (cell(vm, document)[NODE_TAG] & NODE_STARTED)
        say(&s, "<!DOCTYPE html>", 15);
    write_tree(&s, document, true, scripts);
    return !s.failed;
}

/* The string that a sink counts first and then gets. */
static uint32_t *string_for(sink_t *s)
{
    uint32_t *p = js_bytes(s->vm, C_STRING, s->size);
    s->to = p ? (char *)(p + 1) : NULL;
    s->vm->charge += (int32_t)(s->size / 64);
    s->size = 0;
    return p;
}

val_t js_html(js_vm_t *vm, val_t node, bool whole)
{
    sink_t s = {.vm = vm};
    write_tree(&s, node, whole, true);
    uint32_t n = s.size, *p = string_for(&s);
    if (!p)
        return V_NONE;
    write_tree(&s, node, whole, true);
    return js_cut(vm, p, s.to, n);
}

val_t js_content(js_vm_t *vm, val_t node)
{
    sink_t s = {.vm = vm};
    if (!js_has_children(vm, node))
        return js_piece(vm, *js_text_place(vm, node));
    for (uint32_t *p = NULL, n = 0;;) {
        for (val_t v = node; v;) {
            unsigned tag = node_tag(vm, v);
            vm->charge += !(++n & 15);
            if (tag == A_n_text)
                say_text(&s, js_piece(vm, *js_text_place(vm, v)), false, true);
            v = js_following(vm, node, v, tag != A_svg && (v == node || tag != A_n_fragment));
        }
        if (p)
            return js_cut(vm, p, s.to, s.size);
        if (!(p = string_for(&s)))
            return V_NONE;
    }
}

val_t js_element(const js_vm_t *vm, uint32_t n)
{
    val_t page = vm->root[ROOT_DOCUMENT], v = page;
    for (; v; v = js_following(vm, page, v, !is_left_out(vm, v)))
        if (is_element(vm, v) && !is_left_out(vm, v) && !n--)
            break;
    return v;
}

uint32_t js_number_of(const js_vm_t *vm, val_t node)
{
    val_t page = vm->root[ROOT_DOCUMENT], v = page;
    uint32_t n = 0;
    for (; v && v != node; v = js_following(vm, page, v, !is_left_out(vm, v)))
        n += is_element(vm, v) && !is_left_out(vm, v);
    return v ? n : ~0u;
}
