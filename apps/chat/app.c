/* Chat. Only completed exchanges enter history. The draft stays editable after a failed
 * request. The service owns the credential and the connection. */
#include <stdio.h>
#include <string.h>

#include "sumios.h"
#include "text.h"

enum { THREADS = 3, HISTORY = 5120, MESSAGES = 32, DRAFT = 512, STEP = 18 };
enum { TALK, LIST, SETUP, HELP, PICK };

/* The card stores a header followed by pairs of NUL-terminated UTF-8 strings.
 * Only these bytes are written, never the draft, pointers or the transport settings. */
typedef struct {
    char magic[4];
    uint32_t sequence, profile;
    uint16_t year;
    uint8_t month, day;
    char data[HISTORY];
} record_t;

/* size includes the terminator of the last string. An empty file has a hash,
 * while an absent one is represented by two zeros. */
typedef struct {
    uint32_t size, hash;
} stamp_t;

typedef struct {
    record_t record;
    unsigned used, count;
    const char *items[MESSAGES];
    bool dirty, damaged;
    stamp_t saved, staged;
} thread_t;

typedef struct {
    thread_t threads[THREADS];
    unsigned order[THREADS], count, active, selected, setting;
    int screen, scroll, bottom;
    uint8_t provider, pick;
    bool light, configured, pending, confirm;
    text_t notice;
    os_chat_settings_t settings;
    char input[DRAFT + 1], answer[OS_CHAT_REPLY];
    size_t cursor;
} chat_t;

static const char *say(text_t id)
{
    return text_in(os_language(), id);
}

static uint32_t profile(const chat_t *c)
{
    uint32_t hash = 2166136261u ^ c->provider;
    const char *fields[] = {c->settings.url, c->settings.model};
    for (int i = 0; i < 2; i++) {
        const char *p = fields[i];
        do {
            hash = (hash ^ (uint8_t)*p) * 16777619u;
        } while (*p++);
    }
    return hash;
}

static void paths(const chat_t *c, unsigned index, char path[24], char temp[24])
{
    snprintf(path, 24, "/chat/%u-%u.dat", c->provider, index + 1);
    snprintf(temp, 24, "/chat/%u-%u.new", c->provider, index + 1);
}

static bool index_messages(thread_t *t)
{
    const char *p = t->record.data, *end = p + t->used;
    t->count = 0;
    while (p < end) {
        if (t->count == MESSAGES || !*p)
            return false;
        t->items[t->count++] = p;
        while (p < end && *p) {
            const char *before = p;
            uint32_t code = gfx_utf8(&p, end);
            if ((code == 0xfffd && p == before + 1) ||
                (code < 32 && code != '\n' && code != '\t' && code != '\r'))
                return false;
        }
        if (p == end)
            return false;
        p++;
    }
    return t->count && !(t->count % 2);
}

static uint32_t fingerprint(uint32_t hash, const void *bytes, size_t n)
{
    const uint8_t *p = bytes;
    while (n--)
        hash = (hash ^ *p++) * 16777619u;
    return hash;
}

static bool present(stamp_t stamp)
{
    return stamp.size || stamp.hash;
}

/* Save a fingerprint even for a malformed record so it can still be deleted by
 * confirmation. Never read or remove a directory or an oversized foreign file. */
static bool inspect(const char *path, record_t *record, stamp_t *stamp)
{
    *stamp = (stamp_t){0};
    os_entry_t entry;
    if (!os_look(path, &entry))
        return os_error() == OS_NOT_FOUND;
    if (entry.folder || entry.size > sizeof(record_t))
        return false;
    os_file_t *f = os_open(path, OS_READ);
    if (!f)
        return false;
    uint32_t hash = 2166136261u;
    size_t at = 0;
    while (at < entry.size) {
        uint8_t buffer[512];
        size_t n = entry.size - at;
        if (!record && n > sizeof buffer)
            n = sizeof buffer;
        void *bytes = record ? (uint8_t *)record + at : buffer;
        if (os_read(f, bytes, n) != n)
            break;
        hash = fingerprint(hash, bytes, n);
        at += n;
    }
    if (!os_close(f) || at != entry.size)
        return false;
    *stamp = (stamp_t){entry.size, hash};
    return true;
}

static bool unchanged(const char *path, stamp_t expected)
{
    stamp_t current;
    return inspect(path, NULL, &current) && current.size == expected.size &&
           current.hash == expected.hash;
}

static bool promote(thread_t *t, const char *path, const char *temp)
{
    if (!os_rename(temp, path))
        return false;
    t->saved = t->staged;
    t->staged = (stamp_t){0};
    return true;
}

static void restore(const chat_t *c, thread_t *t, unsigned index)
{
    char path[24], temp[24];
    paths(c, index, path, temp);
    if (!inspect(path, &t->record, &t->saved)) {
        t->damaged = os_error() != OS_NO_CARD;
        return;
    }
    /* A second file next to a committed record has unknown ownership. Leave
     * it alone. Its presence will block changes until the conflict is resolved. */
    if (!present(t->saved) && !inspect(temp, &t->record, &t->staged)) {
        t->damaged = true;
        return;
    }
    if (!present(t->saved) && !present(t->staged))
        return;
    size_t size = present(t->saved) ? t->saved.size : t->staged.size;
    if (size > offsetof(record_t, data) && !memcmp(t->record.magic, "SC01", 4)) {
        t->used = size - offsetof(record_t, data);
        if (index_messages(t)) {
            if (present(t->staged))
                promote(t, path, temp);
            return;
        }
    }
    t->count = 0;
    t->record.sequence = 0;
    t->record.year = 0;
    t->damaged = true;
}

static bool erase(const char *path, stamp_t *stamp)
{
    if (present(*stamp) && !os_remove(path))
        return false;
    *stamp = (stamp_t){0};
    return true;
}

static bool write_thread(const chat_t *c, thread_t *t, unsigned index)
{
    char path[24], temp[24];
    paths(c, index, path, temp);
    if (!os_make_folder("/chat") && os_error() != OS_EXISTS)
        return false;
    if (!unchanged(path, t->saved) || !unchanged(temp, t->staged))
        return false;
    /* After an interrupted rename this may still be the only saved copy. */
    if (!present(t->saved) && present(t->staged) && !promote(t, path, temp))
        return false;
    os_file_t *f = os_open(temp, OS_WRITE);
    if (!f)
        return false;
    size_t n = offsetof(record_t, data) + t->used;
    bool ok = os_write(f, &t->record, n);
    t->staged = (stamp_t){0};
    if (!os_close(f) || !ok) {
        /* Only clean up a partial write matching our own bytes. */
        stamp_t partial;
        if (inspect(temp, NULL, &partial) && partial.size <= n &&
            partial.hash == fingerprint(2166136261u, &t->record, partial.size))
            erase(temp, &partial);
        return false;
    }
    t->staged = (stamp_t){n, fingerprint(2166136261u, &t->record, n)};
    return unchanged(temp, t->staged) && unchanged(path, t->saved) &&
           erase(path, &t->saved) && promote(t, path, temp);
}

static void sort_threads(chat_t *c)
{
    c->count = 0;
    for (unsigned i = 0; i < THREADS; i++) {
        thread_t *t = &c->threads[i];
        if (!t->count && !t->damaged)
            continue;
        unsigned j = c->count++;
        while (j && c->threads[c->order[j - 1]].record.sequence < t->record.sequence) {
            c->order[j] = c->order[j - 1];
            j--;
        }
        c->order[j] = i;
    }
}

static void remember(chat_t *c)
{
    thread_t *t = &c->threads[c->active];
    size_t q = strlen(c->input) + 1, a = strlen(c->answer) + 1;
    unsigned drop = 0;
    while (t->count - drop > MESSAGES - 2 ||
           (drop < t->count && t->used - (t->items[drop] - t->record.data) + q + a > HISTORY))
        drop += 2;
    if (drop == t->count) {
        t->used = 0;
    } else if (drop) {
        t->used -= t->items[drop] - t->record.data;
        memmove(t->record.data, t->items[drop], t->used);
    }
    memcpy(t->record.data + t->used, c->input, q);
    memcpy(t->record.data + t->used + q, c->answer, a);
    t->used += q + a;
    memcpy(t->record.magic, "SC01", 4);
    t->record.sequence = c->count ? c->threads[c->order[0]].record.sequence + 1 : 1;
    t->record.profile = profile(c);
    os_time_t date = {0};
    os_time(&date);
    t->record.year = date.year;
    t->record.month = date.month;
    t->record.day = date.day;
    index_messages(t);
    sort_threads(c);
    t->dirty = !write_thread(c, t, c->active);
    c->input[0] = 0;
    c->cursor = 0;
}

static text_t failure(os_chat_state_t state)
{
    switch (state) {
    case OS_CHAT_AUTH: return TEXT_AUTH;
    case OS_CHAT_CONFIG: return TEXT_MISSING;
    case OS_CHAT_OFFLINE: return TEXT_OFFLINE;
    case OS_CHAT_BUSY: return TEXT_BUSY;
    case OS_CHAT_LIMIT: return TEXT_LIMIT;
    default: return TEXT_FAILED;
    }
}

static void send(chat_t *c)
{
    const char *p = c->input;
    while (*p == ' ')
        p++;
    if (!*p)
        return;
    c->configured = os_chat_settings(&c->settings);
    if (!c->configured) {
        c->notice = TEXT_MISSING;
        return;
    }
    thread_t *t = &c->threads[c->active];
    if (t->count && profile(c) != t->record.profile) {
        c->notice = TEXT_PROFILE;
        return;
    }
    /* Include as many recent complete pairs as fit, never an orphan answer. */
    os_chat_message_t messages[OS_CHAT_MESSAGES];
    unsigned start = OS_CHAT_MESSAGES - 1;
    messages[start] = (os_chat_message_t){false, c->input};
    size_t left = OS_CHAT_CONTEXT - strlen(c->input);
    for (int i = (int)t->count - 2; i >= 0 && start >= 2; i -= 2) {
        size_t bytes = strlen(t->items[i]) + strlen(t->items[i + 1]);
        if (bytes > left)
            break;
        left -= bytes;
        messages[--start] = (os_chat_message_t){true, t->items[i + 1]};
        messages[--start] = (os_chat_message_t){false, t->items[i]};
    }
    c->answer[0] = 0;
    os_chat_state_t state = os_chat_send(messages + start, OS_CHAT_MESSAGES - start);
    c->pending = state == OS_CHAT_LOADING;
    c->notice = c->pending ? 0 : failure(state);
    os_typing(!c->pending);
}

static void poll(chat_t *c)
{
    os_chat_state_t state = os_chat_read(c->answer, sizeof c->answer);
    if (state == OS_CHAT_LOADING)
        return;
    c->pending = false;
    os_typing(true);
    if ((state == OS_CHAT_DONE || state == OS_CHAT_LIMIT) && c->answer[0]) {
        for (char *p = c->answer; *p; p++)
            if ((unsigned char)*p < 32 && *p != '\n')
                *p = ' ';
        remember(c);
        if (state == OS_CHAT_LIMIT)
            c->notice = TEXT_SHORT;
    } else {
        c->notice = failure(state);
        c->scroll = 0;
    }
}

static void activate(chat_t *c, uint8_t provider)
{
    c->provider = provider;
    os_chat_select(provider);
    c->active = c->scroll = c->selected = c->cursor = 0;
    c->input[0] = 0;
    c->screen = TALK;
    memset(c->threads, 0, sizeof c->threads);
    for (unsigned i = 0; i < THREADS; i++)
        restore(c, &c->threads[i], i);
    sort_threads(c);
    if (c->count && !c->threads[c->order[0]].damaged)
        c->active = c->order[0];
    else
        while (c->active < THREADS && c->threads[c->active].damaged)
            c->active++;
    if (c->active == THREADS) {
        c->active = 0;
        c->screen = LIST;
    }
    c->configured = os_chat_settings(&c->settings);
    os_typing(c->screen == TALK);
}

static void open(void *app, int64_t now)
{
    (void)now;
    chat_t *c = app;
    uint8_t light = 0;
    os_load("light", &light, sizeof light);
    c->light = light == 1;
    uint8_t provider = OS_CHAT_CUSTOM;
    if (os_load("provider", &provider, sizeof provider) != 1 || provider >= OS_CHAT_PROFILES) {
        provider = OS_CHAT_CUSTOM;
        for (unsigned i = 0; i < OS_CHAT_PROFILES; i++) {
            unsigned candidate = (OS_CHAT_CUSTOM + i) % OS_CHAT_PROFILES;
            if (os_chat_select(candidate) && os_chat_settings(&c->settings)) {
                provider = candidate;
                break;
            }
        }
    }
    activate(c, provider);
}

static void close(void *app)
{
    chat_t *c = app;
    if (c->pending)
        os_chat_cancel();
    memset(c, 0, sizeof *c);
}

static size_t previous(const char *s, size_t i)
{
    if (i)
        while (--i && (s[i] & 0xc0) == 0x80)
            ;
    return i;
}

static size_t next(const char *s, size_t i)
{
    if (s[i])
        while ((s[++i] & 0xc0) == 0x80)
            ;
    return i;
}

static void edit(chat_t *c, const os_key_t *k)
{
    char *s = c->input;
    size_t n = strlen(s), at = c->cursor;
    if (k->code == OS_KEY_LEFT)
        c->cursor = k->held & OS_CTRL ? 0 : previous(s, at);
    else if (k->code == OS_KEY_RIGHT)
        c->cursor = k->held & OS_CTRL ? n : next(s, at);
    else if (k->code == OS_KEY_BACKSPACE || k->code == OS_KEY_DELETE) {
        size_t first = k->code == OS_KEY_BACKSPACE ? previous(s, at) : at;
        size_t end = k->code == OS_KEY_DELETE ? next(s, at) : at;
        memmove(s + first, s + end, n - end + 1);
        c->cursor = first;
    } else {
        char bytes[3];
        size_t len = os_key_text(k, bytes);
        if (n + len > DRAFT) {
            c->notice = TEXT_LENGTH;
            return;
        }
        memmove(s + at + len, s + at, n - at + 1);
        memcpy(s + at, bytes, len);
        c->cursor += len;
    }
    c->notice = 0;
}

static void talk(chat_t *c, unsigned index)
{
    if (index != c->active || !c->threads[index].count) {
        c->input[0] = 0;
        c->cursor = 0;
    }
    c->active = index;
    c->scroll = 0;
    c->screen = TALK;
    os_typing(true);
}

static void list_key(chat_t *c, unsigned code)
{
    unsigned i = c->selected < c->count ? c->order[c->selected] : THREADS;
    if (c->confirm) {
        c->confirm = false;
        if (code != OS_KEY_ENTER)
            return;
        char path[24], temp[24];
        paths(c, i, path, temp);
        thread_t *t = &c->threads[i];
        if (!unchanged(path, t->saved) || !unchanged(temp, t->staged) ||
            !erase(temp, &t->staged) || !erase(path, &t->saved)) {
            c->notice = TEXT_ERROR;
            return;
        }
        memset(&c->threads[i], 0, sizeof(thread_t));
        if (i == c->active) {
            c->input[0] = 0;
            c->cursor = 0;
        }
        sort_threads(c);
    } else if (code == OS_KEY_ESC || code == OS_KEY_TAB) {
        if (!c->threads[c->active].damaged) {
            c->screen = TALK;
            os_typing(true);
        }
    } else if (code == 'n' || code == 'N') {
        for (unsigned j = 0; j < THREADS; j++) {
            if (!c->threads[j].count && !c->threads[j].damaged) {
                talk(c, j);
                return;
            }
        }
        c->notice = TEXT_FULL;
    } else if (code == OS_KEY_UP && c->selected)
        c->selected--;
    else if (code == OS_KEY_DOWN && c->selected < c->count)
        c->selected++;
    else if (code == OS_KEY_ENTER) {
        if (i == THREADS) {
            c->screen = SETUP;
            c->setting = 0;
            c->configured = os_chat_settings(&c->settings);
        } else if (c->threads[i].damaged)
            c->notice = TEXT_ERROR;
        else
            talk(c, i);
    } else if (i != THREADS && (code == OS_KEY_DELETE || code == OS_KEY_BACKSPACE))
        c->confirm = true;
}

static void setup_key(chat_t *c, unsigned code)
{
    if (c->screen == PICK) {
        if (code == OS_KEY_ESC)
            c->screen = SETUP;
        else if (code == OS_KEY_UP)
            c->pick = (c->pick + OS_CHAT_PROFILES - 1) % OS_CHAT_PROFILES;
        else if (code == OS_KEY_DOWN)
            c->pick = (c->pick + 1) % OS_CHAT_PROFILES;
        else if (code == OS_KEY_ENTER) {
            if (c->pick == c->provider) {
                c->screen = SETUP;
                return;
            }
            activate(c, c->pick);
            if (!os_save("provider", &c->provider, sizeof c->provider))
                c->notice = TEXT_PROFILE_SAVE;
        }
    } else if (c->screen == HELP) {
        if (code == OS_KEY_ESC || code == OS_KEY_ENTER) {
            c->configured = os_chat_settings(&c->settings);
            c->screen = SETUP;
        }
    } else if (code == OS_KEY_ESC)
        c->screen = LIST;
    else if (code == OS_KEY_UP && c->setting)
        c->setting--;
    else if (code == OS_KEY_DOWN && c->setting < 4)
        c->setting++;
    else if (code == OS_KEY_ENTER) {
        if (!c->setting) {
            c->pick = c->provider;
            c->screen = PICK;
        } else if (c->setting < 4)
            c->screen = HELP;
        else {
            uint8_t light = !c->light;
            c->light = light;
            if (!os_save("light", &light, sizeof light))
                c->notice = TEXT_PREFS;
        }
    }
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    chat_t *c = app;
    unsigned code = k->code;
    if (k->kind == OS_RELEASE || (k->kind == OS_REPEAT &&
        (code == OS_KEY_TAB || code == OS_KEY_ENTER || code == OS_KEY_ESC)))
        return true;
    if (c->screen != TALK) {
        c->notice = 0;
        if (c->screen == LIST) {
            if (!c->confirm && c->threads[c->active].damaged && code == OS_KEY_ESC)
                return false;
            list_key(c, code);
        } else
            setup_key(c, code);
        return true;
    }
    if (code == OS_KEY_ESC || code == OS_KEY_TAB) {
        if (c->pending) {
            os_chat_cancel();
            c->pending = false;
            c->notice = TEXT_CANCEL;
            c->scroll = 0;
            os_typing(true);
        } else if (code == OS_KEY_ESC && !c->scroll)
            return false;
        c->scroll = 0;
        if (code == OS_KEY_TAB) {
            c->screen = LIST;
            c->notice = 0;
            c->selected = c->configured ? 0 : c->count;
            os_typing(false);
        }
    } else if (code == OS_KEY_UP && c->bottom) {
        if (!c->scroll)
            c->scroll = c->bottom;
        c->scroll = c->scroll > STEP ? c->scroll - STEP : 1;
    } else if (code == OS_KEY_DOWN && c->scroll) {
        c->scroll += STEP;
        if (c->scroll >= c->bottom)
            c->scroll = 0;
    } else if (!c->pending && code != OS_KEY_UP && code != OS_KEY_DOWN) {
        c->scroll = 0;
        if (code == OS_KEY_ENTER)
            send(c);
        else
            edit(c, k);
    }
    return true;
}

typedef struct {
    unsigned bg, fg, dim, bubble, field, button, arrow, secondary;
} palette_t;

static const palette_t dark = {0x1e1e1e, 0xffffff, 0xa6a6a6, 0x363636, 0x313131,
                               0x5e5e5e, 0xa2a2a2, 0x5e5e5e};
static const palette_t light = {0xffffff, 0x111111, 0x6b6b6b, 0xebebeb, 0xf2f2f2,
                                0xc1c1c1, 0x767676, 0xbfbfbf};

static gfx_ink_t ink(unsigned rgb)
{
    return (gfx_ink_t){gfx_rgb(rgb >> 16, rgb >> 8, rgb), 255};
}

static void label(gfx_surface_t *s, int x, int y, const char *text, int width, os_font_t font,
                  gfx_align_t align, unsigned rgb)
{
    gfx_style_t style = {os_font(font), align, 0, ink(rgb)};
    gfx_text_ellipsis(s, x, y, text, strlen(text), width, &style);
}

static void box(gfx_surface_t *s, int x, int y, int w, int h, int r, unsigned color)
{
    gfx_round(s, &(gfx_round_t){GFX_FX(x), GFX_FX(y), GFX_FX(w), GFX_FX(h), GFX_FX(r)},
              ink(color));
}

static int width(const char *s, size_t n)
{
    return gfx_text_width(os_font(OS_FONT_15), s, n, 0);
}

static void composer(chat_t *c, gfx_surface_t *s, const palette_t *p, int y)
{
    if (c->light) {
        box(s, 8, y, 224, 30, 13, 0xd9d9d9);
        box(s, 9, y + 1, 222, 28, 12, p->field);
    } else
        box(s, 8, y, 224, 30, 13, p->field);
    bool filled = !c->pending && c->input[0];
    int x = 21;
    if (filled) {
        const char *str = c->input;
        size_t start = c->cursor;
        while (start && width(str + previous(str, start), c->cursor - previous(str, start)) <= 175)
            start = previous(str, start);
        size_t len = gfx_text_fit(os_font(OS_FONT_15), str + start, strlen(str + start), 0, 179);
        gfx_style_t style = {os_font(OS_FONT_15), GFX_LEFT, 0, ink(p->fg)};
        gfx_text(s, x, y + 20, str + start, len, &style);
        x += width(str + start, c->cursor - start) + 2;
    } else
        label(s, 25, y + 20, say(TEXT_ASK), 175, OS_FONT_15, GFX_LEFT, p->dim);
    gfx_rect(s, x, y + 6, 2, 18, ink(p->fg));
    gfx_circle(s, GFX_FX(217), GFX_FX(y + 15), GFX_FX(10.5), ink(filled ? p->fg : p->button));
    gfx_ink_t arrow = ink(filled ? p->bg : p->arrow);
    gfx_polyline(s, (gfx_point_t[]){{GFX_FX(217), GFX_FX(y + 20)},
                                    {GFX_FX(217), GFX_FX(y + 10.5)}}, 2, GFX_FX(2), arrow);
    gfx_polyline(s, (gfx_point_t[]){{GFX_FX(212.8), GFX_FX(y + 14.2)},
                                    {GFX_FX(217), GFX_FX(y + 10)},
                                    {GFX_FX(221.2), GFX_FX(y + 14.2)}}, 3, GFX_FX(2), arrow);
}

/* Each pass stops at a hard break, a space or a whole glyph. */
static size_t wrap(const char **at, const char *end, int room)
{
    const char *start = *at;
    size_t n = gfx_text_fit(os_font(OS_FONT_15), start, end - start, 0, room);
    size_t space = 0;
    for (size_t i = 0; i < n; i++) {
        if (start[i] == '\n') {
            *at = start + i + 1;
            return i;
        }
        if (start[i] == ' ')
            space = i;
    }
    if (start + n < end && start[n] != ' ' && start[n] != '\n' && space)
        n = space;
    *at = start + n;
    while (*at < end && **at == ' ')
        (*at)++;
    if (*at < end && **at == '\n')
        (*at)++;
    return n;
}

typedef struct {
    const char *str;
    int y, height, width;
} block_t;

static void transcript(chat_t *c, gfx_surface_t *s, const palette_t *p, text_t notice)
{
    const thread_t *t = &c->threads[c->active];
    block_t blocks[MESSAGES + 2];
    unsigned count = t->count;
    for (unsigned i = 0; i < count; i++)
        blocks[i].str = t->items[i];
    if (c->pending) {
        blocks[count++].str = c->input;
        blocks[count++].str = c->answer;
    }
    int y = 7;
    for (unsigned i = 0; i < count; i++) {
        block_t *b = &blocks[i];
        bool user = !(i % 2);
        b->y = y;
        b->width = 0;
        const char *at = b->str, *end = at + strlen(at);
        do {
            const char *line = at;
            int w = width(line, wrap(&at, end, user ? 196 : 216));
            if (w > b->width)
                b->width = w;
            y += STEP;
        } while (at < end);
        if (user)
            y += 9;
        b->height = y - b->y;
        y += 6;
    }
    int limit = notice ? 79 : 97;
    c->bottom = y - 6 > limit ? y - 6 - limit : 0;
    int offset = c->scroll ? c->scroll - 1 : c->bottom;
    gfx_rect_t clip = {0, 0, GFX_W, c->scroll ? 135 : limit + 1};
    gfx_surface_clip(s, &clip);
    gfx_style_t style = {os_font(OS_FONT_15), GFX_LEFT, 0, ink(p->fg)};
    for (unsigned i = 0; i < count; i++) {
        block_t *b = &blocks[i];
        bool user = !(i % 2);
        y = b->y - offset;
        if (y + b->height <= 0 || y >= clip.h)
            continue;
        int x = user ? 218 - b->width : 12;
        if (user)
            box(s, x - 10, y, b->width + 20, b->height, 12, p->bubble);
        y += user ? 19 : 13;
        const char *at = b->str, *end = at + strlen(at);
        do {
            const char *line = at;
            size_t n = wrap(&at, end, user ? 196 : 216);
            if (y >= -4 && y < clip.h + 14) {
                int w = gfx_text(s, x, y, line, n, &style);
                if (c->pending && i + 1 == count && at == end)
                    gfx_circle(s, GFX_FX(x + w + 9), GFX_FX(y - 5), GFX_FX(4.5), ink(p->fg));
            }
            y += STEP;
        } while (at < end && y < clip.h + 14);
    }
    gfx_surface_clip(s, NULL);
}

static const char *provider_name(unsigned index)
{
    static const char *const names[] = {"Ollama", "Google Gemini", "OpenAI GPT", "Anthropic"};
    return index == OS_CHAT_CUSTOM ? say(TEXT_CUSTOM) : names[index];
}

static void row(gfx_surface_t *s, const palette_t *p, int y, const char *title, const char *value,
                bool on, bool dim, int room, int height)
{
    if (on) {
        box(s, 4, y, 232, height, 9, p->fg);
    }
    int baseline = y + height / 2 + 5;
    label(s, 12, baseline, title, room, on ? OS_FONT_15_BOLD : OS_FONT_15, GFX_LEFT,
          on ? p->bg : dim ? p->dim : p->fg);
    if (value && *value)
        label(s, 228, baseline, value, 208 - room, OS_FONT_14, GFX_RIGHT, on ? p->secondary : p->dim);
}

static const char *date_label(const record_t *r, char date[16])
{
    if (!r->year || !r->month || !r->day)
        return "";
    os_time_t now;
    if (os_time(&now) && now.year == r->year && now.month == r->month) {
        if (now.day == r->day)
            return say(TEXT_TODAY);
        if (now.day == r->day + 1)
            return say(TEXT_YESTERDAY);
    }
    snprintf(date, 16, "%02u.%02u", r->day, r->month);
    return date;
}

static void menu(chat_t *c, gfx_surface_t *s, const palette_t *p)
{
    text_t title = c->screen == LIST ? TEXT_CHATS : c->screen == PICK ? TEXT_PROVIDER : TEXT_SETTINGS;
    label(s, 12, 25, say(title), 216, OS_FONT_19_BOLD, GFX_LEFT, p->fg);
    if (c->screen == LIST) {
        label(s, 228, 25, say(TEXT_NEW), 64, OS_FONT_12, GFX_RIGHT, p->dim);
        if (c->count && c->selected < c->count)
            label(s, 161, 25, say(TEXT_DELETE), 84, OS_FONT_12, GFX_RIGHT, p->dim);
        for (unsigned i = 0; i < c->count; i++) {
            const thread_t *t = &c->threads[c->order[i]];
            char date[16];
            const char *when = t->dirty ? "!" : date_label(&t->record, date);
            int wide = gfx_text_width(os_font(OS_FONT_14), when, strlen(when), 0);
            row(s, p, 34 + 25 * i, t->damaged ? say(TEXT_DAMAGE) : t->items[0], when,
                c->selected == i, false, 208 - (wide > 60 ? wide : 60), 24);
        }
        row(s, p, 34 + 25 * c->count, say(TEXT_SETTINGS), NULL, c->selected == c->count, true, 216, 24);
    } else if (c->screen == HELP) {
        static const char *const sections[] = {"[ollama]", "[google]", "[openai]", "[anthropic]",
                                               "[custom]"};
        label(s, 12, 45, say(TEXT_MORE), 216, OS_FONT_14, GFX_LEFT, p->fg);
        label(s, 12, 65, sections[c->provider], 216, OS_FONT_MONO_13, GFX_LEFT, p->fg);
        const char *at = say(TEXT_WARN), *end = at + strlen(at);
        for (int y = 85; at < end; y += STEP) {
            const char *line = at;
            size_t n = wrap(&at, end, 216);
            gfx_style_t style = {os_font(OS_FONT_15), GFX_LEFT, 0, ink(p->dim)};
            gfx_text(s, 12, y, line, n, &style);
        }
        label(s, 12, 127, say(TEXT_RELOAD), 216, OS_FONT_12, GFX_LEFT, p->fg);
    } else if (c->screen == PICK) {
        for (unsigned i = 0; i < OS_CHAT_PROFILES; i++)
            row(s, p, 29 + 21 * i, provider_name(i), i == c->provider ? "*" : "",
                c->pick == i, false, 180, 21);
    } else {
        const text_t labels[] = {TEXT_PROVIDER, TEXT_URL, TEXT_MODEL, TEXT_KEY, TEXT_THEME};
        char host[sizeof c->settings.url] = "";
        if (c->configured) {
            const char *url = c->settings.url;
            size_t i = !strncmp(url, "https://", 8) ? 8 : !strncmp(url, "http://", 7) ? 7 : 0;
            size_t n = 0;
            while (url[i] && url[i] != '/')
                host[n++] = url[i++];
        }
        const char *values[] = {provider_name(c->provider),
            c->configured ? host : say(TEXT_UNSET),
            c->configured ? c->settings.model : say(TEXT_UNSET),
            say(c->configured && c->settings.key ? TEXT_FROM : TEXT_NONE),
            say(c->light ? TEXT_LIGHT : TEXT_DARK)};
        int narrow = 55;
        for (unsigned i = 1; i <= 3; i++) {
            const char *name = say(labels[i]);
            int width = gfx_text_width(os_font(OS_FONT_15_BOLD), name, strlen(name), 0);
            if (width > narrow)
                narrow = width;
        }
        for (unsigned i = 0; i < 5; i++)
            row(s, p, 29 + 21 * i, say(labels[i]), values[i], i == c->setting, false,
                i == 0 ? 87 : i == 4 ? 100 : narrow, 21);
    }
    if (c->notice || c->confirm) {
        gfx_rect(s, 0, 0, GFX_W, 30, ink(p->bg));
        label(s, 12, 22, say(c->confirm ? TEXT_REMOVE : c->notice), 216, OS_FONT_14_BOLD,
              GFX_LEFT, p->fg);
    }
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    chat_t *c = app;
    if (c->pending)
        poll(c);
    const palette_t *p = c->light ? &light : &dark;
    gfx_clear(s, ink(p->bg).value);
    if (c->screen != TALK)
        menu(c, s, p);
    else {
        const thread_t *t = &c->threads[c->active];
        text_t notice = c->notice ? c->notice : t->dirty ? TEXT_SAVE : 0;
        if (t->count || c->pending) {
            transcript(c, s, p, notice);
            if (!c->scroll) {
                if (notice)
                    label(s, 12, 94, say(notice), 216, OS_FONT_14_BOLD, GFX_LEFT, p->fg);
                composer(c, s, p, 101);
            }
        } else {
            c->bottom = 0;
            label(s, 120, 58, say(TEXT_START), 224, OS_FONT_19_BOLD, GFX_CENTER, p->fg);
            if (notice)
                label(s, 120, 77, say(notice), 216, OS_FONT_14_BOLD, GFX_CENTER, p->fg);
            composer(c, s, p, 84);
            label(s, 12, 130, provider_name(c->provider), 105, OS_FONT_12, GFX_LEFT, p->dim);
            label(s, 228, 130, say(c->configured ? TEXT_HINT : TEXT_GO), 110, OS_FONT_12,
                  GFX_RIGHT, p->dim);
        }
    }
    return c->pending ? now + 80000 : OS_NEVER;
}

const os_app_t app_chat = {SUMIOS_API, sizeof(chat_t), open, close, key, draw};
