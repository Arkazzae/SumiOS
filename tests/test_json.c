/* The JSON reader: what it reports, in pieces of every size, at its limits, and against a slow
 * reader written here on mutated and random input. */
#include <stdint.h>
#include <string.h>

#include "test.h"
#include "update/json.h"

/* What the events said, as one line: the level, the place and the value of each. */
typedef struct {
    char log[2048];
    size_t len;
    int stop_after; /* Events, or -1. */
} seen_t;

static bool record(void *context, const json_t *j, json_kind_t kind, const char *text, size_t size)
{
    static const char *const kinds[] = {"s", "n", "true", "false", "null", "{", "[", "end"};
    seen_t *s = context;
    char place[48] = "";
    if (j->depth && *json_key(j))
        snprintf(place, sizeof place, "%s", json_key(j));
    else if (j->depth)
        snprintf(place, sizeof place, "#%u", j->index[j->depth]);
    s->len += (size_t)snprintf(s->log + s->len, sizeof s->log - s->len, "%d%s:%s%s%.*s ", j->depth,
                               place, kinds[kind], text ? "=" : "", (int)size, text ? text : "");
    CHECK(!text || strlen(text) == size);
    return s->stop_after < 0 || s->stop_after-- > 0;
}

/* Reads `doc` in pieces of `piece` bytes, 0 for all at once. */
static bool read_doc(const char *doc, size_t size, size_t piece, seen_t *s)
{
    json_t j;
    *s = (seen_t){.stop_after = -1};
    json_start(&j, record, s);
    bool ok = true;
    for (size_t at = 0; at < size && ok; at += piece ? piece : size) {
        size_t n = piece && size - at > piece ? piece : size - at;
        ok = json_feed(&j, doc + at, n);
    }
    return json_end(&j) && ok;
}

static bool valid(const char *doc)
{
    seen_t s;
    return read_doc(doc, strlen(doc), 0, &s);
}

static void expect(const char *doc, const char *log)
{
    seen_t whole, piece;
    CHECK(read_doc(doc, strlen(doc), 0, &whole));
    if (strcmp(whole.log, log))
        printf("%s\n  gives %s\n  want  %s\n", doc, whole.log, log);
    CHECK(!strcmp(whole.log, log));
    for (size_t n = 1; n < 8; n++) {
        CHECK(read_doc(doc, strlen(doc), n, &piece));
        CHECK(!strcmp(piece.log, whole.log));
    }
}

static void events(void)
{
    expect("{}", "0:{ 0:end ");
    expect(" [ ] ", "0:[ 0:end ");
    expect("12", "0:n=12 ");
    expect("-0.5e+10", "0:n=-0.5e+10 ");
    expect("\"x\"", "0:s=x ");
    expect("{\"a\":1,\"b\":[true,false,null],\"c\":{\"d\":\"e\"}}",
           "0:{ 1a:n=1 1b:[ 2#0:true 2#1:false 2#2:null 1b:end 1c:{ 2d:s=e 1c:end 0:end ");
    expect("[[1],[2,3]]", "0:[ 1#0:[ 2#0:n=1 1#0:end 1#1:[ 2#0:n=2 2#1:n=3 1#1:end 0:end ");
    expect("\"\\\"\\\\\\/\\b\\f\\n\\r\\t\"", "0:s=\"\\/\b\f\n\r\t ");
    expect("\"\\u00e9\\u20AC\\ud83d\\ude00\"", "0:s=\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80 ");
    expect("\"\xc5\xbc\"", "0:s=\xc5\xbc ");
    expect("{\"\":0}", "0:{ 1#0:n=0 0:end ");
}

static void refusals(void)
{
    static const char *const bad[] = {
        "",
        " ",
        "{",
        "[",
        "}",
        "]",
        "[1,]",
        "{\"a\":1,}",
        "{\"a\"}",
        "{\"a\" 1}",
        "{1:2}",
        "[1 2]",
        "01",
        "1.",
        ".5",
        "+1",
        "-",
        "1e",
        "1e+",
        "--1",
        "0x10",
        "tru",
        "nul",
        "True",
        "\"abc",
        "\"\\x\"",
        "\"\\u12\"",
        "\"\\u12g4\"",
        "\"\\u0000\"",
        "\"\\ud800\"",
        "\"\\ud800x\"",
        "\"\\ud800\\u0041\"",
        "\"\\udc00\"",
        "\"a\nb\"",
        "\"\t\"",
        "1 2",
        "{}{}",
        "[]x",
        "{\"a\":1}}",
        "[1]]",
        "nulll",
        "{\"a\":}",
        "[,1]",
        "{,}",
        "\"\\ud83d\\\"",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        if (valid(bad[i]))
            printf("took %s\n", bad[i]);
        CHECK(!valid(bad[i]));
    }
}

static void limits(void)
{
    char doc[1024];
    /* Eight levels hold, nine do not. */
    CHECK(valid("[[[[[[[[1]]]]]]]]"));
    CHECK(!valid("[[[[[[[[[1]]]]]]]]]"));
    CHECK(valid("{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":1}}}}}}}}"));
    CHECK(!valid("{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":1}}}}}}}}}"));
    /* Keys of 31 bytes and texts of 255, a two-byte character counting two. */
    for (int key = 30; key <= 33; key++) {
        for (int text = 253; text <= 257; text++) {
            char *p = doc;
            *p++ = '{', *p++ = '"';
            for (int i = 0; i < key; i++)
                *p++ = 'k';
            *p++ = '"', *p++ = ':', *p++ = '"';
            for (int i = 0; i < text; i++)
                *p++ = i % 2 ? '\x8c' : '\xc5';
            strcpy(p, "\"}");
            CHECK_EQ(valid(doc), key <= JSON_KEY_MAX && text <= JSON_TEXT_MAX);
        }
    }
    /* One escape is one byte of the limit, or the bytes it becomes. */
    strcpy(doc, "\"");
    for (int i = 0; i < 85; i++)
        strcat(doc, "\\u20ac");
    strcat(doc, "\"");
    CHECK(valid(doc));
    doc[strlen(doc) - 1] = 0;
    strcat(doc, "x\"");
    CHECK(!valid(doc));
    /* Long numbers too. */
    memset(doc, '1', 256);
    doc[256] = 0;
    CHECK(!valid(doc));
    doc[255] = 0;
    CHECK(valid(doc));
}

static void stopping(void)
{
    json_t j;
    seen_t s = {.stop_after = 2};
    json_start(&j, record, &s);
    CHECK(!json_feed(&j, "[1,2,3]", 7));
    CHECK(!json_feed(&j, "", 0));
    CHECK(!json_end(&j));
    CHECK(!strcmp(s.log, "0:[ 1#0:n=1 1#1:n=2 "));
}

static void whole_numbers(void)
{
    uint32_t v = 7;
    CHECK(json_whole("0", 0, &v) && v == 0);
    CHECK(json_whole("4294967295", UINT32_MAX, &v) && v == UINT32_MAX);
    CHECK(!json_whole("4294967296", UINT32_MAX, &v));
    CHECK(!json_whole("99999999999", UINT32_MAX, &v));
    CHECK(json_whole("255", 255, &v) && v == 255);
    CHECK(!json_whole("256", 255, &v));
    CHECK(!json_whole("5", 1, &v));
    CHECK(!json_whole("01", 255, &v));
    CHECK(!json_whole("-1", 255, &v));
    CHECK(!json_whole("1.0", 255, &v));
    CHECK(!json_whole("1e2", 255, &v));
    CHECK(!json_whole("", 255, &v));
}

/* --- A slow reader with the same limits, as plain recursion over the whole text. --- */

typedef struct {
    const char *p, *end;
} slow_t;

static void blank(slow_t *r)
{
    while (r->p < r->end && strchr(" \t\r\n", *r->p) && *r->p)
        r->p++;
}

static bool eat(slow_t *r, char c)
{
    blank(r);
    if (r->p < r->end && *r->p == c) {
        r->p++;
        return true;
    }
    return false;
}

static int hex4(slow_t *r)
{
    int v = 0;
    for (int i = 0; i < 4; i++, r->p++) {
        if (r->p >= r->end || !strchr("0123456789abcdefABCDEF", *r->p) || !*r->p)
            return -1;
        char c = *r->p;
        v = v * 16 + (c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
    }
    return v;
}

static bool slow_string(slow_t *r, int max)
{
    int bytes = 0;
    if (!eat(r, '"'))
        return false;
    while (r->p < r->end && *r->p != '"') {
        unsigned char c = (unsigned char)*r->p++;
        if (c < 0x20)
            return false;
        if (c != '\\') {
            bytes++;
            continue;
        }
        if (r->p >= r->end)
            return false;
        c = (unsigned char)*r->p++;
        if (c != 'u') {
            if (!c || !strchr("\"\\/bfnrt", c))
                return false;
            bytes++;
            continue;
        }
        int u = hex4(r);
        if (u <= 0 || (u >= 0xdc00 && u <= 0xdfff))
            return false;
        if (u >= 0xd800 && u <= 0xdbff) {
            if (r->end - r->p < 2 || r->p[0] != '\\' || r->p[1] != 'u')
                return false;
            r->p += 2;
            int low = hex4(r);
            if (low < 0xdc00 || low > 0xdfff)
                return false;
            bytes += 4;
        } else {
            bytes += u < 0x80 ? 1 : u < 0x800 ? 2 : 3;
        }
    }
    return r->p++ < r->end && bytes <= max;
}

static bool slow_digits(slow_t *r)
{
    const char *start = r->p;
    while (r->p < r->end && *r->p >= '0' && *r->p <= '9')
        r->p++;
    return r->p > start;
}

static bool slow_number(slow_t *r)
{
    const char *start = r->p;
    if (r->p < r->end && *r->p == '-')
        r->p++;
    if (r->p < r->end && *r->p == '0')
        r->p++;
    else if (!slow_digits(r))
        return false;
    if (r->p < r->end && *r->p == '.' && (r->p++, !slow_digits(r)))
        return false;
    if (r->p < r->end && (*r->p == 'e' || *r->p == 'E')) {
        r->p++;
        if (r->p < r->end && (*r->p == '+' || *r->p == '-'))
            r->p++;
        if (!slow_digits(r))
            return false;
    }
    return r->p - start <= JSON_TEXT_MAX;
}

static bool slow_value(slow_t *r, int depth)
{
    blank(r);
    if (r->p >= r->end)
        return false;
    char c = *r->p;
    if (c == '{' || c == '[') {
        if (depth == JSON_DEPTH)
            return false;
        r->p++;
        char close = c == '{' ? '}' : ']';
        if (eat(r, close))
            return true;
        do {
            if (c == '{' && (!slow_string(r, JSON_KEY_MAX) || !eat(r, ':')))
                return false;
            if (!slow_value(r, depth + 1))
                return false;
        } while (eat(r, ','));
        return eat(r, close);
    }
    if (c == '"')
        return slow_string(r, JSON_TEXT_MAX);
    static const char *const words[] = {"true", "false", "null"};
    for (int i = 0; i < 3; i++) {
        size_t n = strlen(words[i]);
        if ((size_t)(r->end - r->p) >= n && !memcmp(r->p, words[i], n)) {
            r->p += n;
            return true;
        }
    }
    return slow_number(r);
}

static bool slow(const char *doc, size_t size)
{
    slow_t r = {doc, doc + size};
    if (!slow_value(&r, 0))
        return false;
    blank(&r);
    return r.p == r.end;
}

static uint32_t seed = 12345;

static uint32_t next_random(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

/* Small changes to good documents, and plain noise, read in random pieces. */
static void against_slow(void)
{
    static const char *const seeds[] = {
        "{\"format\":1,\"version\":\"1.4.3\",\"notes\":[\"a\",\"b\"],\"size\":-1.5e3}",
        "[true,false,null,{\"a\":[0,{}]},\"\\u00e9\\ud83d\\ude00\"]",
        "{\"k\":\"\\n\\\"\",\"x\":[[[[[[1]]]]]]}",
        "-0.25E-7",
    };
    static const char alphabet[] = "{}[]\":,0123456789.-+eEtrufalsn \\u\xc5\x01"
                                   "dD";
    char doc[160];
    int agree = 0;
    for (int round = 0; round < 60000; round++) {
        size_t size;
        if (round % 5 == 4) {
            size = next_random() % 24;
            for (size_t i = 0; i < size; i++)
                doc[i] = alphabet[next_random() % (sizeof alphabet - 1)];
        } else {
            const char *from = seeds[round % 4];
            size = strlen(from);
            memcpy(doc, from, size);
            for (int changes = 1 + next_random() % 3; changes--;) {
                size_t at = next_random() % (size + 1);
                char c = alphabet[next_random() % (sizeof alphabet - 1)];
                int how = next_random() % 3;
                if (how == 0 && size < sizeof doc - 1) {
                    memmove(doc + at + 1, doc + at, size - at);
                    doc[at] = c;
                    size++;
                } else if (how == 1 && at < size) {
                    memmove(doc + at, doc + at + 1, size - at - 1);
                    size--;
                } else if (at < size) {
                    doc[at] = c;
                }
            }
        }
        seen_t s;
        bool fast = read_doc(doc, size, 1 + next_random() % 9, &s);
        bool want = slow(doc, size);
        if (fast != want)
            printf("%s: %.*s\n", want ? "refused" : "took", (int)size, doc);
        CHECK_EQ(fast, want);
        agree += want;
    }
    /* The changes leave enough documents whole to mean something. */
    CHECK(agree > 3000);
}

int main(void)
{
    events();
    refusals();
    limits();
    stopping();
    whole_numbers();
    against_slow();
    TEST_END();
}
