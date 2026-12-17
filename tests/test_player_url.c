/* Addresses of streams split for connecting, and the requests made from them. */
#include <string.h>

#include "sumios/play.h"
#include "player/url.h"
#include "test.h"

static player_url_t u;

static void good(void)
{
    CHECK(player_url(&u, "http://Radio.Example.com/live.mp3?x=1"));
    CHECK(!u.secure);
    CHECK_EQ(u.port, 80);
    CHECK(!strcmp(u.host, "radio.example.com"));
    CHECK(!strcmp(u.path, "/live.mp3?x=1"));

    CHECK(player_url(&u, "HTTPS://a.b:8443"));
    CHECK(u.secure);
    CHECK_EQ(u.port, 8443);
    CHECK(!strcmp(u.host, "a.b"));
    CHECK(!strcmp(u.path, ""));

    CHECK(player_url(&u, "https://10.0.0.7?q"));
    CHECK_EQ(u.port, 443);
    CHECK(!strcmp(u.path, "?q"));
    CHECK(player_url(&u, "http://h:65535/"));
    CHECK_EQ(u.port, 65535);

    char host[PLAYER_HOST_MAX + 16] = "http://";
    memset(host + 7, 'a', PLAYER_HOST_MAX);
    CHECK(player_url(&u, host));
    CHECK_EQ(strlen(u.host), PLAYER_HOST_MAX);
}

static void bad(void)
{
    static const char *const no[] = {
        "ftp://a/",          "http://",       "http:///x",         "http://user@host/",
        "http://a:/x",       "http://a:0/",   "http://a:65536/",   "http://a:99999999999/",
        "http://a b/",       "http://a/b c",  "http://a/\r\nX: y", "http://a/\x7f",
        "http://a/\xc3\xa9", "http://[::1]/", "http://a_b/",       "http:/a/",
        "http://a:80x/",     "https//a/",
    };
    for (size_t i = 0; i < sizeof no / sizeof *no; i++)
        if (player_url(&u, no[i])) {
            printf("accepted: %s\n", no[i]);
            CHECK(!"refused");
        }
    char host[PLAYER_HOST_MAX + 16] = "http://";
    memset(host + 7, 'a', PLAYER_HOST_MAX + 1);
    CHECK(!player_url(&u, host));
}

static void request(void)
{
    char out[PLAYER_REQUEST_MAX];
    CHECK(player_url(&u, "http://a.pl:8000/stream#frag"));
    size_t n = player_request(out, sizeof out, &u);
    const char *want = "GET /stream HTTP/1.1\r\nHost: a.pl:8000\r\nUser-Agent: SumiOS\r\n"
                       "Icy-MetaData: 1\r\nConnection: close\r\n\r\n";
    CHECK_EQ(n, strlen(want));
    CHECK(!strcmp(out, want));

    CHECK(player_url(&u, "https://a.pl?x"));
    player_request(out, sizeof out, &u);
    CHECK(!strncmp(out, "GET /?x HTTP/1.1\r\nHost: a.pl\r\n", 30));
    CHECK(player_url(&u, "https://a.pl"));
    player_request(out, sizeof out, &u);
    CHECK(!strncmp(out, "GET / HTTP/1.1\r\n", 16));

    /* The longest address of play.h still fits, and a buffer too small gives 0. */
    char url[512] = "https://";
    memset(url + 8, 'h', PLAYER_HOST_MAX);
    url[8 + PLAYER_HOST_MAX] = '/';
    memset(url + 9 + PLAYER_HOST_MAX, 'p', 511 - 9 - PLAYER_HOST_MAX);
    CHECK(player_url(&u, url));
    n = player_request(out, sizeof out, &u);
    CHECK(n > 0 && n < sizeof out);
    CHECK_EQ(player_request(out, n, &u), 0);
    CHECK_EQ(player_request(out, n + 1, &u), n);
}

/* A redirect to a path stays on the server it came from. */
static void whole(void)
{
    char at[OS_SOURCE_MAX + 1] = "/live?x=1";
    CHECK(player_url(&u, "http://a.pl:8000/old"));
    CHECK(player_url_whole(at, sizeof at, &u));
    CHECK(!strcmp(at, "http://a.pl:8000/live?x=1"));
    CHECK(player_url(&u, "https://b.pl"));
    strcpy(at, "/s");
    CHECK(player_url_whole(at, sizeof at, &u));
    CHECK(!strcmp(at, "https://b.pl/s"));
    static const char *const same[] = {"http://c/d", "//c/d", "", "d"};
    for (size_t i = 0; i < sizeof same / sizeof *same; i++) {
        strcpy(at, same[i]);
        CHECK(player_url_whole(at, sizeof at, &u));
        CHECK(!strcmp(at, same[i]));
    }

    /* "https://b.pl" is 12 bytes: a path of 499 fits, one of 500 does not. */
    memset(at, 'p', OS_SOURCE_MAX);
    at[0] = '/';
    at[499] = 0;
    CHECK(player_url_whole(at, sizeof at, &u));
    CHECK_EQ(strlen(at), OS_SOURCE_MAX);
    memset(at, 'p', OS_SOURCE_MAX);
    at[0] = '/';
    at[500] = 0;
    CHECK(!player_url_whole(at, sizeof at, &u));
    CHECK_EQ(strlen(at), 500);
}

int main(void)
{
    good();
    bad();
    request();
    whole();
    TEST_END();
}
