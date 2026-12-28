/* The portal's JSON: what the writer makes of values and of hostile bytes, that it never passes its
 * buffer, and the readers of the code and of key events. Everything written is read back with the
 * reader of components/update, which refuses what is not JSON. */
#include <string.h>

#include "portal/json.h"
#include "portal/settings.h"
#include "sumios/key.h"
#include "test.h"
#include "update/json.h"

static bool any(void *context, const json_t *j, json_kind_t kind, const char *text, size_t size)
{
    (void)j, (void)kind, (void)text, (void)size;
    char *last = context;
    if (text && size < 300)
        memcpy(last, text, size + 1);
    return true;
}

/* Whether `doc` is one JSON document, and the last string or number in it. */
static bool valid(const char *doc, size_t size, char last[300])
{
    json_t j;
    json_start(&j, any, last);
    return json_feed(&j, doc, size) && json_end(&j);
}

/* Whether `doc` is one JSON string of valid UTF-8, checked here on its own: the reader above
 * refuses \u0000, which the writer has to make of a zero byte. */
static bool string_ok(const char *doc, size_t n)
{
    const uint8_t *p = (const uint8_t *)doc;
    if (n < 2 || p[0] != '"' || p[n - 1] != '"')
        return false;
    for (size_t i = 1; i < n - 1;) {
        uint8_t c = p[i];
        if (c == '"' || c < 0x20)
            return false;
        if (c == '\\') {
            if (i + 1 >= n - 1)
                return false;
            uint8_t e = p[i + 1];
            if (e == 'u') {
                if (i + 5 >= n - 1)
                    return false;
                for (int k = 2; k < 6; k++)
                    if (!strchr("0123456789abcdef", p[i + k]) || !p[i + k])
                        return false;
                i += 6;
            } else if (e && strchr("\"\\/bfnrt", e)) {
                i += 2;
            } else {
                return false;
            }
            continue;
        }
        if (c < 0x80) {
            i++;
            continue;
        }
        int len = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 0;
        if (!len || c > 0xf4 || i + (size_t)len > n - 1)
            return false;
        uint32_t v = c & (0x3f >> (len - 1));
        for (int k = 1; k < len; k++) {
            if ((p[i + k] & 0xc0) != 0x80)
                return false;
            v = v << 6 | (p[i + k] & 0x3f);
        }
        static const uint32_t least[] = {0, 0, 0x80, 0x800, 0x10000};
        if (v < least[len] || v > 0x10ffff || (v >= 0xd800 && v <= 0xdfff))
            return false;
        i += (size_t)len;
    }
    return true;
}

/* A document of one string, made of `size` bytes from `text`. */
static size_t one_string(const void *text, size_t size, char *out, size_t out_size)
{
    portal_json_t w;
    portal_json_start(&w, out, out_size);
    portal_json_bytes(&w, text, size);
    return portal_json_end(&w);
}

static void expect_string(const char *in, size_t size, const char *want)
{
    char out[512], last[300];
    size_t n = one_string(in, size, out, sizeof out);
    CHECK_EQ(n, strlen(want));
    if (strcmp(out, want))
        printf("gives %s\n want %s\n", out, want);
    CHECK(!strcmp(out, want));
    CHECK(string_ok(out, n));
    if (!memchr(in, 0, size))
        CHECK(valid(out, n, last));
}

static void writing(void)
{
    char out[512], last[300];
    portal_json_t w;
    portal_json_start(&w, out, sizeof out);
    portal_json_object(&w);
    portal_json_key(&w, "path");
    portal_json_string(&w, "/notes");
    portal_json_key(&w, "entries");
    portal_json_array(&w);
    portal_json_object(&w);
    portal_json_key(&w, "name");
    portal_json_string(&w, "weekend.txt");
    portal_json_key(&w, "dir");
    portal_json_bool(&w, false);
    portal_json_key(&w, "size");
    portal_json_int(&w, 123);
    portal_json_close(&w);
    portal_json_object(&w);
    portal_json_close(&w);
    portal_json_close(&w);
    portal_json_key(&w, "free");
    portal_json_int(&w, 31914983424);
    portal_json_key(&w, "app");
    portal_json_null(&w);
    portal_json_key(&w, "n");
    portal_json_array(&w);
    portal_json_int(&w, INT64_MIN);
    portal_json_int(&w, INT64_MAX);
    portal_json_int(&w, 0);
    portal_json_int(&w, -7);
    portal_json_bool(&w, true);
    portal_json_close(&w);
    portal_json_close(&w);
    size_t n = portal_json_end(&w);
    const char *want = "{\"path\":\"/notes\",\"entries\":[{\"name\":\"weekend.txt\",\"dir\":false,"
                       "\"size\":123},{}],\"free\":31914983424,\"app\":null,\"n\":["
                       "-9223372036854775808,"
                       "9223372036854775807,0,-7,true]}";
    CHECK_EQ(n, strlen(want));
    CHECK(!strcmp(out, want));
    CHECK(valid(out, n, last));

    n = portal_json_error(out, sizeof out, "wait");
    CHECK(n && !strcmp(out, "{\"error\":\"wait\"}"));
    portal_json_start(&w, out, sizeof out);
    portal_json_object(&w);
    portal_json_close(&w);
    CHECK_EQ(portal_json_end(&w), 2);
    CHECK(!strcmp(out, "{}"));

    /* Out of place: a value without a key, a key in an array or with no object, a close too
     * many or missing, two keys in a row, two documents, nothing at all, too deep. */
    portal_json_start(&w, out, sizeof out);
    portal_json_object(&w);
    portal_json_int(&w, 1);
    portal_json_close(&w);
    CHECK_EQ(portal_json_end(&w), 0);
    portal_json_start(&w, out, sizeof out);
    portal_json_array(&w);
    portal_json_key(&w, "a");
    portal_json_close(&w);
    CHECK_EQ(portal_json_end(&w), 0);
    portal_json_start(&w, out, sizeof out);
    portal_json_key(&w, "a");
    CHECK_EQ(portal_json_end(&w), 0);
    portal_json_start(&w, out, sizeof out);
    portal_json_object(&w);
    portal_json_close(&w);
    portal_json_close(&w);
    CHECK_EQ(portal_json_end(&w), 0);
    portal_json_start(&w, out, sizeof out);
    portal_json_object(&w);
    CHECK_EQ(portal_json_end(&w), 0);
    portal_json_start(&w, out, sizeof out);
    portal_json_object(&w);
    portal_json_key(&w, "a");
    portal_json_key(&w, "b");
    portal_json_int(&w, 1);
    portal_json_close(&w);
    CHECK_EQ(portal_json_end(&w), 0);
    portal_json_start(&w, out, sizeof out);
    portal_json_object(&w);
    portal_json_key(&w, "a");
    portal_json_close(&w);
    CHECK_EQ(portal_json_end(&w), 0);
    portal_json_start(&w, out, sizeof out);
    portal_json_int(&w, 1);
    portal_json_int(&w, 2);
    CHECK_EQ(portal_json_end(&w), 0);
    portal_json_start(&w, out, sizeof out);
    CHECK_EQ(portal_json_end(&w), 0);
    portal_json_start(&w, out, sizeof out);
    for (int i = 0; i < PORTAL_JSON_DEPTH; i++)
        portal_json_array(&w);
    for (int i = 0; i < PORTAL_JSON_DEPTH; i++)
        portal_json_close(&w);
    CHECK_EQ(portal_json_end(&w), 2 * PORTAL_JSON_DEPTH);
    portal_json_start(&w, out, sizeof out);
    for (int i = 0; i <= PORTAL_JSON_DEPTH; i++)
        portal_json_array(&w);
    for (int i = 0; i <= PORTAL_JSON_DEPTH; i++)
        portal_json_close(&w);
    CHECK_EQ(portal_json_end(&w), 0);
}

static void escaping(void)
{
    expect_string("", 0, "\"\"");
    expect_string("a\"b\\c/", 6, "\"a\\\"b\\\\c/\"");
    expect_string("\b\f\n\r\t", 5, "\"\\b\\f\\n\\r\\t\"");
    expect_string("\x01\x1f\x7f", 3, "\"\\u0001\\u001f\\u007f\"");
    expect_string("a\0b", 3, "\"a\\u0000b\"");
    expect_string("Łódź \xe2\x82\xac \xf0\x9f\x98\x80", 16,
                  "\"Łódź \xe2\x82\xac \xf0\x9f\x98\x80\"");
    expect_string("\xc2\x80\xef\xbf\xbf\xf4\x8f\xbf\xbf", 9,
                  "\"\xc2\x80\xef\xbf\xbf\xf4\x8f\xbf\xbf\"");
    /* U+2028 passes: it is JSON, and the web parses, it does not eval. */
    expect_string("\xe2\x80\xa8", 3, "\"\xe2\x80\xa8\"");

    /* Not UTF-8: one U+FFFD for each piece that could not become a character. */
#define FFFD "\xef\xbf\xbd"
    expect_string("\x80", 1, "\"" FFFD "\"");
    expect_string("\xff\xfe", 2, "\"" FFFD FFFD "\"");
    expect_string("a\xc3", 2, "\"a" FFFD "\"");
    expect_string("\xc3(", 2, "\"" FFFD "(\"");
    expect_string("\xe2\x82", 2, "\"" FFFD "\"");
    expect_string("\xe2\x82z", 3, "\"" FFFD "z\"");
    expect_string("\xc0\xaf", 2, "\"" FFFD FFFD "\"");
    expect_string("\xe0\x80\xaf", 3, "\"" FFFD FFFD FFFD "\"");
    expect_string("\xed\xa0\x80", 3, "\"" FFFD FFFD FFFD "\"");
    expect_string("\xf4\x90\x80\x80", 4, "\"" FFFD FFFD FFFD FFFD "\"");
    expect_string("\xf0\x9f\x98", 3, "\"" FFFD "\"");
    expect_string("\xf0\x9f\x98\"", 4, "\"" FFFD "\\\"\"");
    expect_string("\xf8\x88\x80\x80\x80", 5, "\"" FFFD FFFD FFFD FFFD FFFD "\"");

    /* Keys are escaped as well. */
    char out[64];
    portal_json_t w;
    portal_json_start(&w, out, sizeof out);
    portal_json_object(&w);
    portal_json_key(&w, "a\"\n\xff");
    portal_json_int(&w, 1);
    portal_json_close(&w);
    CHECK(portal_json_end(&w) && !strcmp(out, "{\"a\\\"\\n" FFFD "\":1}"));

    /* Every pair of bytes, then random runs: always JSON, and what it reads back is the same bytes
     * where they were UTF-8. */
    char doc[4096], last[300];
    for (int a = 0; a < 256; a++) {
        for (int b = 0; b < 256; b++) {
            uint8_t in[2] = {(uint8_t)a, (uint8_t)b};
            size_t n = one_string(in, 2, doc, sizeof doc);
            CHECK(n > 0);
            CHECK(string_ok(doc, n));
        }
    }
    uint64_t state = 99;
    for (int round = 0; round < 20000; round++) {
        uint8_t in[200];
        size_t size = (size_t)(state % sizeof in);
        for (size_t i = 0; i < size; i++) {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            in[i] = (uint8_t)state;
            if (state & 0x100) /* Mostly text, some of it in UTF-8. */
                in[i] = (uint8_t)(state & 0x200 ? 0x20 + (state >> 20) % 95
                                                : 0x80 | (state >> 20 & 0x3f));
        }
        size_t n = one_string(in, size, doc, sizeof doc);
        CHECK(n > 0 && string_ok(doc, n));
        bool utf8 = true;
        for (size_t i = 0; i < n; i++)
            utf8 &= (uint8_t)doc[i] >= 0x20;
        CHECK(utf8);
        state += (uint64_t)round;
    }
    /* Valid UTF-8 comes back as it was, through the escapes. */
    static const char text[] = "zażółć \"gęślą\" \\ jaźń\n\t\x01 \xf0\x9f\x98\x80 /";
    size_t n = one_string(text, sizeof text - 1, doc, sizeof doc);
    CHECK(valid(doc, n, last));
    CHECK(!strcmp(last, text));
}

static void limits(void)
{
    /* Every size of buffer: the document fits or the writer says no, and never writes past. */
    static const char *want = "{\"name\":\"\xc5\x81\\u0001" FFFD "\",\"n\":[1,-22]}";
    size_t full = strlen(want);
    for (size_t size = 0; size <= full + 1; size++) {
        char out[64];
        memset(out, '#', sizeof out);
        portal_json_t w;
        portal_json_start(&w, out, size);
        portal_json_object(&w);
        portal_json_key(&w, "name");
        portal_json_string(&w, "\xc5\x81\x01\xff");
        portal_json_key(&w, "n");
        portal_json_array(&w);
        portal_json_int(&w, 1);
        portal_json_int(&w, -22);
        portal_json_close(&w);
        portal_json_close(&w);
        size_t n = portal_json_end(&w);
        CHECK_EQ(n, size >= full ? full : 0);
        if (n)
            CHECK(!memcmp(out, want, full));
        for (size_t i = size; i < sizeof out; i++)
            CHECK(out[i] == '#' || (i == full && size > full && out[i] == 0));
    }
}

static void codes(void)
{
    char code[PORTAL_CODE_MAX + 1];
    size_t n;
#define READ(s) portal_read_code(s, strlen(s), code, &n)
    CHECK(READ("{\"code\":\"123456\"}") && n == 6 && !strcmp(code, "123456"));
    CHECK(READ(" { \"x\" : [1, {\"code\": 5}], \"code\" : \"000001\" , \"y\":null} ") &&
          !strcmp(code, "000001"));
    CHECK(READ("{\"code\":\"\"}") && n == 0);
    CHECK(READ("{\"code\":\"\\u0031\\u0032\"}") && !strcmp(code, "12"));
    CHECK(READ("{\"code\":\"123456789012345\"}") && n == 15);
    CHECK(!READ("{\"code\":\"1234567890123456\"}"));
    CHECK(!READ("{\"code\":123456}"));
    CHECK(!READ("{\"code\":null}"));
    CHECK(!READ("{\"code\":[\"123456\"]}"));
    CHECK(!READ("{\"code\":{\"code\":\"123456\"}}"));
    CHECK(!READ("{\"code\":\"1\",\"code\":\"2\"}"));
    CHECK(!READ("{}"));
    CHECK(!READ("{\"Code\":\"123456\"}"));
    CHECK(!READ("[\"123456\"]"));
    CHECK(!READ("\"123456\""));
    CHECK(!READ("{\"code\":\"123456\"} {}"));
    CHECK(!READ("{\"code\":\"123456\""));
    CHECK(!READ("{\"code\":\"123456\",}"));
    CHECK(!READ(""));
    CHECK(!READ("code=123456"));
    CHECK(!portal_read_code("{\"code\":\"12\0\"}", 13, code, &n));
    /* An escaped zero would cut the code short, so the reader refuses it. */
    CHECK(!READ("{\"code\":\"12\\u00003456\"}"));
#undef READ
}

static void forms(void)
{
    char name[8], word[17];
    portal_field_t f[] = {{.name = "name", .text = name, .room = sizeof name},
                          {.name = "password", .text = word, .room = sizeof word},
                          {.name = "keep"}};
#define FORM(s) portal_read_form(s, strlen(s), f, 3)
    CHECK(FORM("{\"name\":\"Ola\",\"password\":\"a \\\"b\\\" \\u0142\",\"keep\":true}"));
    CHECK(f[0].given && f[0].size == 3 && !strcmp(name, "Ola"));
    CHECK(f[1].given && f[1].size == 8 && !strcmp(word, "a \"b\" \xc5\x82"));
    CHECK(f[2].given && f[2].yes);
    CHECK(FORM("{\"password\":\"\\ud83d\\ude00\"}") && f[1].size == 4 && !strcmp(word, "\xf0\x9f\x98\x80"));
    /* What is missing, and what another object or key has. */
    CHECK(FORM("{\"x\":{\"name\":\"no\"},\"keep\":false,\"Name\":1}"));
    CHECK(!f[0].given && !*name && !f[1].given && !*word && f[2].given && !f[2].yes);
    CHECK(FORM("{}") && !f[2].given);
    /* The longest that fits, and the next one, which is told by its size. */
    CHECK(FORM("{\"name\":\"1234567\"}") && f[0].size == 7 && !strcmp(name, "1234567"));
    CHECK(FORM("{\"name\":\"12345678\"}") && f[0].given && f[0].size == 8 && !*name);
    static const char *const bad[] = {
        "", "[]", "\"name\"", "{\"name\":\"Ola\"", "{\"name\":1}", "{\"name\":null}", "{\"name\":[\"Ola\"]}",
        "{\"name\":{\"name\":\"Ola\"}}", "{\"keep\":\"true\"}", "{\"keep\":1}", "{\"name\":\"a\\u0000b\"}",
        "{\"name\":\"a\",\"name\":\"b\"}", "{\"password\":\"secret\",\"keep\":true} {}",
        "{\"password\":\"secret\",\"keep\":null}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        CHECK(!FORM(bad[i]));
        for (size_t k = 0; k < sizeof word; k++)
            CHECK(!word[k]);
        CHECK(!*name && !f[0].given && !f[1].given && !f[2].given);
    }
#undef FORM
}

/* A pairing body that is an object counts as a wrong code; anything else is a bad request. */
static void objects(void)
{
#define OBJECT(s) portal_json_is_object(s, strlen(s))
    CHECK(OBJECT("{}"));
    CHECK(OBJECT(" {\"code\":123456} "));
    CHECK(OBJECT("{\"code\":\"1\",\"code\":\"2\"}"));
    CHECK(OBJECT("{\"a\":[1,{\"b\":null}]}"));
    CHECK(!OBJECT(""));
    CHECK(!OBJECT("[]"));
    CHECK(!OBJECT("\"123456\""));
    CHECK(!OBJECT("123456"));
    CHECK(!OBJECT("{} {}"));
    CHECK(!OBJECT("{\"code\":"));
    CHECK(!OBJECT("code=123456"));
#undef OBJECT
}

static void keys(void)
{
    uint16_t code;
    uint8_t held, kind;
#define READ(s) portal_read_key(s, strlen(s), &code, &held, &kind)
    CHECK(READ("{\"key\":97,\"held\":0,\"kind\":\"press\"}") && code == 'a' && held == 0 &&
          kind == OS_PRESS);
    CHECK(READ("{\"kind\":\"release\",\"held\":17,\"key\":63232,\"extra\":[1]}") &&
          code == OS_KEY_UP && held == (OS_SHIFT | OS_FN) && kind == OS_RELEASE);
    CHECK(READ("{\"key\":261,\"held\":4,\"kind\":\"repeat\"}") && code == 0x105 &&
          kind == OS_REPEAT);
    CHECK(READ("{\"key\":65535,\"held\":31,\"kind\":\"press\"}") && code == 65535 && held == 31);
    CHECK(!READ("{\"key\":65536,\"held\":0,\"kind\":\"press\"}"));
    CHECK(!READ("{\"key\":0,\"held\":0,\"kind\":\"press\"}"));
    CHECK(!READ("{\"key\":-1,\"held\":0,\"kind\":\"press\"}"));
    CHECK(!READ("{\"key\":9.5,\"held\":0,\"kind\":\"press\"}"));
    CHECK(!READ("{\"key\":\"97\",\"held\":0,\"kind\":\"press\"}"));
    CHECK(!READ("{\"key\":97,\"held\":32,\"kind\":\"press\"}"));
    CHECK(!READ("{\"key\":97,\"held\":0,\"kind\":\"down\"}"));
    CHECK(!READ("{\"key\":97,\"held\":0,\"kind\":1}"));
    CHECK(!READ("{\"key\":97,\"held\":0}"));
    CHECK(!READ("{\"key\":97,\"kind\":\"press\"}"));
    CHECK(!READ("{\"held\":0,\"kind\":\"press\"}"));
    CHECK(!READ("{\"key\":97,\"key\":98,\"held\":0,\"kind\":\"press\"}"));
    CHECK(!READ("[97,0,\"press\"]"));
    CHECK(!READ("{\"key\":97,\"held\":0,\"kind\":\"press\""));
#undef READ
}

static const char *test_city(const char *language, int i)
{
    return i ? NULL : !strcmp(language, "pl") ? "Warszawa" : "Warsaw";
}

static void settings(void)
{
    portal_settings_t p;
#define READ(s) portal_read_settings(s, strlen(s), &p)
    CHECK(!READ("{}"));
    CHECK(!READ("{\"volume\":1}"));
    CHECK(!READ("{\"version\":1}"));
    CHECK(!READ("{\"version\":1,\"volume\":11}"));
    CHECK(!READ("{\"version\":1,\"brightness\":0}"));
    CHECK(!READ("{\"version\":1,\"volume\":0,\"volume\":3}"));
    CHECK(!READ("{\"version\":1,\"wifi\":false}"));
    CHECK(!READ("{\"version\":1,\"done\":true}"));
    CHECK(!READ("{\"version\":1,\"language\":\"xx\"}"));
    CHECK(!READ("{\"version\":1,\"language\":1}"));
    CHECK(!READ("{\"version\":1,\"automatic\":1}"));
    CHECK(!READ("{\"version\":1,\"face\":{}}"));
    CHECK(READ("{\"version\":2,\"volume\":0,\"language\":\"pl\",\"always_on\":true}"));
    CHECK(p.value[PS_VERSION] == 2 && p.value[PS_LANGUAGE] == 1 && p.value[PS_ALWAYS_ON]);
    CHECK(p.fields & (1u << PS_VOLUME));
    CHECK(!(p.fields & (1u << PS_BRIGHTNESS)));
    char out[512], last[300];
    p.vpn = "portal";
    size_t n = portal_settings_json(out, sizeof out, &p, test_city);
    CHECK(n && valid(out, n, last) && !strcmp(last, "Warszawa"));
    CHECK(!portal_settings_json(out, 10, &p, test_city));
    /* Every language is read and written back. */
    for (int i = 0; i < PORTAL_LANGUAGES; i++) {
        char text[64];
        snprintf(text, sizeof text, "{\"version\":1,\"language\":\"%s\"}", portal_languages[i]);
        CHECK(portal_language(portal_languages[i]) == i && READ(text) && (int)p.value[PS_LANGUAGE] == i);
        CHECK(portal_settings_json(out, sizeof out, &p, test_city));
        snprintf(text, sizeof text, "\"language\":\"%s\"", portal_languages[i]);
        CHECK(strstr(out, text));
    }
    CHECK(portal_language("xx") == -1);
    /* Only what the device has. */
    p = (portal_settings_t){.value = {7, 0, 8, 9}, .lacks = ~0u << PS_VOLUME, .accounts = true, .networks = true};
    n = portal_settings_json(out, sizeof out, &p, test_city);
    static const char some[] = "{\"version\":7,\"language\":\"en\",\"brightness\":8,\"accounts\":true,\"networks\":true,\"cities\":[\"Warsaw\"]}";
    CHECK(n == sizeof some - 1 && !memcmp(out, some, n));
#undef READ
}

int main(void)
{
    settings();
    writing();
    escaping();
    limits();
    codes();
    forms();
    objects();
    keys();
    TEST_END();
}
