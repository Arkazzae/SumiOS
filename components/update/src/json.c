#include "update/json.h"

enum {
    VALUE,
    KEY,
    COLON,
    NEXT,
    STRING,
    ESCAPE,
    HEX,
    LOW_SLASH,
    LOW_U,
    LITERAL,
    NUMBER,
    DONE,
    FAILED
};

/* Where a number is in its grammar: -?(0|[1-9][0-9]*)(.[0-9]+)?([eE][+-]?[0-9]+)? */
enum { N_SIGN, N_ZERO, N_INT, N_DOT, N_FRAC, N_E, N_E_SIGN, N_EXP };

static bool fail(json_t *j)
{
    j->state = FAILED;
    return false;
}

static bool space(uint8_t c)
{
    return c == ' ' || c == '\n' || c == '\r' || c == '\t';
}

static bool digit(uint8_t c)
{
    return c >= '0' && c <= '9';
}

static bool in_array(const json_t *j)
{
    return j->arrays >> (j->depth - 1) & 1;
}

static bool emit(json_t *j, json_kind_t kind, const char *text, size_t size)
{
    return j->event(j->context, j, kind, text, size) || fail(j);
}

static bool after(json_t *j)
{
    j->state = j->depth ? NEXT : DONE;
    return true;
}

static bool open(json_t *j, json_kind_t kind)
{
    if (j->depth == JSON_DEPTH || !emit(j, kind, NULL, 0))
        return fail(j);
    j->arrays = (uint16_t)((j->arrays & ~(1u << j->depth)) | (kind == JSON_ARRAY) << j->depth);
    j->depth++;
    j->index[j->depth] = 0;
    j->key[j->depth][0] = 0;
    j->first = true;
    j->state = kind == JSON_ARRAY ? VALUE : KEY;
    return true;
}

static bool close(json_t *j)
{
    j->depth--;
    return emit(j, JSON_CLOSE, NULL, 0) && after(j);
}

static bool add(json_t *j, uint8_t c)
{
    if (!j->is_key && j->value) {
        if (j->size + 1 >= j->capacity)
            return (j->clip_strings && j->state == STRING) || fail(j);
        j->value[j->size++] = (char)c;
        return true;
    }
    if (j->size >= (j->is_key ? JSON_KEY_MAX : JSON_TEXT_MAX)) {
        if (!j->clip_strings || j->state != STRING)
            return fail(j);
        if (j->is_key)
            j->text[0] = 0;
        return true;
    }
    j->text[j->size++] = (char)c;
    return true;
}

static bool add_code(json_t *j, uint32_t c)
{
    j->state = STRING;
    if (c < 0x80)
        return add(j, (uint8_t)c);
    if (c < 0x800)
        return add(j, (uint8_t)(0xc0 | c >> 6)) && add(j, (uint8_t)(0x80 | (c & 0x3f)));
    if (c < 0x10000)
        return add(j, (uint8_t)(0xe0 | c >> 12)) && add(j, (uint8_t)(0x80 | (c >> 6 & 0x3f))) &&
               add(j, (uint8_t)(0x80 | (c & 0x3f)));
    return add(j, (uint8_t)(0xf0 | c >> 18)) && add(j, (uint8_t)(0x80 | (c >> 12 & 0x3f))) &&
           add(j, (uint8_t)(0x80 | (c >> 6 & 0x3f))) && add(j, (uint8_t)(0x80 | (c & 0x3f)));
}

/* Four hex digits are in: a character, or half of one. A zero would end the text early. */
static bool escaped(json_t *j)
{
    uint32_t c = j->code;
    bool low = c >= 0xdc00 && c <= 0xdfff;
    if (j->high) {
        if (!low)
            return fail(j);
        c = 0x10000 + ((j->high - 0xd800) << 10) + (c - 0xdc00);
        j->high = 0;
    } else if (c >= 0xd800 && c <= 0xdbff) {
        j->high = c;
        j->state = LOW_SLASH;
        return true;
    } else if (low || !c) {
        return fail(j);
    }
    return add_code(j, c);
}

static bool string_end(json_t *j)
{
    if (!j->is_key) {
        if (j->value && j->size >= j->capacity)
            return fail(j);
        char *value = j->value ? j->value : j->text;
        value[j->size] = 0;
        return emit(j, JSON_STRING, value, j->size) && after(j);
    }
    j->text[j->size] = 0;
    for (int i = 0; i <= j->size; i++)
        j->key[j->depth][i] = j->text[i];
    j->state = COLON;
    return true;
}

static bool begin(json_t *j, uint8_t c)
{
    j->first = false;
    j->size = 0;
    if (c == '{')
        return open(j, JSON_OBJECT);
    if (c == '[')
        return open(j, JSON_ARRAY);
    if (c == '"') {
        j->is_key = false;
        j->state = STRING;
        return true;
    }
    if (c == '-' || digit(c)) {
        j->part = c == '-' ? N_SIGN : c == '0' ? N_ZERO : N_INT;
        j->state = NUMBER;
        j->is_key = false;
        return add(j, c);
    }
    static const char *const words[] = {"rue", "alse", "ull"};
    static const char starts[] = "tfn";
    for (int i = 0; i < 3; i++) {
        if (c == starts[i]) {
            j->rest = words[i];
            j->part = (uint8_t)(JSON_TRUE + i);
            j->state = LITERAL;
            return true;
        }
    }
    return fail(j);
}

/* The next character of a number. False when it ends the number, which then has to be whole. */
static bool number_goes_on(json_t *j, uint8_t c)
{
    static const uint8_t after_digit[] = {
        [N_SIGN] = N_INT,  [N_ZERO] = 0,  [N_INT] = N_INT,    [N_DOT] = N_FRAC,
        [N_FRAC] = N_FRAC, [N_E] = N_EXP, [N_E_SIGN] = N_EXP, [N_EXP] = N_EXP};
    uint8_t p = j->part, to;
    if (digit(c) && (p != N_SIGN || c != '0') && p != N_ZERO)
        to = after_digit[p];
    else if (c == '0' && p == N_SIGN)
        to = N_ZERO;
    else if (c == '.' && (p == N_ZERO || p == N_INT))
        to = N_DOT;
    else if ((c == 'e' || c == 'E') && (p == N_ZERO || p == N_INT || p == N_FRAC))
        to = N_E;
    else if ((c == '+' || c == '-') && p == N_E)
        to = N_E_SIGN;
    else
        return false;
    j->part = to;
    return true;
}

static bool number_end(json_t *j)
{
    uint8_t p = j->part;
    if (p != N_ZERO && p != N_INT && p != N_FRAC && p != N_EXP)
        return fail(j);
    char *value = j->value ? j->value : j->text;
    value[j->size] = 0;
    return emit(j, JSON_NUMBER, value, j->size) && after(j);
}

static bool step(json_t *j, uint8_t c)
{
    switch (j->state) {
    case VALUE:
        if (space(c))
            return true;
        if (c == ']' && j->first && j->depth && in_array(j))
            return close(j);
        return begin(j, c);
    case KEY:
        if (space(c))
            return true;
        if (c == '}' && j->first)
            return close(j);
        if (c != '"')
            return fail(j);
        j->first = false;
        j->is_key = true;
        j->size = 0;
        j->state = STRING;
        return true;
    case COLON:
        if (space(c))
            return true;
        j->state = VALUE;
        return c == ':' || fail(j);
    case NEXT:
        if (space(c))
            return true;
        if (c == (in_array(j) ? ']' : '}'))
            return close(j);
        if (c != ',')
            return fail(j);
        j->index[j->depth]++;
        j->first = false;
        j->state = in_array(j) ? VALUE : KEY;
        return true;
    case STRING:
        if (c == '"')
            return string_end(j);
        if (c == '\\') {
            j->state = ESCAPE;
            return true;
        }
        return c >= 0x20 ? add(j, c) : fail(j);
    case ESCAPE: {
        static const char from[] = "\"\\/bfnrt", to[] = "\"\\/\b\f\n\r\t";
        if (c == 'u') {
            j->code = 0;
            j->part = 0;
            j->state = HEX;
            return true;
        }
        for (int i = 0; from[i]; i++)
            if (c == from[i])
                return add_code(j, (uint8_t)to[i]);
        return fail(j);
    }
    case HEX: {
        int v = digit(c)               ? c - '0'
                : c >= 'a' && c <= 'f' ? c - 'a' + 10
                : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                       : -1;
        if (v < 0)
            return fail(j);
        j->code = j->code << 4 | (uint32_t)v;
        return ++j->part < 4 || escaped(j);
    }
    case LOW_SLASH:
        j->state = LOW_U;
        return c == '\\' || fail(j);
    case LOW_U:
        j->code = 0;
        j->part = 0;
        j->state = HEX;
        return c == 'u' || fail(j);
    case LITERAL:
        if (c != (uint8_t)*j->rest)
            return fail(j);
        if (*++j->rest)
            return true;
        return emit(j, (json_kind_t)j->part, NULL, 0) && after(j);
    case NUMBER:
        if (number_goes_on(j, c))
            return add(j, c);
        return number_end(j) && step(j, c);
    case DONE:
        return space(c) || fail(j);
    default:
        return false;
    }
}

void json_start(json_t *j, json_event_t *event, void *context)
{
    *j = (json_t){.event = event, .context = context, .state = VALUE};
}

bool json_feed(json_t *j, const void *bytes, size_t size)
{
    const uint8_t *p = bytes;
    for (size_t i = 0; i < size; i++)
        if (!step(j, p[i]))
            return false;
    return j->state != FAILED;
}

bool json_end(json_t *j)
{
    if (j->state == NUMBER && !j->depth)
        number_end(j);
    return j->state == DONE;
}

bool json_whole(const char *text, uint32_t max, uint32_t *out)
{
    uint32_t v = 0;
    if (!digit((uint8_t)*text) || (text[0] == '0' && text[1]))
        return false;
    for (; *text; text++) {
        uint32_t d = (uint32_t)(*text - '0');
        if (!digit((uint8_t)*text) || d > max || v > (max - d) / 10)
            return false;
        v = v * 10 + d;
    }
    *out = v;
    return true;
}
