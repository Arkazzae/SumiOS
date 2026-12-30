#include "portal/json.h"
#include "portal/settings.h"

#include <string.h>

#include "sumios/key.h"
#include "update/json.h"
#include "utf8.h"

_Static_assert(OS_PRESS == 0 && OS_REPEAT == 1 && OS_RELEASE == 2,
               "kinds as portal_read_key has them");

/* --- Writing --- */

static void put(portal_json_t *w, const void *bytes, size_t size)
{
    if (w->failed)
        return;
    if (size > w->size - w->at) {
        w->failed = true;
        return;
    }
    memcpy(w->out + w->at, bytes, size);
    w->at += size;
}

static void put_char(portal_json_t *w, char c)
{
    put(w, &c, 1);
}

void portal_json_start(portal_json_t *w, void *out, size_t size)
{
    *w = (portal_json_t){.out = out, .size = size};
}

/* Before a value: a comma in an array that has one, nothing more after the whole document. */
static void value(portal_json_t *w)
{
    if (!w->depth) {
        if (w->done)
            w->failed = true;
        w->done = true;
        return;
    }
    uint8_t bit = (uint8_t)(1u << (w->depth - 1));
    if (w->arrays & bit) {
        if (w->some & bit)
            put_char(w, ',');
        w->some |= bit;
    } else if (!w->key) {
        w->failed = true;
    }
    w->key = false;
}

static void open_level(portal_json_t *w, bool array)
{
    value(w);
    if (w->depth == PORTAL_JSON_DEPTH) {
        w->failed = true;
        return;
    }
    uint8_t bit = (uint8_t)(1u << w->depth);
    w->arrays = (uint8_t)(array ? w->arrays | bit : w->arrays & ~bit);
    w->some &= (uint8_t)~bit;
    w->depth++;
    put_char(w, array ? '[' : '{');
}

void portal_json_object(portal_json_t *w)
{
    open_level(w, false);
}

void portal_json_array(portal_json_t *w)
{
    open_level(w, true);
}

void portal_json_close(portal_json_t *w)
{
    if (!w->depth || w->key) {
        w->failed = true;
        return;
    }
    w->depth--;
    put_char(w, w->arrays >> w->depth & 1 ? ']' : '}');
}

static void quoted(portal_json_t *w, const uint8_t *p, size_t size)
{
    static const char hex[] = "0123456789abcdef";
    put_char(w, '"');
    for (size_t i = 0; i < size && !w->failed;) {
        uint32_t c;
        size_t bad, len = utf8_next(p + i, size - i, &c, &bad);
        if (!len) {
            put(w, "\xef\xbf\xbd", 3);
            i += bad;
            continue;
        }
        const char *esc = c == '"'    ? "\\\""
                          : c == '\\' ? "\\\\"
                          : c == '\b' ? "\\b"
                          : c == '\f' ? "\\f"
                          : c == '\n' ? "\\n"
                          : c == '\r' ? "\\r"
                          : c == '\t' ? "\\t"
                                      : NULL;
        if (esc) {
            put(w, esc, 2);
        } else if (c < 0x20 || c == 0x7f) {
            char u[6] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
            put(w, u, 6);
        } else {
            put(w, p + i, len);
        }
        i += len;
    }
    put_char(w, '"');
}

void portal_json_key(portal_json_t *w, const char *key)
{
    uint8_t bit = w->depth ? (uint8_t)(1u << (w->depth - 1)) : 0;
    if (!bit || w->arrays & bit || w->key) {
        w->failed = true;
        return;
    }
    if (w->some & bit)
        put_char(w, ',');
    w->some |= bit;
    quoted(w, (const uint8_t *)key, strlen(key));
    put_char(w, ':');
    w->key = true;
}

void portal_json_bytes(portal_json_t *w, const void *text, size_t size)
{
    value(w);
    quoted(w, text, size);
}

void portal_json_string(portal_json_t *w, const char *text)
{
    portal_json_bytes(w, text, strlen(text));
}

void portal_json_int(portal_json_t *w, int64_t v)
{
    value(w);
    char digits[20];
    int n = 0;
    /* Counted as a negative number, which has room for the smallest one. */
    int64_t rest = v < 0 ? v : -v;
    do {
        digits[n++] = (char)('0' - rest % 10);
        rest /= 10;
    } while (rest);
    if (v < 0)
        put_char(w, '-');
    while (n)
        put_char(w, digits[--n]);
}

void portal_json_bool(portal_json_t *w, bool v)
{
    value(w);
    put(w, v ? "true" : "false", v ? 4 : 5);
}

void portal_json_null(portal_json_t *w)
{
    value(w);
    put(w, "null", 4);
}

size_t portal_json_end(portal_json_t *w)
{
    if (w->failed || w->depth || !w->done)
        return 0;
    if (w->at < w->size)
        w->out[w->at] = 0;
    return w->at;
}

size_t portal_json_error(void *out, size_t size, const char *word)
{
    portal_json_t w;
    portal_json_start(&w, out, size);
    portal_json_object(&w);
    portal_json_key(&w, "error");
    portal_json_string(&w, word);
    portal_json_close(&w);
    return portal_json_end(&w);
}

/* --- Reading --- */

typedef struct {
    char *code;
    size_t length;
    bool object, found, bad;
} code_reader_t;

static bool on_code(void *context, const json_t *j, json_kind_t kind, const char *text, size_t size)
{
    code_reader_t *r = context;
    if (j->depth == 0) {
        r->object = kind == JSON_OBJECT || (r->object && kind == JSON_CLOSE);
        return r->object;
    }
    if (j->depth == 1 && !strcmp(json_key(j), "code")) {
        if (r->found || kind != JSON_STRING || size > PORTAL_CODE_MAX)
            return r->bad = true, false;
        memcpy(r->code, text, size + 1);
        r->length = size;
        r->found = true;
    }
    return true;
}

bool portal_read_code(const void *body, size_t size, char code[PORTAL_CODE_MAX + 1],
                      size_t *length)
{
    json_t j;
    code_reader_t r = {.code = code};
    json_start(&j, on_code, &r);
    bool ok = json_feed(&j, body, size) && json_end(&j);
    if (!ok || !r.object || !r.found || r.bad)
        return false;
    *length = r.length;
    return true;
}

static bool on_any(void *context, const json_t *j, json_kind_t kind, const char *text, size_t size)
{
    bool *object = context;
    (void)text, (void)size;
    if (j->depth == 0)
        *object = kind == JSON_OBJECT || (*object && kind == JSON_CLOSE);
    return j->depth > 0 || *object;
}

bool portal_json_is_object(const void *body, size_t size)
{
    json_t j;
    bool object = false;
    json_start(&j, on_any, &object);
    return json_feed(&j, body, size) && json_end(&j) && object;
}

typedef struct {
    portal_field_t *fields;
    int count;
    bool object;
} form_reader_t;

static bool on_field(void *context, const json_t *j, json_kind_t kind, const char *text, size_t size)
{
    form_reader_t *r = context;
    if (j->depth == 0) {
        r->object = kind == JSON_OBJECT || (r->object && kind == JSON_CLOSE);
        return r->object;
    }
    for (int i = 0; j->depth == 1 && i < r->count; i++) {
        portal_field_t *f = &r->fields[i];
        if (strcmp(json_key(j), f->name))
            continue;
        if (f->given || (f->text ? kind != JSON_STRING : kind != JSON_TRUE && kind != JSON_FALSE))
            return false;
        f->given = true;
        f->yes = kind == JSON_TRUE;
        f->size = (uint16_t)size;
        if (f->text && size < f->room)
            memcpy(f->text, text, size + 1);
    }
    return true;
}

bool portal_read_form(const void *body, size_t size, portal_field_t *fields, int count)
{
    json_t j;
    form_reader_t r = {.fields = fields, .count = count};
    for (int i = 0; i < count; i++) {
        fields[i].given = fields[i].yes = false;
        fields[i].size = 0;
        if (fields[i].text)
            fields[i].text[0] = 0;
    }
    json_start(&j, on_field, &r);
    bool ok = json_feed(&j, body, size) && json_end(&j) && r.object;
    /* A password may be among the strings, and the reader keeps the last one. */
    for (volatile uint8_t *p = (volatile uint8_t *)&j, *end = p + sizeof j; p < end;)
        *p++ = 0;
    for (int i = 0; !ok && i < count; i++) {
        for (volatile char *p = fields[i].text; p && p < fields[i].text + fields[i].room;)
            *p++ = 0;
        fields[i].given = false;
    }
    return ok;
}

typedef struct {
    uint32_t code, held;
    int kind;
    uint8_t have; /* Bits: key, held, kind. */
    bool object, bad;
} key_reader_t;

static bool on_key(void *context, const json_t *j, json_kind_t kind, const char *text, size_t size)
{
    key_reader_t *r = context;
    (void)size;
    if (j->depth == 0) {
        r->object = kind == JSON_OBJECT || (r->object && kind == JSON_CLOSE);
        return r->object;
    }
    if (j->depth != 1)
        return true;
    static const char *const names[] = {"key", "held", "kind"};
    for (int i = 0; i < 3; i++) {
        if (strcmp(json_key(j), names[i]))
            continue;
        if (r->have >> i & 1)
            return r->bad = true, false;
        r->have |= (uint8_t)(1u << i);
        bool ok;
        if (i == 0) {
            ok = kind == JSON_NUMBER && json_whole(text, 0xffff, &r->code) && r->code;
        } else if (i == 1) {
            ok = kind == JSON_NUMBER &&
                 json_whole(text, OS_SHIFT | OS_CTRL | OS_ALT | OS_OPT | OS_FN, &r->held);
        } else {
            r->kind = kind != JSON_STRING      ? -1
                      : !strcmp(text, "press")   ? OS_PRESS
                      : !strcmp(text, "repeat")  ? OS_REPEAT
                      : !strcmp(text, "release") ? OS_RELEASE
                                                 : -1;
            ok = r->kind >= 0;
        }
        if (!ok)
            return r->bad = true, false;
    }
    return true;
}

bool portal_read_key(const void *message, size_t size, uint16_t *code, uint8_t *held,
                     uint8_t *kind)
{
    json_t j;
    key_reader_t r = {0};
    json_start(&j, on_key, &r);
    bool ok = json_feed(&j, message, size) && json_end(&j);
    if (!ok || !r.object || r.bad || r.have != 7)
        return false;
    *code = (uint16_t)r.code;
    *held = (uint8_t)r.held;
    *kind = (uint8_t)r.kind;
    return true;
}

/* --- Paired system settings --- */

const char portal_languages[PORTAL_LANGUAGES][3] = {"en", "pl", "ru", "es", "fr", "de"};

int portal_language(const char *code)
{
    int i = PORTAL_LANGUAGES - 1;
    while (i >= 0 && strcmp(code, portal_languages[i]))
        i--;
    return i;
}

static const char *const fields[PS_COUNT] = {
    "version", "language", "brightness", "volume", "screen_off", "city", "face",
    "icon_style", "clock_24", "automatic", "always_on", "bluetooth", "wifi",
};

static bool on_setting(void *context, const json_t *j, json_kind_t kind, const char *text, size_t size)
{
    portal_settings_t *p = context;
    if (!j->depth)
        return kind == JSON_OBJECT || kind == JSON_CLOSE;
    int i = 0;
    while (i < PS_WIFI && strcmp(json_key(j), fields[i]))
        i++;
    if (j->depth != 1 || i == PS_WIFI || (p->fields & (1u << i)))
        return false;
    p->fields |= 1u << i;
    if (i == PS_LANGUAGE) {
        int language = kind == JSON_STRING && size == 2 ? portal_language(text) : -1;
        if (language < 0)
            return false;
        p->value[i] = (uint32_t)language;
        return true;
    }
    if (i >= PS_CLOCK_24) {
        p->value[i] = kind == JSON_TRUE;
        return kind == JSON_TRUE || kind == JSON_FALSE;
    }
    static const uint32_t max[] = {UINT32_MAX, 1, 10, 10, 4, 255, 8, 2};
    return kind == JSON_NUMBER && json_whole(text, max[i], &p->value[i]) &&
           (i != PS_BRIGHTNESS || p->value[i] > 0);
}

bool portal_read_settings(const void *body, size_t size, portal_settings_t *patch)
{
    json_t j;
    *patch = (portal_settings_t){0};
    json_start(&j, on_setting, patch);
    return json_feed(&j, body, size) && json_end(&j) && (patch->fields & 1) && patch->fields != 1;
}

size_t portal_settings_json(void *out, size_t size, const portal_settings_t *s,
                            const char *(*city_name)(const char *, int))
{
    portal_json_t w;
    const char *language = portal_languages[s->value[PS_LANGUAGE]];
    portal_json_start(&w, out, size);
    portal_json_object(&w);
    for (int i = 0; i < PS_COUNT; i++) {
        if (s->lacks & (1u << i))
            continue;
        portal_json_key(&w, fields[i]);
        if (i == PS_LANGUAGE)
            portal_json_string(&w, language);
        else if (i >= PS_CLOCK_24)
            portal_json_bool(&w, s->value[i]);
        else
            portal_json_int(&w, s->value[i]);
    }
    if (s->vpn) {
        portal_json_key(&w, "vpn");
        portal_json_string(&w, s->vpn);
    }
    if (s->accounts) {
        portal_json_key(&w, "accounts");
        portal_json_bool(&w, true);
    }
    if (s->networks) {
        portal_json_key(&w, "networks");
        portal_json_bool(&w, true);
    }
    portal_json_key(&w, "cities");
    portal_json_array(&w);
    const char *name;
    for (int i = 0; (name = city_name(language, i)); i++)
        portal_json_string(&w, name);
    portal_json_close(&w);
    portal_json_close(&w);
    return portal_json_end(&w);
}
