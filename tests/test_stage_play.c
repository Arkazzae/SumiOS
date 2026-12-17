/* The player of the stage: it goes on after the app closes, and follows the time and the network.
 */
#include <string.h>

#include "stage/stage.h"
#include "test.h"

typedef struct {
    os_playing_t seen;
    bool known;
} radio_t;

static void open(void *app, int64_t now)
{
    (void)app;
    (void)now;
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    (void)app;
    (void)now;
    if (key->kind != OS_PRESS)
        return false;
    if (key->code == OS_KEY_ENTER) {
        /* Built on the stack, gone when the system plays it. */
        char name[2][16] = {"Jedynka", "Dwójka"};
        os_track_t list[2] = {{"http://one.example/live", name[0], NULL, NULL, 0xF800},
                              {"https://two.example/live", name[1], "Classical", NULL, 0x001F}};
        return os_play(list, 2, 1);
    }
    if (key->code == 'f') {
        os_track_t list[2] = {{"/music/a.mp3", "A", NULL, NULL, 0},
                              {"/music/b.mp3", "B", NULL, NULL, 0}};
        return os_play(list, 2, 0);
    }
    if (key->code == ' ') {
        os_playing_t p;
        os_pause(os_playing(&p) && p.state != OS_PAUSED);
    } else if (key->code == OS_KEY_RIGHT) {
        os_step(1);
    } else if (key->code == 's') {
        os_play_seek(170);
    } else if (key->code == 'x') {
        os_stop();
    } else {
        return false;
    }
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    radio_t *r = app;
    (void)s;
    r->known = os_playing(&r->seen);
    return now + 100000;
}

static const os_app_t radio = {SUMIOS_API, sizeof(radio_t), open, close, key, draw};
static const os_app_t other = {SUMIOS_API, sizeof(radio_t), open, close, key, draw};

static os_playing_t now(void)
{
    os_playing_t p = {0};
    CHECK(stage_playing(&p));
    return p;
}

static void test_radio(void)
{
    os_playing_t p;
    const os_track_t *list;
    stage_open(&radio);
    CHECK(!os_playing(&p));
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(stage_tracks(&list), 2);
    CHECK(!strcmp(list[1].title, "Dwójka") && !strcmp(list[1].line, "Classical"));
    CHECK(os_playing(&p) && p.state == OS_STARTING && p.track == 1 && p.live);
    stage_wait(500);
    CHECK_EQ(now().state, OS_PLAYING);
    stage_says("Chopin - Nocturne");
    CHECK(os_playing(&p) && !strcmp(p.says, "Chopin - Nocturne"));

    /* Closed, it plays on. Another app sees nothing and cannot change it. */
    stage_close();
    stage_wait(60000);
    CHECK_EQ(now().state, OS_PLAYING);
    stage_open(&other);
    CHECK(!os_playing(&p));
    stage_press(' ', 0);
    stage_press('x', 0);
    CHECK_EQ(now().state, OS_PLAYING);
    stage_close();

    stage_open(&radio);
    stage_network(false);
    CHECK_EQ(now().state, OS_WAITING);
    CHECK_EQ(now().why, OS_PLAY_NO_NETWORK);
    stage_wait(2500); /* Tried after 2 s, failed 0.4 s later, waits 4 s now. */
    CHECK_EQ(now().state, OS_WAITING);
    stage_network(true);
    stage_wait(3800);
    CHECK_EQ(now().state, OS_WAITING);
    stage_wait(200);
    CHECK_EQ(now().state, OS_STARTING);
    stage_wait(500);
    CHECK_EQ(now().state, OS_PLAYING);
    CHECK(!*now().says); /* A new connection says nothing yet. */

    stage_press(' ', 0);
    CHECK_EQ(now().state, OS_PAUSED);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK_EQ(now().track, 0); /* Around the end. */
    stage_wait(1000);
    CHECK_EQ(now().state, OS_PLAYING);
    stage_press('x', 0);
    CHECK(!os_playing(&p));
    CHECK(!stage_playing(&p));
    stage_close();
}

static void test_files(void)
{
    stage_open(&radio);
    stage_press('f', 0);
    stage_wait(100);
    os_playing_t p = now();
    CHECK(p.state == OS_PLAYING && !p.live && p.length == STAGE_FILE_SECONDS);
    stage_wait(10000);
    CHECK_EQ(now().seconds, 10);
    stage_press(' ', 0);
    stage_wait(60000);
    CHECK_EQ(now().seconds, 10); /* Paused, it keeps its place. */
    stage_press('s', 0);
    stage_press(' ', 0);
    stage_wait(100);
    CHECK_EQ(now().seconds, 170);
    stage_wait(10000);
    CHECK_EQ(now().track, 1);
    CHECK_EQ(now().seconds, 0);
    stage_wait(STAGE_FILE_SECONDS * 1000);
    CHECK_EQ(now().state, OS_SILENT); /* The end of the list. */
    stage_forget();
    CHECK(!stage_playing(&p));
    stage_close();
}

int main(void)
{
    test_radio();
    test_files();
    TEST_END();
}
