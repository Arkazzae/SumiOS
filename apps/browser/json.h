/* JSON that arrives in pieces cut anywhere, told to the sources as it goes by. A string comes out
 * character by character, so nothing has to fit in memory. The names on the way down to a value are
 * kept, because the same name can mean something else deeper inside. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* The names that the sources need. */
typedef enum {
    OTHER,
    URL,
    TITLE,
    EXTRACT,
    VALUE,
    QUERY,
    PAGES,
    PAGEPROPS,
    DISAMBIGUATION,
    HEADLINE,
    ARTICLE_BODY,
} name_t;
/* An object or a list opens and closes, a string that is a value begins and ends. */
typedef enum { OPENS, CLOSES, BEGINS, CHARACTER, ENDS } moment_t;

enum { LEVELS = 5, DEPTH = 64 };

typedef struct json json_t;
/* While something opens or closes, j->depth is its own depth. `c` comes with CHARACTER. */
typedef void json_event_t(void *context, const json_t *j, moment_t what, uint32_t c);

struct json {
    json_event_t *event;
    void *context;
    enum {
        WANTS_VALUE,
        WANTS_VALUE_OR_END,
        WANTS_NAME,
        WANTS_NAME_OR_END,
        WANTS_COLON,
        WANTS_COMMA_OR_END,
        IN_WORD, /* A number, true, false or null. */
        IN_STRING,
        IN_ESCAPE,
        IN_HEX,
        OVER,
    } state;
    bool broken;
    bool naming; /* The string is a name. */
    uint8_t depth;
    uint8_t left; /* Digits of \u or bytes of a character still to come. */
    uint8_t size; /* Of `word`, more when it did not fit. */
    char word[16];
    uint32_t code, least, high;
    uint64_t lists;         /* A bit for each depth: a list, not an object. */
    uint8_t at[LEVELS + 1]; /* The last name on each depth from 1. */
};

static void json_start(json_t *j, json_event_t *event, void *context)
{
    *j = (json_t){.event = event, .context = context};
}
/* One whole document has gone by. */
static bool json_whole(const json_t *j)
{
    return j->state == OVER && !j->broken;
}
static bool json_list(const json_t *j)
{
    return j->lists >> (j->depth - 1) & 1;
}

static void json_character(json_t *j, uint32_t c)
{
    if (!j->naming)
        j->event(j->context, j, CHARACTER, c);
    else if (j->size < sizeof j->word)
        j->word[j->size++] = c < 0x80 ? (char)c : '?';
}
/* Half of a pair that waited for the other one in vain. */
static void json_lone(json_t *j)
{
    if (j->high)
        json_character(j, 0xfffd);
    j->high = 0;
}
/* Joins the two halves that \u has for the characters beyond U+FFFF. */
static void json_escaped(json_t *j, uint32_t c)
{
    bool low = c >= 0xdc00 && c < 0xe000;
    if (low && j->high) {
        c = 0x10000 + ((j->high & 0x3ff) << 10) + (c & 0x3ff);
        j->high = 0;
        json_character(j, c);
        return;
    }
    json_lone(j);
    if (c >= 0xd800 && c < 0xdc00)
        j->high = c;
    else
        json_character(j, low ? 0xfffd : c);
}
static void json_value_ends(json_t *j)
{
    j->state = j->depth ? WANTS_COMMA_OR_END : OVER;
}
static name_t json_name(const json_t *j)
{
    static const struct {
        char text[16];
        uint8_t name;
    } names[] = {
        {"url", URL},
        {"title", TITLE},
        {"extract", EXTRACT},
        {"value", VALUE},
        {"query", QUERY},
        {"pages", PAGES},
        {"pageprops", PAGEPROPS},
        {"disambiguation", DISAMBIGUATION},
        {"headline", HEADLINE},
        {"articleBody", ARTICLE_BODY},
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++)
        if (strlen(names[i].text) == j->size && !memcmp(names[i].text, j->word, j->size))
            return names[i].name;
    return OTHER;
}
static void json_in_string(json_t *j, uint8_t b)
{
    if (j->left) {
        if ((b & 0xc0) == 0x80) {
            j->code = j->code << 6 | (b & 63);
            if (!--j->left)
                json_character(j, j->code < j->least || j->code > 0x10ffff ||
                                          (j->code >= 0xd800 && j->code < 0xe000)
                                      ? 0xfffd
                                      : j->code);
            return;
        }
        j->left = 0;
        json_character(j, 0xfffd);
    }
    if (b == '\\') {
        j->state = IN_ESCAPE;
        return;
    }
    json_lone(j);
    if (b == '"') {
        if (j->naming) {
            if (j->depth <= LEVELS)
                j->at[j->depth] = (uint8_t)json_name(j);
            j->state = WANTS_COLON;
        } else {
            j->event(j->context, j, ENDS, 0);
            json_value_ends(j);
        }
    } else if (b < 0x80)
        json_character(j, b);
    else if (b < 0xc2 || b > 0xf4)
        json_character(j, 0xfffd);
    else {
        j->left = b < 0xe0 ? 1 : b < 0xf0 ? 2 : 3;
        j->least = j->left == 1 ? 0x80 : j->left == 2 ? 0x800 : 0x10000;
        j->code = b & 0x3fu >> j->left;
    }
}
static void json_open(json_t *j, bool list)
{
    if (j->depth == DEPTH) {
        j->broken = true;
        return;
    }
    uint64_t bit = (uint64_t)1 << j->depth++;
    j->lists = list ? j->lists | bit : j->lists & ~bit;
    if (j->depth <= LEVELS)
        j->at[j->depth] = OTHER;
    j->state = list ? WANTS_VALUE_OR_END : WANTS_NAME_OR_END;
    j->event(j->context, j, OPENS, 0);
}
static bool json_word(uint8_t b)
{
    return (b >= '0' && b <= '9') || (b >= 'a' && b <= 'z') || b == 'E' || b == '-' || b == '+' ||
           b == '.';
}
static bool json_good_word(const json_t *j)
{
    size_t n = j->size;
    if (j->word[0] >= 'a')
        return (n == 4 && (!memcmp(j->word, "true", 4) || !memcmp(j->word, "null", 4))) ||
               (n == 5 && !memcmp(j->word, "false", 5));
    n = n < sizeof j->word ? n : sizeof j->word;
    for (size_t i = 0; i < n; i++)
        if (j->word[i] >= 'a' && j->word[i] != 'e')
            return false;
    return j->word[0] == '-' || (j->word[0] >= '0' && j->word[0] <= '9');
}
static void json_between(json_t *j, uint8_t b)
{
    if (j->state == IN_WORD) {
        if (json_word(b)) {
            if (j->size < sizeof j->word)
                j->word[j->size] = (char)b;
            j->size += j->size < 255;
            return;
        }
        j->broken = !json_good_word(j);
        if (j->broken)
            return;
        json_value_ends(j);
    }
    if (b == ' ' || b == '\n' || b == '\r' || b == '\t')
        return;
    bool value = j->state == WANTS_VALUE || j->state == WANTS_VALUE_OR_END;
    bool name = j->state == WANTS_NAME || j->state == WANTS_NAME_OR_END;
    if (b == '"' && (value || name)) {
        j->state = IN_STRING;
        j->naming = name;
        j->size = 0;
        if (value)
            j->event(j->context, j, BEGINS, 0);
    } else if (value && (b == '{' || b == '['))
        json_open(j, b == '[');
    else if ((b == '}' || b == ']') && j->depth && json_list(j) == (b == ']') &&
             (j->state == WANTS_COMMA_OR_END || j->state == WANTS_VALUE_OR_END ||
              j->state == WANTS_NAME_OR_END)) {
        j->event(j->context, j, CLOSES, 0);
        j->depth--;
        json_value_ends(j);
    } else if (b == ':' && j->state == WANTS_COLON)
        j->state = WANTS_VALUE;
    else if (b == ',' && j->state == WANTS_COMMA_OR_END)
        j->state = json_list(j) ? WANTS_VALUE : WANTS_NAME;
    else if (value && json_word(b)) {
        j->state = IN_WORD;
        j->word[0] = (char)b;
        j->size = 1;
    } else
        j->broken = true;
}
/* After something that is no JSON the rest is not read. */
static void json_feed(json_t *j, const char *p, size_t n)
{
    for (; n-- && !j->broken; p++) {
        uint8_t b = (uint8_t)*p;
        if (j->state == IN_STRING)
            json_in_string(j, b);
        else if (j->state == IN_ESCAPE) {
            static const char from[] = "ntrbf\"\\/", to[] = "\n\t\r\b\f\"\\/";
            const char *at = b ? strchr(from, b) : NULL;
            j->state = IN_STRING;
            if (b == 'u') {
                j->state = IN_HEX;
                j->left = 4;
                j->code = 0;
            } else if (at)
                json_escaped(j, (uint8_t)to[at - from]);
            else
                j->broken = true;
        } else if (j->state == IN_HEX) {
            int c = b >= 'A' && b <= 'F' ? b + 32 : b;
            if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f'))
                j->broken = true;
            j->code = j->code << 4 | ((uint32_t)(c >= 'a' ? c - 'a' + 10 : c - '0') & 15);
            if (!--j->left) {
                j->state = IN_STRING;
                json_escaped(j, j->code);
            }
        } else
            json_between(j, b);
    }
}
