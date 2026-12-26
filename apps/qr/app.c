/* QR codes to hold up to a phone: links, Wi-Fi networks, contacts and plain text. Each code is one
 * saved value, and the code on the screen changes with every key. */
#include <string.h>

#include "sumios.h"
#include "../common/russian.h"
#include "qr.h"
#include "text.h"

enum {
    SLOTS = 16,
    LABEL = 48,
    MAIN_MAX = 400, /* Bytes of the main field; the rest are short. */
    PAYLOAD_MAX = 408,
    RECORD_MAX = 4 + 401 + 64 + 32 + 64,
    PLACE = 6,  /* Bytes of place_t, in front of the code being edited. */
    FORMAT = 1, /* The first byte of every saved value. */
    LINES_MAX = 64,
    ROWS = 4,
    TOP = 52,     /* Baseline of the first line of text. */
    BOTTOM = 106, /* Of the last one above the hint. */
    WIDEST = 130, /* The code at version 12, 2 px per module. */
};

enum { LIST, EDIT, SHOW, FULL };
enum { LINK, WIFI, CONTACT, PLAIN };
enum { MAIN, PASSWORD, PHONE, EMAIL };
enum { ALL = 1, LEFT = 2, CODE = 4 };

typedef struct {
    uint8_t kind;
    bool chosen; /* Tab picked the kind. Until then it follows what was typed. */
    uint16_t order;
    char main[MAIN_MAX + 1], password[64], phone[32], email[64];
} code_t;

typedef struct {
    uint8_t slot, kind;
    uint16_t order;
    char label[LABEL];
} entry_t;

typedef struct {
    uint8_t field;
    uint16_t start, end;
    int16_t baseline;
} line_t;

typedef struct {
    entry_t entries[SLOTS];
    uint8_t count, selected, first;
    uint8_t screen, field, dirty;
    int8_t slot; /* Of the code on the screen, -1 while it is new. */
    bool asking, failed;
    bool yes;        /* Delete is chosen in the question. */
    uint16_t excess; /* Characters too many, 0 when the code fits. */
    uint32_t shown;  /* What the code on the screen was made from. */
    code_t code;
    int16_t left; /* Where the code on the screen starts. */
    uint8_t record[PLACE + RECORD_MAX];
    char payload[PAYLOAD_MAX];
    qr_t qr;
} app_t;

static const uint8_t roles[4][3] = {{MAIN}, {MAIN, PASSWORD}, {MAIN, PHONE, EMAIL}, {MAIN}};
static const uint8_t role_count[4] = {1, 2, 3, 1};
static const text_t kind_names[4] = {TEXT_LINK, TEXT_WIFI, TEXT_CONTACT, TEXT_TEXT};
static const text_t hints[4][3] = {{TEXT_ADDRESS},
                                   {TEXT_NETWORK, TEXT_PASSWORD},
                                   {TEXT_NAME, TEXT_PHONE, TEXT_EMAIL},
                                   {TEXT_TEXT}};

static const uint32_t black = 0x000000, white = 0xFFFFFF, body = 0x3A3A3A, quiet = 0x6A6A6A,
                      pale = 0xC9C9C9;

static const char *say(text_t id)
{
    return text_in(os_language(), id);
}

/* --- Fields --- */

static char *field(code_t *c, int role, size_t *size)
{
    char *fields[4] = {c->main, c->password, c->phone, c->email};
    size_t sizes[4] = {sizeof c->main, sizeof c->password, sizeof c->phone, sizeof c->email};
    *size = sizes[role];
    return fields[role];
}

static int role_of(const app_t *a, int i)
{
    return roles[a->code.kind][i];
}

static bool has_scheme(const char *t)
{
    const char *p = t;
    while ((*p | 32) >= 'a' && (*p | 32) <= 'z')
        p++;
    return p > t && !strncmp(p, "://", 3);
}

/* No spaces, and a dot followed by a letter, as in a domain. */
static bool looks_like_link(const char *t)
{
    if (!*t || strchr(t, ' '))
        return false;
    if (has_scheme(t))
        return true;
    for (const char *dot = strchr(t, '.'); dot; dot = strchr(dot + 1, '.'))
        if (((dot[1] | 32) >= 'a' && (dot[1] | 32) <= 'z') || !strncmp(dot, ".рф", 5))
            return true;
    return false;
}

static void guess_kind(code_t *c)
{
    if (!c->chosen)
        c->kind = looks_like_link(c->main) ? LINK : PLAIN;
}

/* --- What the code says --- */

typedef struct {
    char *out;
    size_t size, length;
} sink_t;

static void put(sink_t *s, char c)
{
    if (s->length < s->size)
        s->out[s->length] = c;
    s->length++;
}

/* Adds `t` with a backslash before each character in `special`. */
static void add(sink_t *s, const char *t, const char *special)
{
    for (; *t; t++) {
        if (special && strchr(special, *t))
            put(s, '\\');
        put(s, *t);
    }
}

/* vCard 3.0 wants the family name first: "Jan Nowak" is "Nowak;Jan". */
static void add_name(sink_t *s, char *name)
{
    char *space = strrchr(name, ' ');
    if (!space) {
        add(s, name, "\\;,");
        return;
    }
    *space = 0;
    add(s, space + 1, "\\;,");
    add(s, ";", NULL);
    add(s, name, "\\;,");
    *space = ' ';
}

/* The text of the code. Returns its length, which may be more than fits in the payload. */
static size_t payload(code_t *c, char *out, size_t size)
{
    sink_t s = {out, size, 0};
    if (c->kind == LINK) {
        if (!has_scheme(c->main))
            add(&s, "https://", NULL);
        add(&s, c->main, NULL);
    } else if (c->kind == WIFI) {
        add(&s, *c->password ? "WIFI:T:WPA;S:" : "WIFI:T:nopass;S:", NULL);
        add(&s, c->main, "\\;,\":");
        if (*c->password) {
            add(&s, ";P:", NULL);
            add(&s, c->password, "\\;,\":");
        }
        add(&s, ";;", NULL);
    } else if (c->kind == CONTACT) {
        add(&s, "BEGIN:VCARD\nVERSION:3.0\nN:", NULL);
        add_name(&s, c->main);
        add(&s, "\nFN:", NULL);
        add(&s, c->main, "\\;,");
        if (*c->phone) {
            add(&s, "\nTEL:", NULL);
            add(&s, c->phone, "\\;,");
        }
        if (*c->email) {
            add(&s, "\nEMAIL:", NULL);
            add(&s, c->email, "\\;,");
        }
        add(&s, "\nEND:VCARD", NULL);
    } else {
        add(&s, c->main, NULL);
    }
    return s.length;
}

static int pixels_per_module(int version)
{
    int size = 17 + 4 * version;
    return size <= 29 ? 4 : size <= 41 ? 3 : 2;
}

/* The smallest version at M, or at L when that gives larger modules. 0 when nothing fits. */
static int choose(const char *text, size_t length, int *level)
{
    int found[2] = {0, 0};
    for (int l = QR_L; l <= QR_M; l++)
        for (int v = 1; v <= QR_VERSION_MAX && !found[l] && length < PAYLOAD_MAX; v++)
            if (qr_bits(text, length, v) <= qr_room(v, l))
                found[l] = v;
    bool low = found[QR_L] &&
               (!found[QR_M] || pixels_per_module(found[QR_L]) > pixels_per_module(found[QR_M]));
    *level = low ? QR_L : QR_M;
    return found[*level];
}

static bool fits(app_t *a)
{
    int level;
    size_t n = payload(&a->code, a->payload, sizeof a->payload);
    return choose(a->payload, n, &level);
}

static size_t characters(const char *t)
{
    size_t n = 0;
    for (; *t; t++)
        n += (*t & 0xC0) != 0x80;
    return n;
}

/* Where the main field ends without its last `k` characters. */
static size_t without_last(const char *t, size_t k)
{
    size_t end = strlen(t);
    for (; k && end; k--)
        while (end && (t[--end] & 0xC0) == 0x80)
            ;
    return end;
}

/* How many characters of the main field have to go: the fewest for which the code fits. */
static uint16_t count_excess(app_t *a)
{
    char *main = a->code.main;
    size_t low = 1, high = characters(main);
    while (low < high) {
        size_t middle = (low + high) / 2, end = without_last(main, middle);
        char kept = main[end];
        main[end] = 0;
        bool ok = fits(a);
        main[end] = kept;
        if (ok)
            high = middle;
        else
            low = middle + 1;
    }
    return (uint16_t)high;
}

static uint32_t hash(const char *t, size_t n, uint32_t h)
{
    for (size_t i = 0; i < n; i++)
        h = (h ^ (uint8_t)t[i]) * 16777619u;
    return h;
}

static void encode(app_t *a)
{
    int level;
    guess_kind(&a->code);
    size_t n = payload(&a->code, a->payload, sizeof a->payload);
    int version = choose(a->payload, n, &level);
    uint32_t sign = hash(a->payload, n < PAYLOAD_MAX ? n : PAYLOAD_MAX, 2166136261u) ^ (uint32_t)n;
    if (sign == a->shown && !(a->dirty & ALL))
        return;
    a->shown = sign;
    a->dirty |= CODE;
    a->excess = 0;
    a->qr.size = 0;
    if (!*a->code.main)
        return;
    if (version)
        qr_encode(&a->qr, a->payload, n, version, level, -1);
    else
        a->excess = count_excess(a);
}

/* --- Saving --- */

/* "ca" to "cp". */
static void slot_name(int slot, char name[3])
{
    name[0] = 'c';
    name[1] = (char)('a' + slot);
    name[2] = 0;
}

static size_t pack(const code_t *c, uint8_t *out)
{
    const char *parts[4] = {c->main, c->kind == WIFI ? c->password : "",
                            c->kind == CONTACT ? c->phone : "", c->kind == CONTACT ? c->email : ""};
    size_t n = 4;
    out[0] = FORMAT;
    out[1] = c->kind;
    memcpy(out + 2, &c->order, 2);
    for (int i = 0; i < 4; i++) {
        size_t length = strlen(parts[i]) + 1;
        memcpy(out + n, parts[i], length);
        n += length;
    }
    return n;
}

/* False for anything that is not a whole record. */
static bool unpack(const uint8_t *in, size_t size, code_t *c)
{
    if (size < 8 || size > RECORD_MAX || in[0] != FORMAT || in[1] > PLAIN)
        return false;
    memset(c, 0, sizeof *c);
    c->kind = in[1];
    c->chosen = true;
    memcpy(&c->order, in + 2, 2);
    size_t at = 4;
    for (int role = MAIN; role <= EMAIL; role++) {
        size_t room;
        char *to = field(c, role, &room);
        const uint8_t *end = memchr(in + at, 0, size - at);
        if (!end || (size_t)(end - in - at) >= room)
            return false;
        memcpy(to, in + at, (size_t)(end - in - at) + 1);
        at = (size_t)(end - in) + 1;
        if (at == size && role != EMAIL)
            return false;
    }
    return at == size;
}

static bool load_code(app_t *a, int slot, code_t *c)
{
    char name[3];
    slot_name(slot, name);
    size_t size = os_load(name, a->record, sizeof a->record);
    return unpack(a->record, size, c) && *c->main;
}

static void set_label(entry_t *e, const code_t *c)
{
    size_t n = strlen(c->main) < LABEL - 1 ? strlen(c->main) : LABEL - 1;
    while (n && (c->main[n] & 0xC0) == 0x80)
        n--;
    memcpy(e->label, c->main, n);
    e->label[n] = 0;
    e->kind = c->kind;
    e->order = c->order;
}

static void sort(app_t *a)
{
    for (int i = 1; i < a->count; i++)
        for (int k = i; k > 0 && a->entries[k - 1].order > a->entries[k].order; k--) {
            entry_t e = a->entries[k];
            a->entries[k] = a->entries[k - 1];
            a->entries[k - 1] = e;
        }
}

/* Every slot is read; one that is broken counts as free. */
static void load_list(app_t *a)
{
    code_t c;
    a->count = 0;
    for (int slot = 0; slot < SLOTS; slot++) {
        if (!load_code(a, slot, &c))
            continue;
        entry_t *e = &a->entries[a->count++];
        e->slot = (uint8_t)slot;
        set_label(e, &c);
    }
    sort(a);
}

static int find_entry(const app_t *a, int slot)
{
    for (int i = 0; i < a->count; i++)
        if (a->entries[i].slot == slot)
            return i;
    return -1;
}

static int free_slot(const app_t *a)
{
    for (int slot = 0; slot < SLOTS; slot++)
        if (find_entry(a, slot) < 0)
            return slot;
    return -1;
}

static bool save_code(app_t *a)
{
    code_t *c = &a->code;
    int slot = a->slot >= 0 ? a->slot : free_slot(a);
    char name[3];
    if (slot < 0)
        return false;
    if (a->slot < 0) {
        c->order = 0;
        for (int i = 0; i < a->count; i++)
            if (a->entries[i].order >= c->order)
                c->order = a->entries[i].order + 1;
    }
    slot_name(slot, name);
    if (!os_save(name, a->record, pack(c, a->record)))
        return false;
    int i = find_entry(a, slot);
    if (i < 0) {
        i = a->count++;
        a->entries[i].slot = (uint8_t)slot;
    }
    set_label(&a->entries[i], c);
    a->slot = (int8_t)slot;
    a->selected = (uint8_t)i;
    return true;
}

static void delete_selected(app_t *a)
{
    char name[3];
    slot_name(a->entries[a->selected].slot, name);
    if (!os_save(name, "", 0))
        return;
    a->count--;
    memmove(&a->entries[a->selected], &a->entries[a->selected + 1],
            (a->count - a->selected) * sizeof *a->entries);
    if (a->selected && a->selected == a->count)
        a->selected--;
}

/* --- Screens --- */

static void go(app_t *a, int screen)
{
    a->screen = (uint8_t)screen;
    a->dirty = ALL;
    a->failed = a->asking = false;
    if (screen == LIST)
        list_typing();
    else
        os_typing(screen == EDIT);
    if (screen == EDIT || screen == SHOW)
        encode(a);
}

static void start_new(app_t *a)
{
    memset(&a->code, 0, sizeof a->code);
    a->code.kind = PLAIN;
    a->slot = -1;
    a->field = 0;
    go(a, EDIT);
}

static bool show_entry(app_t *a)
{
    a->slot = (int8_t)a->entries[a->selected].slot;
    a->field = 0;
    if (!load_code(a, a->slot, &a->code))
        return false;
    go(a, SHOW);
    return true;
}

typedef struct {
    uint8_t version, screen, selected, field, chosen;
    int8_t slot;
} place_t;

static void open(void *app, int64_t now)
{
    app_t *a = app;
    place_t p = {0};
    (void)now;
    load_list(a);
    uint8_t *in = a->record;
    size_t size = os_load("place", in, sizeof a->record);
    bool ok = size >= sizeof p && size <= sizeof a->record;
    if (ok) {
        memcpy(&p, in, sizeof p);
        ok = p.version == FORMAT && p.screen <= SHOW && p.selected < SLOTS && p.field < 3 &&
             p.slot >= -1 && p.slot < SLOTS;
    }
    a->selected = ok && p.selected < a->count ? p.selected : 0;
    if (ok && p.screen == EDIT) {
        /* The record moves to the front of the buffer before it is read. */
        memmove(in, in + sizeof p, size - sizeof p);
        if (unpack(in, size - sizeof p, &a->code) && p.field < role_count[a->code.kind]) {
            a->code.chosen = p.chosen;
            a->slot = find_entry(a, p.slot) >= 0 ? p.slot : -1;
            a->field = p.field;
            go(a, EDIT);
            return;
        }
    }
    if (ok && p.screen == SHOW && find_entry(a, p.slot) >= 0) {
        a->selected = (uint8_t)find_entry(a, p.slot);
        if (show_entry(a))
            return;
    }
    if (a->count)
        go(a, LIST);
    else
        start_new(a);
}

static void close(void *app)
{
    app_t *a = app;
    place_t p = {FORMAT,         a->screen == FULL ? SHOW : a->screen,
                 a->selected,    a->field,
                 a->code.chosen, a->slot};
    size_t size = sizeof p;
    memcpy(a->record, &p, sizeof p);
    if (a->screen == EDIT)
        size += pack(&a->code, a->record + size);
    os_save("place", a->record, size);
}

/* --- Keys --- */

static void type(app_t *a, const char *bytes, size_t n)
{
    size_t room;
    char *f = field(&a->code, role_of(a, a->field), &room);
    size_t length = strlen(f);
    if (length + n >= room)
        return;
    memcpy(f + length, bytes, n);
    f[length + n] = 0;
}

static void erase(app_t *a)
{
    size_t room;
    char *f = field(&a->code, role_of(a, a->field), &room);
    size_t end = without_last(f, 1);
    if (!*f && a->field)
        a->field--;
    f[end] = 0;
}

static void finish(app_t *a, int then)
{
    if (!*a->code.main)
        return;
    a->code.chosen = true;
    if (save_code(a)) {
        go(a, then);
    } else {
        a->failed = true;
        a->dirty |= LEFT;
    }
}

static bool edit_key(app_t *a, const os_key_t *k, const char *bytes, size_t n)
{
    int count = role_count[a->code.kind];
    switch (k->code) {
    case OS_KEY_ESC:
        /* A second Esc gives up a code that could not be saved. */
        if (*a->code.main && !a->failed) {
            finish(a, LIST);
        } else if (a->count) {
            go(a, LIST);
        } else {
            return false;
        }
        return true;
    case OS_KEY_ENTER:
        a->dirty |= LEFT;
        if (a->field + 1 < count)
            a->field++;
        else
            finish(a, SHOW);
        return true;
    case OS_KEY_TAB:
        a->code.kind = (a->code.kind + 1) % 4;
        a->code.chosen = true;
        a->field = 0;
        break;
    case OS_KEY_UP:
        a->field -= a->field > 0;
        break;
    case OS_KEY_DOWN:
        a->field += a->field + 1 < count;
        break;
    case OS_KEY_BACKSPACE:
        erase(a);
        break;
    default:
        if (n)
            type(a, bytes, n);
    }
    a->failed = false;
    a->dirty |= LEFT;
    encode(a);
    return true;
}

static bool list_key(app_t *a, const os_key_t *k, const char *bytes, size_t n)
{
    if (a->asking && (k->code == OS_KEY_LEFT || k->code == OS_KEY_RIGHT)) {
        a->yes = k->code == OS_KEY_RIGHT;
    } else if (a->asking) {
        a->asking = false;
        list_typing();
        if (k->code == OS_KEY_ENTER && a->yes)
            delete_selected(a);
        if (!a->count)
            start_new(a);
    } else if (k->code == OS_KEY_ESC) {
        return false;
    } else if (k->code == OS_KEY_UP) {
        a->selected -= a->selected > 0;
    } else if (k->code == OS_KEY_DOWN) {
        a->selected += a->selected + 1 < a->count;
    } else if (k->code == OS_KEY_ENTER) {
        show_entry(a);
    } else if (k->code == OS_KEY_BACKSPACE) {
        a->asking = true;
        a->yes = false;
        os_typing(false);
    } else if (n && a->count < SLOTS) {
        start_new(a);
        type(a, bytes, n);
        encode(a);
    }
    a->dirty |= ALL;
    return true;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    app_t *a = app;
    os_key_t meant = *k;
    if (a->screen == LIST && !a->asking)
        meant = list_key_of(k);
    k = &meant;
    char bytes[3];
    size_t n = os_key_text(k, bytes);
    (void)now;
    /* A key held down repeats only where that helps: typing, deleting, moving. */
    bool once = k->code == OS_KEY_ENTER || k->code == OS_KEY_ESC || k->code == OS_KEY_TAB ||
                (a->screen != EDIT && k->code != OS_KEY_UP && k->code != OS_KEY_DOWN);
    if (k->kind == OS_RELEASE || (k->kind == OS_REPEAT && once))
        return true;
    if (a->screen == LIST)
        return list_key(a, k, bytes, n);
    if (a->screen == EDIT)
        return edit_key(a, k, bytes, n);
    if (a->screen == FULL) {
        go(a, SHOW);
    } else if (k->code == OS_KEY_ESC || k->code == OS_KEY_ENTER) {
        go(a, LIST);
    } else if (k->code == ' ') {
        if (!a->excess)
            go(a, FULL);
    } else if (k->code == OS_KEY_TAB || k->code == OS_KEY_BACKSPACE || n) {
        a->field = 0;
        go(a, EDIT);
        return edit_key(a, k, bytes, n);
    }
    return true;
}

/* --- Drawing --- */

static gfx_ink_t ink(uint32_t rgb)
{
    return (gfx_ink_t){gfx_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb), 255};
}

static int text(gfx_surface_t *s, int x, int y, const char *t, size_t n, os_font_t font,
                uint32_t colour, gfx_align_t align, int width)
{
    gfx_style_t style = {os_font(font), align, 0, ink(colour)};
    return gfx_text_ellipsis(s, x, y, t, n, width, &style);
}

static void draw_code(gfx_surface_t *s, const qr_t *q, int left, int top, int px)
{
    for (int y = 0; y < q->size; y++)
        for (int x = 0; x < q->size;) {
            int run = 0;
            while (x + run < q->size && qr_dark(q, x + run, y))
                run++;
            if (run)
                gfx_rect(s, left + x * px, top + y * px, run * px, px, ink(black));
            x += run + !run;
        }
}

/* Keep and Delete at the right of the row, the chosen one on a white pill. Returns their width. */
static int choices(gfx_surface_t *s, int y, bool yes)
{
    const char *two[] = {say(TEXT_KEEP), say(TEXT_DELETE_IT)};
    int w[2], x;
    for (int i = 0; i < 2; i++)
        w[i] = gfx_text_width(os_font(OS_FONT_12_BOLD), two[i], strlen(two[i]), 0);
    x = 228 - w[0] - w[1] - 28;
    for (int i = 0; i < 2; i++) {
        if (i == yes)
            gfx_round(
                s,
                &(gfx_round_t){GFX_FX(x), GFX_FX(y - 12), GFX_FX(w[i] + 12), GFX_FX(16), GFX_FX(6)},
                ink(white));
        text(s, x + 6, y, two[i], strlen(two[i]), OS_FONT_12_BOLD, i == yes ? black : pale,
             GFX_LEFT, GFX_W);
        x += w[i] + 16;
    }
    return w[0] + w[1] + 28;
}

static void draw_row(const app_t *a, gfx_surface_t *s, int row)
{
    int i = a->first + row, y = 34 + 25 * row;
    const entry_t *e = &a->entries[i];
    bool on = i == a->selected;
    const char *name = e->label, *kind = say(kind_names[e->kind]);
    if (on) {
        gfx_round(s, &(gfx_round_t){GFX_FX(4), GFX_FX(y), GFX_FX(232), GFX_FX(24), GFX_FX(9)},
                  ink(black));
    }
    int w;
    if (on && a->asking) {
        name = say(TEXT_DELETE);
        w = choices(s, y + 17, a->yes);
    } else {
        w = gfx_text_width(os_font(OS_FONT_14), kind, strlen(kind), 0);
        text(s, 228, y + 17, kind, strlen(kind), OS_FONT_14, on ? pale : quiet, GFX_RIGHT, GFX_W);
    }
    text(s, 12, y + 17, name, strlen(name), on ? OS_FONT_15_BOLD : OS_FONT_15, on ? white : black,
         GFX_LEFT, 216 - w - 8);
}

static void draw_list(app_t *a, gfx_surface_t *s)
{
    const char *hint = say(a->count < SLOTS ? TEXT_TYPE_TO_ADD : TEXT_NO_ROOM);
    if (a->selected < a->first)
        a->first = a->selected;
    if (a->selected >= a->first + ROWS)
        a->first = (uint8_t)(a->selected - ROWS + 1);
    if (a->first && a->first + ROWS > a->count)
        a->first = (uint8_t)(a->count > ROWS ? a->count - ROWS : 0);
    gfx_clear(s, ink(white).value);
    text(s, 12, 25, say(TEXT_TITLE), strlen(say(TEXT_TITLE)), OS_FONT_19_BOLD, black, GFX_LEFT,
         GFX_W);
    text(s, 228, 25, hint, strlen(hint), OS_FONT_12, quiet, GFX_RIGHT, 140);
    for (int row = 0; row < ROWS && a->first + row < a->count; row++)
        draw_row(a, s, row);
}

static bool multi(const app_t *a)
{
    return role_count[a->code.kind] > 1;
}

static const gfx_font_t *font_of(const app_t *a, int field)
{
    return os_font(multi(a) && !field ? OS_FONT_15_BOLD : OS_FONT_14);
}

/* Where a line from `start` ends: after a space or before a slash that fits, else after the last
 * character that fits, and at least one character. */
static size_t wrap(const gfx_font_t *font, const char *t, size_t start, int width)
{
    size_t length = strlen(t + start);
    size_t fit = gfx_text_fit(font, t + start, length, 0, width);
    if (fit == length)
        return start + length;
    if (t[start + fit] == ' ')
        return start + fit + 1;
    for (size_t i = fit; i > 0; i--) {
        if (t[start + i - 1] == ' ')
            return start + i;
        if (t[start + i] == '/')
            return start + i;
    }
    if (fit)
        return start + fit;
    const char *p = t + start;
    gfx_utf8(&p, t + start + length);
    return (size_t)(p - t);
}

/* Lines of all fields, with baselines counted from the first. Empty fields take one line. */
static int layout(app_t *a, line_t *lines, int width)
{
    int count = 0, baseline = TOP;
    for (int i = 0; i < role_count[a->code.kind]; i++) {
        size_t room;
        const char *f = field(&a->code, role_of(a, i), &room);
        size_t start = 0, length = strlen(f);
        do {
            size_t end = wrap(font_of(a, i), f, start, width);
            if (count == LINES_MAX)
                return count;
            lines[count++] =
                (line_t){(uint8_t)i, (uint16_t)start, (uint16_t)end, (int16_t)baseline};
            baseline += multi(a) && i ? 17 : 18;
            start = end;
        } while (start < length);
    }
    return count;
}

static int code_left(const app_t *a)
{
    if (a->excess)
        return 228 - WIDEST;
    if (!a->qr.size)
        return 112;
    return 228 - a->qr.size * pixels_per_module(a->qr.version);
}

static void draw_left(app_t *a, gfx_surface_t *s)
{
    line_t lines[LINES_MAX];
    int right = code_left(a) - 12, width = right - 12;
    bool editing = a->screen == EDIT;
    int count = layout(a, lines, width), first = 0, cursor = count - 1;
    for (int i = 0; i < count; i++)
        if (lines[i].field <= a->field)
            cursor = i;
    while (editing && lines[cursor].baseline - lines[first].baseline + TOP > BOTTOM)
        first++;
    gfx_surface_clip(s, &(gfx_rect_t){0, 0, (int16_t)(right + 6), GFX_ROWS});
    gfx_clear(s, ink(white).value);
    const char *title = say(kind_names[a->code.kind]);
    text(s, 12, 26, title, strlen(title), OS_FONT_19_BOLD, black, GFX_LEFT, width);
    for (int i = first; i < count; i++) {
        const line_t *l = &lines[i];
        int y = l->baseline - lines[first].baseline + TOP, x = 12;
        if (y > BOTTOM)
            break;
        size_t room;
        const char *f = field(&a->code, role_of(a, l->field), &room);
        bool bold = multi(a) && !l->field;
        bool last = i + 1 < count && lines[i + 1].baseline - lines[first].baseline + TOP > BOTTOM;
        os_font_t font = bold ? OS_FONT_15_BOLD : OS_FONT_14;
        if (!*f) {
            text_t empty = editing ? hints[a->code.kind][l->field] : TEXT_NO_PASSWORD;
            const char *hint = say(empty);
            x = editing && i == cursor ? 16 : 12;
            text(s, x, y, hint, strlen(hint), font, quiet, GFX_LEFT, width + 12 - x);
        } else {
            /* Only the last line can be too wide; the others end where they fit, or in a space. */
            bool cut = last && !editing;
            size_t end = cut ? strlen(f) : l->end;
            x += text(s, 12, y, f + l->start, end - l->start, font, bold ? black : body, GFX_LEFT,
                      cut ? width : GFX_W);
        }
        if (editing && i == cursor)
            gfx_rect(s, *f ? x + 2 : 12, y - 13, 2, 16, ink(black));
    }
    if (editing) {
        const char *hint = say(a->failed ? TEXT_NOT_SAVED : TEXT_TAB_KIND);
        text(s, 12, 124, hint, strlen(hint), OS_FONT_12, quiet, GFX_LEFT, width);
    }
    gfx_surface_clip(s, NULL);
}

static void draw_excess(app_t *a, gfx_surface_t *s)
{
    char line[48];
    int middle = 228 - WIDEST / 2;
    text_too_long(os_language(), line, sizeof line, a->excess);
    text(s, middle, 64, line, strlen(line), OS_FONT_15_BOLD, black, GFX_CENTER, WIDEST);
    text(s, middle, 82, say(TEXT_TOO_MANY), strlen(say(TEXT_TOO_MANY)), OS_FONT_14, quiet,
         GFX_CENTER, WIDEST);
}

static void draw_right(app_t *a, gfx_surface_t *s)
{
    int left = code_left(a);
    gfx_surface_clip(s,
                     &(gfx_rect_t){(int16_t)(left - 6), 0, (int16_t)(GFX_W - left + 6), GFX_ROWS});
    gfx_clear(s, ink(white).value);
    if (a->excess) {
        draw_excess(a, s);
    } else if (a->qr.size) {
        int px = pixels_per_module(a->qr.version);
        draw_code(s, &a->qr, left, (GFX_H - a->qr.size * px) / 2, px);
    }
    gfx_surface_clip(s, NULL);
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    app_t *a = app;
    (void)now;
    if (a->screen != LIST && code_left(a) != a->left)
        a->dirty |= ALL;
    a->left = (int16_t)code_left(a);
    if (!a->dirty)
        return OS_NEVER;
    if (a->screen == LIST) {
        draw_list(a, s);
    } else if (a->screen == FULL) {
        /* At least one light module around it, because the frame of the screen is black. */
        int px = GFX_H / (a->qr.size + 2), side = a->qr.size * px;
        gfx_clear(s, ink(white).value);
        draw_code(s, &a->qr, (GFX_W - side) / 2, (GFX_H - side) / 2, px);
    } else {
        if (a->dirty & (ALL | LEFT))
            draw_left(a, s);
        if (a->dirty & (ALL | CODE))
            draw_right(a, s);
    }
    a->dirty = 0;
    return OS_NEVER;
}

const os_app_t app_qr = {SUMIOS_API, sizeof(app_t), open, close, key, draw};
