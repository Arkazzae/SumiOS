/* The few members of an answer that the app needs, out of JSON that arrives in pieces cut anywhere.
 *
 * A string can be as long as an article, so it comes out character by character. Objects are not
 * told apart: in the answers of Wikipedia the names below mean the same wherever they stand. */
#pragma once
#include "plain.h"

typedef enum { OTHER, NUMBER, NAME, ABOUT, EXTRACT, PAGES, PROBLEM } member_t;
typedef enum { BEGINS, CHARACTER, ENDS } moment_t;
/* For NUMBER `c` is the number and comes with ENDS, for PAGES and PROBLEM there is only BEGINS. */
typedef void member_event_t(void *context, member_t m, moment_t what, uint32_t c);

typedef struct {
    member_event_t *event;
    void *context;
    enum { OUTSIDE, STRING, ESCAPE, HEX } state;
    member_t member; /* Whose value comes next or is being read. */
    char name[12];
    uint8_t name_size;
    bool value; /* The string is the value of `member`, not a name. */
    bool digits, opened;
    uint16_t depth;
    uint8_t left; /* Digits of \u or bytes of a character still to come. */
    uint32_t code, least, high, number;
} members_t;

static void members_start(members_t *m, member_event_t *event, void *context)
{
    *m = (members_t){.event = event, .context = context};
}
/* One whole document has gone by. */
static bool members_end(const members_t *m)
{
    return m->opened && !m->depth && m->state == OUTSIDE;
}

static void character(members_t *m, uint32_t c)
{
    if (m->value)
        m->event(m->context, m->member, CHARACTER, c);
    else if (m->name_size < sizeof m->name)
        m->name[m->name_size++] = c < 0x80 ? (char)c : '?';
}
/* Joins the two halves that \u has for the characters beyond U+FFFF. */
static void half(members_t *m, uint32_t c)
{
    if (m->high) {
        uint32_t high = m->high;
        m->high = 0;
        if (c >= 0xdc00 && c < 0xe000) {
            character(m, 0x10000 + ((high & 0x3ff) << 10) + (c & 0x3ff));
            return;
        }
        character(m, 0xfffd);
    }
    if (c >= 0xd800 && c < 0xdc00)
        m->high = c;
    else
        character(m, c >= 0xdc00 && c < 0xe000 ? 0xfffd : c);
}
static void in_string(members_t *m, uint8_t b)
{
    if (m->left) {
        if ((b & 0xc0) == 0x80) {
            m->code = m->code << 6 | (b & 63);
            if (!--m->left)
                half(m, m->code < m->least || m->code > 0x10ffff ? 0xfffd : m->code);
            return;
        }
        m->left = 0;
        half(m, 0xfffd);
    }
    if (b == '\\')
        m->state = ESCAPE;
    else if (b == '"') {
        if (m->high)
            half(m,
                 0); /* Becomes the sign for a broken character and a zero, which is not shown. */
        m->state = OUTSIDE;
        if (m->value) {
            m->event(m->context, m->member, ENDS, 0);
            m->member = OTHER;
            m->value = false;
        }
    } else if (b < 0x80)
        half(m, b);
    else if (b < 0xc2 || b > 0xf4)
        half(m, 0xfffd);
    else {
        m->left = b < 0xe0 ? 1 : b < 0xf0 ? 2 : 3;
        m->least = m->left == 1 ? 0x80 : m->left == 2 ? 0x800 : 0x10000;
        m->code = b & 0x3fu >> m->left;
    }
}
static member_t member_named(const members_t *m)
{
    static const struct {
        char name[12];
        member_t member;
    } known_names[] = {
        {"id", NUMBER},       {"pageid", NUMBER}, {"title", NAME},    {"description", ABOUT},
        {"extract", EXTRACT}, {"pages", PAGES},   {"error", PROBLEM}, {"errorKey", PROBLEM},
    };
    for (size_t i = 0; i < sizeof known_names / sizeof *known_names; i++)
        if (strlen(known_names[i].name) == m->name_size &&
            !memcmp(known_names[i].name, m->name, m->name_size))
            return known_names[i].member;
    return OTHER;
}
static void outside(members_t *m, uint8_t b)
{
    if (m->digits && (b < '0' || b > '9')) {
        m->event(m->context, NUMBER, ENDS, m->number);
        m->digits = false;
    }
    if (b == '"') {
        m->state = STRING;
        m->value = m->member == NAME || m->member == ABOUT || m->member == EXTRACT;
        m->name_size = 0;
        if (m->value)
            m->event(m->context, m->member, BEGINS, 0);
    } else if (b == ':') {
        m->member = member_named(m);
        m->number = 0;
        if (m->member == PAGES || m->member == PROBLEM)
            m->event(m->context, m->member, BEGINS, 0);
    } else if (b == '{' || b == '[') {
        m->depth++;
        m->opened = true;
        m->member = OTHER;
    } else if (b == '}' || b == ']') {
        if (m->depth)
            m->depth--;
        m->member = OTHER;
    } else if (b == ',')
        m->member = OTHER;
    else if (b >= '0' && b <= '9' && m->member == NUMBER) {
        m->number = m->number * 10 + b - '0';
        m->digits = true;
    }
}
static void members_feed(members_t *m, const char *p, size_t n)
{
    for (; n--; p++) {
        uint8_t b = (uint8_t)*p;
        if (m->state == OUTSIDE)
            outside(m, b);
        else if (m->state == STRING)
            in_string(m, b);
        else if (m->state == ESCAPE) {
            static const char from[] = "ntrbf", to[] = "\n\t\r\b\f";
            const char *at = b ? strchr(from, b) : NULL;
            m->state = STRING;
            if (b == 'u') {
                m->state = HEX;
                m->left = 4;
                m->code = 0;
            } else
                half(m, at ? (uint8_t)to[at - from] : b);
        } else {
            int c = lower(b);
            m->code = m->code << 4 | (uint32_t)(c >= 'a' ? c - 'a' + 10 : c - '0');
            if (!--m->left) {
                m->state = STRING;
                half(m, m->code & 0xffff);
            }
        }
    }
}
