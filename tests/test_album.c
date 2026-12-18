#include <string.h>

#include "../components/system/src/album.h"
#include "test.h"

int main(void)
{
    player_t p = {0};
    player_start(&p, 1, 1, 0, 10000000);
    player_event(&p, album_pressure(true, true, 0, 10000000), 0, 10000000);
    CHECK_EQ(p.state, OS_WAITING);
    CHECK(player_event(&p, PLAYER_TICK, 0, p.due) & PLAYER_DO_OPEN);
    CHECK_EQ(album_pressure(true, false, 99, 100), PLAYER_LOST);
    CHECK_EQ(album_pressure(true, false, 99, PLAYER_GAP_US + 100), PLAYER_NO_MEMORY);
    CHECK_EQ(album_pressure(false, true, 0, 100), PLAYER_NO_MEMORY);

    char url[ALBUM_URL];
    CHECK(album_query(url, "Mewy - Świt & Zatoka"));
    CHECK(strstr(url, "%C5%9A") && strstr(url, "%26"));
    CHECK(!album_query(url, "Station only"));
    CHECK(!album_query(url, "Artist - "));
    CHECK(!album_query(url, "Station - https://user:pass@example.org/"));
    CHECK(!album_query(url, "Artist - Title\r\nAuthorization"));
    CHECK(!album_query(url, "Artist - user@example.org"));
    CHECK(!album_query(url, "Artist - spotify:track:123456"));
    CHECK(!album_query(url, "Artist - OPEN.Spotify.Com"));
    CHECK(!album_query(url, "Artist - API key abc123"));
    CHECK(!album_query(url, "Artist - token=abc123"));
    CHECK(!album_query(url, "Artist - abcdefghijklmnopqrstuvwxyz"));
    CHECK(album_redirect("https://archive.org/download/mbid-aaa/mbid-aaa-123_thumb250.jpg"));
    CHECK(album_redirect("https://dn721900.ca.archive.org/0/items/mbid-aaa-123_thumb250.jpg"));
    CHECK(!album_redirect("http://archive.org/mbid-a_thumb250.jpg"));
    CHECK(!album_redirect("https://evilarchive.org/mbid-a_thumb250.jpg"));
    CHECK(!album_redirect("https://evil.example@archive.org/mbid-a_thumb250.jpg"));
    CHECK(!album_redirect("https://archive.org.evil/mbid-a_thumb250.jpg"));
    CHECK(!album_redirect("https://archive.org/mbid-a_thumb250.jpg?url=evil"));
    CHECK(!album_redirect("https://archive.org/mbid-a/../evil_thumb250.jpg"));

    static const char json[] =
        "{\"recordings\":[{\"id\":\"ignore\",\"releases\":[{\"release-group\":{\"id\":"
        "\"01234567-abcd-4567-89ab-0123456789ab\"}}]}]}";
    album_search_t s;
    album_start(&s);
    for (size_t i = 0; i < sizeof json - 1; i++)
        if (!album_feed(&s, json + i, 1))
            break;
    CHECK(!strcmp(s.group, "01234567-abcd-4567-89ab-0123456789ab"));
    char bad[sizeof json];
    strcpy(bad, json);
    *strstr(bad, "abcd") = '/';
    album_start(&s);
    CHECK(!album_feed(&s, bad, strlen(bad)));
    CHECK(!*s.group);
    TEST_END();
}
