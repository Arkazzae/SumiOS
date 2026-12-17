/* Answers of stream servers, chunks and song names, written by hand in the shapes real stations
 * send, and fed in pieces of every size. */
#include <string.h>

#include "player/http.h"
#include "player/icy.h"
#include "test.h"

enum { BODY_MAX = 1 << 16 };

typedef struct {
    player_http_t h;
    player_icy_t icy;
    bool started;
    uint8_t sound[BODY_MAX];
    size_t sound_size;
    char says[8][OS_SAYS_MAX + 1]; /* Every title as it changed. */
    int said;
} listener_t;

static listener_t a, b;

static void hear(listener_t *l, const uint8_t *piece, size_t size)
{
    uint8_t *buf = malloc(size ? size : 1); /* Exactly the piece, so reading past it is seen. */
    memcpy(buf, piece, size);
    size_t used = l->h.done ? 0 : player_http_head(&l->h, buf, size);
    if (l->h.done && !l->started) {
        player_icy_start(&l->icy, l->h.metaint);
        l->started = true;
    }
    if (l->h.done) {
        size_t n = player_http_body(&l->h, buf + used, size - used);
        n = player_icy_strip(&l->icy, buf + used, n);
        CHECK(l->sound_size + n <= BODY_MAX);
        memcpy(l->sound + l->sound_size, buf + used, n);
        l->sound_size += n;
        if (l->icy.fresh && l->said < 8)
            strcpy(l->says[l->said++], l->icy.says);
        l->icy.fresh = false;
    }
    free(buf);
}

static void listen(listener_t *l, const void *answer, size_t size, uint32_t seed)
{
    memset(l, 0, sizeof *l);
    player_http_start(&l->h);
    for (size_t at = 0; at < size;) {
        seed = seed * 1103515245 + 12345;
        size_t n = !seed ? size : seed >> 16 & 1 ? 1 : (seed >> 17) % 300;
        n = n < size - at ? n : size - at;
        hear(l, (const uint8_t *)answer + at, n);
        at += n;
    }
}

/* Every way of cutting the answer gives the same as one piece. */
static void same_in_pieces(const void *answer, size_t size)
{
    listen(&a, answer, size, 0);
    for (uint32_t seed = 1; seed < 60; seed++) {
        listen(&b, answer, size, seed);
        CHECK_EQ(b.sound_size, a.sound_size);
        CHECK(!memcmp(a.sound, b.sound, a.sound_size));
        CHECK_EQ(b.said, a.said);
        for (int i = 0; i < a.said && i < b.said; i++)
            CHECK(!strcmp(a.says[i], b.says[i]));
        CHECK_EQ(b.h.bad, a.h.bad);
    }
}

/* Builds a body of `sound` bytes 0, 1, 2 ... with a block of names every `every` bytes. */
static size_t body(uint8_t *out, size_t sound, uint32_t every, const char *const *titles)
{
    size_t n = 0, block = 0;
    for (size_t i = 0; i < sound; i++) {
        out[n++] = (uint8_t)(i * 7);
        if (every && (i + 1) % every == 0) {
            const char *t = titles[block++ % 4];
            size_t len = strlen(t), units = (len + 15) / 16;
            out[n++] = (uint8_t)units;
            memset(out + n, 0, units * 16);
            memcpy(out + n, t, len);
            n += units * 16;
        }
    }
    return n;
}

static void check_sound(const listener_t *l, size_t sound)
{
    CHECK_EQ(l->sound_size, sound);
    for (size_t i = 0; i < l->sound_size; i++)
        if (l->sound[i] != (uint8_t)(i * 7)) {
            CHECK_EQ(i, -1);
            break;
        }
}

static const char *const titles[4] = {
    "StreamTitle='Aaron Copland - 'Simple Gifts'';StreamUrl='';",
    "",
    "StreamTitle='Gromee \\u0026 Sound\\u0027n\\u0027grace';",
    "StreamUrl='x';StreamTitle='Caf\xE9 / Beyonc\xE9';",
};

static void test_icy(void)
{
    static uint8_t answer[BODY_MAX];
    static const char head[] = "ICY 200 OK\r\nicy-notice1:<BR>This stream requires Winamp<BR>\r\n"
                               "icy-name:Radio Zet\r\ncontent-type:audio/mpeg\r\n"
                               "icy-metaint:1000\r\nicy-br:128\r\n\r\n";
    size_t n = strlen(head);
    memcpy(answer, head, n);
    n += body(answer + n, 9000, 1000, titles);
    same_in_pieces(answer, n);
    CHECK_EQ(a.h.status, 200);
    CHECK_EQ(a.h.type, PLAYER_TYPE_MP3);
    CHECK_EQ(a.h.metaint, 1000);
    CHECK(!strcmp(a.h.name, "Radio Zet"));
    CHECK_EQ(player_http_verdict(&a.h, false), PLAYER_TICK);
    check_sound(&a, 9000);
    CHECK_EQ(a.said, 7);
    CHECK(!strcmp(a.says[0], "Aaron Copland - 'Simple Gifts'"));
    CHECK(!strcmp(a.says[1], "Gromee & Sound'n'grace"));
    CHECK(!strcmp(a.says[2], "Café / Beyoncé"));
    CHECK(!strcmp(a.says[3], "Aaron Copland - 'Simple Gifts'")); /* The empty block kept it. */
}

/* Two large stations send chunks and names together: chunk borders fall inside the blocks. */
static void test_chunked(void)
{
    static uint8_t plain[BODY_MAX], answer[BODY_MAX + 4096];
    static const char head[] = "HTTP/1.1 200 OK\nContent-Type: audio/mpeg; charset=x\n"
                               "Transfer-Encoding: chunked\nICY-MetaInt: 8000\nicy-name: "
                               "\xC5\x81\xC3\xB3\x64\xC5\xBA\n\n";
    size_t plain_size = body(plain, 40000, 8000, titles), n = strlen(head);
    memcpy(answer, head, n);
    uint32_t seed = 99;
    for (size_t at = 0; at < plain_size;) {
        seed = seed * 1103515245 + 12345;
        size_t chunk = (seed >> 16) % 5000 + 1;
        chunk = chunk < plain_size - at ? chunk : plain_size - at;
        n += (size_t)snprintf((char *)answer + n, sizeof answer - n,
                              seed & 1 ? "%zx\r\n" : "%zX;name=v\r\n", chunk);
        memcpy(answer + n, plain + at, chunk);
        n += chunk;
        n += (size_t)snprintf((char *)answer + n, sizeof answer - n, "\r\n");
        at += chunk;
    }
    n += (size_t)snprintf((char *)answer + n, sizeof answer - n,
                          "0\r\nExpires: never\r\n\r\njunk after the end");
    same_in_pieces(answer, n);
    CHECK(!a.h.bad);
    CHECK(a.h.chunked);
    CHECK(a.h.over); /* So a server that keeps the connection is not waited for. */
    CHECK(!strcmp(a.h.name, "Łódź"));
    check_sound(&a, 40000);
    CHECK_EQ(a.said, 4);
    CHECK(!strcmp(a.says[1], "Gromee & Sound'n'grace"));

    static const char broken[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nabcdXX";
    same_in_pieces(broken, strlen(broken));
    CHECK(a.h.bad);
    CHECK(!a.h.over);
    CHECK_EQ(a.sound_size, 4);
    static const char huge[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nfffffffff\r\n";
    same_in_pieces(huge, strlen(huge));
    CHECK(a.h.bad);
}

/* A list with its length, from a server that keeps the connection: the body ends with it. */
static void test_length(void)
{
    static const char list[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/x-mpegurl\r\n"
                               "Content-Length: 12\r\n\r\nhttp://a/b\r\nHTTP/1.1 200";
    same_in_pieces(list, strlen(list));
    CHECK(a.h.over);
    CHECK_EQ(a.sound_size, 12);
    CHECK(!memcmp(a.sound, "http://a/b\r\n", 12));

    static const char open[] = "HTTP/1.0 200 OK\r\n\r\nab";
    same_in_pieces(open, strlen(open));
    CHECK(!a.h.over);
    CHECK_EQ(a.sound_size, 2);

    /* With chunks the length means nothing, also before them. */
    static const char both[] = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n"
                               "Transfer-Encoding: chunked\r\n\r\n5\r\nabcde\r\n0\r\n\r\n";
    same_in_pieces(both, strlen(both));
    CHECK(!a.h.bad);
    CHECK(a.h.over);
    CHECK_EQ(a.sound_size, 5);
}

static player_event_t verdict(const char *answer, bool secure)
{
    listen(&a, answer, strlen(answer), 0);
    return player_http_verdict(&a.h, secure);
}

static void test_answers(void)
{
    static const char moved[] = "HTTP/1.0 302 Found\r\nLocation: http://stream.example/radio?token="
                                "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
                                "0123456789abcdef0123456789abcdef&sid=1\r\n\r\n";
    CHECK_EQ(verdict(moved, false), PLAYER_MOVED);
    CHECK_EQ(strlen(a.h.location), 136);
    CHECK_EQ(verdict(moved, true), PLAYER_REFUSED); /* Never from https to http. */
    CHECK_EQ(verdict("HTTP/1.1 301 Moved\r\nlocation:https://s.example/\r\n\r\n", true),
             PLAYER_MOVED);
    CHECK_EQ(verdict("HTTP/1.1 307 x\r\nLocation: /relative\r\n\r\n", false), PLAYER_REFUSED);
    CHECK_EQ(verdict("HTTP/1.1 302 x\r\n\r\n", false), PLAYER_REFUSED);
    CHECK_EQ(verdict("HTTP/1.1 404 Not Found\r\n\r\n", false), PLAYER_REFUSED);
    CHECK_EQ(verdict("HTTP/1.1 403 Forbidden\r\n\r\n", false), PLAYER_REFUSED);
    CHECK_EQ(verdict("HTTP/1.1 503 Busy\r\n\r\n", false), PLAYER_LOST);
    CHECK_EQ(verdict("HTTP/1.1 429 Slow down\r\n\r\n", false), PLAYER_LOST);
    CHECK_EQ(verdict("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n", false), PLAYER_NOT_MP3);
    CHECK_EQ(verdict("HTTP/1.1 200 OK\r\nContent-Type: audio/aacp\r\n\r\n", false), PLAYER_NOT_MP3);
    CHECK_EQ(verdict("HTTP/1.0 200 OK\r\nContent-Type: audio/x-scpls\r\n\r\n", false), PLAYER_TICK);
    CHECK_EQ(a.h.type, PLAYER_TYPE_LIST);
    CHECK_EQ(verdict("HTTP/1.0 200 OK\r\n\r\n", false), PLAYER_TICK);
    CHECK_EQ(a.h.type, PLAYER_TYPE_UNKNOWN);
    CHECK_EQ(verdict("HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\n", false), PLAYER_LOST);
    CHECK_EQ(verdict("<html>Hello</html>\r\n\r\n", false), PLAYER_LOST);
    CHECK_EQ(verdict("HTTP/1.0 2000 OK\r\n\r\n", false), PLAYER_LOST);
    CHECK_EQ(verdict("HTTP/1.0 20 OK\r\n\r\n", false), PLAYER_LOST);
    CHECK_EQ(verdict("ICY 200\r\nicy-metaint: 99999999999\r\n\r\n", false), PLAYER_TICK);
    CHECK_EQ(a.h.metaint, 0);
    CHECK_EQ(verdict("ICY 200 OK\r\nicy-metaint: 8x\r\nicy-metaint 5\r\n\r\n", false), PLAYER_TICK);
    CHECK_EQ(a.h.metaint, 0);

    /* A header longer than a line is passed over, a head without end is refused. */
    static char text[PLAYER_HEAD_MAX + 100];
    strcpy(text, "HTTP/1.0 200 OK\r\nX-Long: ");
    memset(text + strlen(text), 'a', 2000);
    strcpy(text + strlen(text), "\r\nicy-metaint: 8192\r\n\r\n");
    CHECK_EQ(verdict(text, false), PLAYER_TICK);
    CHECK_EQ(a.h.metaint, 8192);
    memset(text, 'a', sizeof text - 1);
    memcpy(text, "HTTP/1.0 200 OK\r\n", 17);
    CHECK_EQ(verdict(text, false), PLAYER_LOST);
    CHECK(a.h.bad);
}

/* Names cut short, lying about their length, or longer than anything shown. */
static void test_names(void)
{
    static const struct {
        char block[80];
        const char *says;
    } cases[] = {
        {"StreamTitle='Cut sho", "Cut sho"},
        {"StreamTitle='Ends with a quote'", "Ends with a quote"},
        {"StreamTitle='';", ""},
        {"StreamTitle='_';", ""},
        {"StreamTitle='ESKA Warszawa: Celine Dion - Feliz Navidad';",
         "ESKA Warszawa: Celine Dion - Feliz Navidad"},
        {"StreamTitle='ARTIST / TITLE';\0\0garbage';", "ARTIST / TITLE"},
        {"StreamTitle='Zero\0inside';", "Zero"},
        {"StreamTitle='Guns N' Roses - Don't Cry';", "Guns N' Roses - Don't Cry"},
        {"SStreamTitle='Double S';", "Double S"},
        {"No title here", "ARTIST"}, /* Changes nothing. */
    };
    player_icy_t s;
    player_icy_start(&s, 4);
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        uint8_t block[300] = {1, 2, 3, 4, 15};
        memcpy(block + 5, cases[i].block, sizeof cases[i].block);
        if (i == sizeof cases / sizeof *cases - 1)
            strcpy(s.says, "ARTIST");
        CHECK_EQ(player_icy_strip(&s, block, 5 + 15 * 16), 4);
        if (strcmp(s.says, cases[i].says))
            printf("%s gave \"%s\"\n", cases[i].block, s.says);
        CHECK(!strcmp(s.says, cases[i].says));
    }

    /* A block of 4080 bytes: the title is cut to OS_SAYS_MAX at a whole character. */
    static uint8_t big[4 + 1 + 4080];
    memset(big + 5, 0, 4080);
    big[4] = 255;
    strcpy((char *)big + 5, "StreamTitle='");
    for (int i = 0; i < 1000; i++)
        memcpy(big + 18 + 2 * i, "ż", 2);
    player_icy_start(&s, 4);
    CHECK_EQ(player_icy_strip(&s, big, sizeof big), 4);
    CHECK_EQ(strlen(s.says), OS_SAYS_MAX - 1);
}

/* Random bytes anywhere: no crash, no read outside, titles always short and terminated. */
static void test_random(void)
{
    static uint8_t answer[3000];
    static const char head[] =
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nicy-metaint: 7\r\n\r\n";
    uint32_t seed = 3;
    for (int run = 0; run < 3000; run++) {
        size_t n = 0;
        if (run & 1) {
            memcpy(answer, head, sizeof head - 1);
            n = sizeof head - 1;
        }
        for (; n < sizeof answer; n++) {
            seed = seed * 1103515245 + 12345;
            answer[n] = (uint8_t)(seed >> 24);
            if (seed & 0x100 && n + 1 < sizeof answer)
                answer[++n] = (uint8_t) "0123456789abcdef\r\n;'S"[seed >> 9 & 15];
        }
        listen(&a, answer, (seed >> 4) % sizeof answer, seed);
        CHECK(strlen(a.icy.says) <= OS_SAYS_MAX);
        CHECK(strlen(a.h.name) <= PLAYER_NAME_MAX);
        CHECK(a.sound_size <= sizeof answer);
    }
}

int main(void)
{
    test_icy();
    test_chunked();
    test_length();
    test_answers();
    test_names();
    test_random();
    TEST_END();
}
