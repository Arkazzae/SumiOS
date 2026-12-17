/* .m3u and .pls lists as people write them, and text from strangers. */
#include <stdint.h>
#include <string.h>

#include "player/playlist.h"
#include "test.h"

/* Strict UTF-8, written again here so that a mistake in playlist.c cannot hide itself. */
static bool valid(const char *text)
{
    const uint8_t *s = (const uint8_t *)text;
    while (*s) {
        unsigned c = *s++, more = c < 0x80                ? 0
                                  : c >= 0xC2 && c < 0xE0 ? 1
                                  : c >= 0xE0 && c < 0xF0 ? 2
                                  : c >= 0xF0 && c < 0xF5 ? 3
                                                          : 9;
        if (more == 9)
            return false;
        uint32_t v = c & (0x7F >> more);
        for (unsigned i = 0; i < more; i++, s++) {
            if ((*s & 0xC0) != 0x80)
                return false;
            v = v << 6 | (*s & 0x3F);
        }
        if ((more == 2 && v < 0x800) || (more == 3 && (v < 0x10000 || v > 0x10FFFF)) ||
            (v >= 0xD800 && v < 0xE000) || v < 0x20 || (v >= 0x7F && v < 0xA0))
            return false;
    }
    return true;
}

static bool text_is(const char *in, const char *want)
{
    char out[64];
    size_t n = player_text(out, sizeof out, in, strlen(in));
    if (strcmp(out, want) || n != strlen(want) || !valid(out)) {
        printf("\"%s\" gave \"%s\", want \"%s\"\n", in, out, want);
        return false;
    }
    return true;
}

static void test_text(void)
{
    CHECK(text_is("Artist - Title", "Artist - Title"));
    CHECK(text_is("  Zażółć  ", "Zażółć"));
    CHECK(text_is("Beyonc\xE9", "Beyoncé"));                  /* Latin-1 */
    CHECK(text_is("\x93Hi\x94 \x96 Caf\xE9", "“Hi” – Café")); /* Windows-1252 */
    CHECK(text_is("Za\xBF\xF3\xB3\xE6", "Za¿ó³æ")); /* Not UTF-8, so every byte is a letter. */
    CHECK(text_is("Gromee \\u0026 Sound\\u0027n\\u0027grace", "Gromee & Sound'n'grace"));
    CHECK(text_is("\\ud83c\\udfb5 x", "\xF0\x9F\x8E\xB5 x"));
    CHECK(text_is("\\ud83c x \\u12", "\xEF\xBF\xBD x \\u12"));
    CHECK(text_is("a\tb\nc\x7F"
                  "d",
                  "a b c d"));
    CHECK(text_is("\xEF\xBB\xBFStart", "Start"));
    CHECK(text_is("\xC2\x85x", "x"));      /* A control character in UTF-8 */
    CHECK(text_is("Cut \xC5", "Cut Å"));   /* A lone lead byte at the end is Latin-1, */
    CHECK(text_is("Ł Cut \xC5", "Ł Cut")); /* unless the text is clearly UTF-8, */
    CHECK(text_is("Cut \xE2\x80", "Cut")); /* or a character was cut after its second byte. */
    CHECK(text_is("\xC0\xAF \xED\xA0\x80", "À¯ í\xC2\xA0€")); /* Overlong and surrogate: Latin-1. */

    char small[6];
    CHECK_EQ(player_text(small, sizeof small, "ąąą", 6), 4); /* Never half a character. */
    CHECK(!strcmp(small, "ąą"));
    CHECK_EQ(player_text(small, 1, "abc", 3), 0);
    CHECK_EQ(player_text(small, sizeof small, "ab\0cd", 5), 2);
}

/* Each entry of `text` as "url|name" lines. */
static void entries(const char *text, size_t size, char *out, size_t out_size)
{
    char *copy = malloc(size ? size : 1), url[512], name[64];
    memcpy(copy, text, size);
    player_list_t l;
    player_list_open(&l, copy, size);
    *out = 0;
    while (player_list_next(&l, url, sizeof url, name, sizeof name)) {
        CHECK(valid(name));
        CHECK((url[0] | 32) == 'h' && strstr(url, "://"));
        size_t n = strlen(out);
        snprintf(out + n, out_size - n, "%s|%s\n", url, name);
    }
    free(copy);
}

static bool list_is(const char *text, const char *want)
{
    char got[2048];
    entries(text, strlen(text), got, sizeof got);
    if (strcmp(got, want)) {
        printf("list gave:\n%swant:\n%s", got, want);
        return false;
    }
    return true;
}

static void test_m3u(void)
{
    CHECK(list_is("#EXTM3U\r\n"
                  "#EXTINF:-1 tvg-logo=\"http://x/a,b.png\" group-title=\"Pop\",RMF FM\r\n"
                  "http://rs6-krk2.rmfstream.pl/rmf_fm\r\n"
                  "#EXTINF:-1,Radio Złote Przeboje\n"
                  "  https://example.com/zp?token=a b \n"
                  "#EXTINF:-1,Skipped with its address\n"
                  "/music/song.mp3\n"
                  "http://no-name.example/stream\n"
                  "\n\n#A comment\r"
                  "HTTPS://LOUD.example/\r"
                  "#EXTINF:0,Last without end\r\n"
                  "http://last.example/x",
                  "http://rs6-krk2.rmfstream.pl/rmf_fm|RMF FM\n"
                  "http://no-name.example/stream|\n"
                  "HTTPS://LOUD.example/|\n"
                  "http://last.example/x|Last without end\n"));
    CHECK(list_is("\xEF\xBB\xBF#EXTINF:-1,Tr\xF3jka\nhttp://a.example/3\n",
                  "http://a.example/3|Trójka\n"));
    CHECK(list_is("http://\nhttps://\nftp://x\nhttp:/x\nhttp://a\n", "http://a|\n"));
    CHECK(list_is("", ""));
    CHECK(list_is("#EXTINF:-1 no comma at all\nhttp://b\n", "http://b|\n"));
}

static void test_pls(void)
{
    CHECK(list_is("[playlist]\n"
                  "NumberOfEntries=3\n"
                  "Title2=Second\n"
                  "File1 = http://one.example:8000/live \n"
                  "Title1=First\n"
                  "Length1=-1\n"
                  "file2=http://two.example/\n"
                  "File3=/not/a/stream\n"
                  "Title3=Third\n"
                  "File4=http://four.example/\n"
                  "Version=2\n",
                  "http://one.example:8000/live|First\n"
                  "http://two.example/|Second\n"
                  "http://four.example/|\n"));
    CHECK(list_is("File01=http://z\nTitle1=Same number\n", "http://z|Same number\n"));
    CHECK(list_is("File=http://z\nFilex=http://y\n", ""));
}

static void test_long(void)
{
    static char text[20000];
    memset(text, 'a', sizeof text);
    memcpy(text, "http://", 7);
    char got[256];
    entries(text, sizeof text, got, sizeof got);
    CHECK(!*got); /* Too long for the address: skipped, nothing read past the end. */
    memcpy(text + sizeof text - 10, "\nhttp://k", 9);
    entries(text, sizeof text, got, sizeof got);
    CHECK(!strcmp(got, "http://ka|\n"));
}

/* Random bytes and random cuts of a real list: never past the end, always valid text. */
static void test_broken(void)
{
    static const char real[] = "#EXTM3U\n#EXTINF:-1,Jedynka \xC5\x81\nhttp://x/1\n[playlist]\n"
                               "File1=http://y\nTitle1=Caf\xE9 \\u00e9\n";
    uint32_t seed = 7;
    char text[300], got[4096], name[16];
    for (int run = 0; run < 20000; run++) {
        size_t n = 0;
        for (; n < sizeof text; n++) {
            seed = seed * 1103515245 + 12345;
            unsigned r = seed >> 16;
            if (run & 1)
                text[n] = (char)r;
            else
                text[n] = r % 7 ? real[(n + run) % (sizeof real - 1)] : (char)r;
        }
        n = (seed >> 8) % sizeof text;
        entries(text, n, got, sizeof got);
        player_text(name, sizeof name, text, n);
        CHECK(valid(name));
        CHECK(strlen(name) < sizeof name);
    }
}

int main(void)
{
    test_text();
    test_m3u();
    test_pls();
    test_long();
    test_broken();
    TEST_END();
}
