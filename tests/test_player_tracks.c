/* Copying the list an app hands over, and drawing its pictures. */
#include <string.h>

#include "player/tracks.h"
#include "test.h"

static player_tracks_t t;

int main(void)
{
    char source[OS_SOURCE_MAX + 2];
    os_track_t list[OS_TRACKS_MAX + 1] = {
        {"HTTPS://a.example/live", "Jedynka", NULL, NULL, 0xF800},
        {"/music/song.mp3", "Song", "Album", NULL, 1},
        {"http://b.example/", "", "", NULL, 2},
    };
    CHECK(player_tracks_copy(&t, list, 3));
    CHECK_EQ(t.count, 3);
    CHECK_EQ(t.live, 5);
    CHECK(!strcmp(t.list[0].title, "Jedynka") && t.list[0].title != list[0].title);
    CHECK(!t.list[0].line && !strcmp(t.list[1].line, "Album"));
    CHECK_EQ(t.list[0].colour, 0xF800);
    CHECK(t.list[2].source >= t.text && t.list[2].source < t.text + sizeof t.text);

    /* Anything wrong leaves the list as it was. */
    const os_track_t good = list[0];
    list[0].source = "ftp://x";
    CHECK(!player_tracks_copy(&t, list, 3));
    list[0].source = "music/song.mp3";
    CHECK(!player_tracks_copy(&t, list, 3));
    list[0].source = NULL;
    CHECK(!player_tracks_copy(&t, list, 3));
    list[0] = good;
    list[0].title = NULL;
    CHECK(!player_tracks_copy(&t, list, 3));
    list[0] = good;
    memset(source, 'a', sizeof source);
    source[0] = '/';
    source[OS_SOURCE_MAX + 1] = 0;
    list[1].source = source;
    CHECK(!player_tracks_copy(&t, list, 3));
    source[OS_SOURCE_MAX] = 0;
    CHECK(player_tracks_copy(&t, list, 3)); /* Exactly the longest. */
    CHECK(!player_tracks_copy(&t, list, 0));
    CHECK(!player_tracks_copy(&t, NULL, 1));
    CHECK(!strcmp(t.list[0].title, "Jedynka"));

    /* 32 tracks fit, 33 do not, and neither do texts over OS_TRACKS_TEXT. */
    for (int i = 0; i <= OS_TRACKS_MAX; i++)
        list[i] = (os_track_t){"http://c.example/stream", "Station", NULL, NULL, 0};
    CHECK(player_tracks_copy(&t, list, OS_TRACKS_MAX));
    CHECK_EQ(t.live, 0xFFFFFFFF);
    CHECK(!player_tracks_copy(&t, list, OS_TRACKS_MAX + 1));
    char line[700];
    memset(line, 'x', sizeof line);
    source[100] = 0;
    for (int i = 0; i < OS_TRACKS_MAX; i++)
        list[i].source = source; /* 32 times 100 + 7 + 2 bytes, 3,488 in all. */
    list[0].line = line;
    line[608] = 0;
    CHECK(!player_tracks_copy(&t, list, OS_TRACKS_MAX));
    line[607] = 0;
    CHECK(player_tracks_copy(&t, list, OS_TRACKS_MAX)); /* 4,096 bytes. */

    /* The even pixel is the low nibble. */
    static os_picture_t picture;
    static uint16_t pixels[OS_PICTURE_SIZE * 100];
    for (int i = 0; i < 16; i++)
        picture.colours[i] = (uint16_t)(i * 0x1111);
    picture.pixels[0] = 0x21;
    picture.pixels[sizeof picture.pixels - 1] = 0xF3;
    player_picture(&picture, pixels, 100);
    CHECK_EQ(pixels[0], 0x1111);
    CHECK_EQ(pixels[1], 0x2222);
    CHECK_EQ(pixels[2], 0);
    CHECK_EQ(pixels[95 * 100 + 94], 0x3333);
    CHECK_EQ(pixels[95 * 100 + 95], 0xFFFF);
    CHECK_EQ(pixels[96], 0); /* Nothing beyond the picture. */
    CHECK_EQ(sizeof picture, 4640);
    TEST_END();
}
