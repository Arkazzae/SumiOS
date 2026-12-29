#include "test.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_music;
static void press(unsigned code)
{
    stage_press(code, 0);
}
int main(void)
{
    stage_language("pl");
    stage_open(&app_music);
    CHECK(stage_picture("empty"));
    stage_file("/music/Pola K. - Mierzeja/Sztorm.mp3", "");
    stage_file("/music/Pola K. - Mierzeja/Sztorm.txt", "Test 1\nTest 2");
    stage_file("/music/Pola K. - Mierzeja/Nurt.MP3", "");
    press('r');
    stage_wait(100);
    CHECK(stage_picture("library"));
    press(OS_KEY_ENTER);
    stage_wait(100);
    CHECK(stage_picture("album"));
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    stage_wait(50);
    const os_track_t *t;
    CHECK_EQ(stage_tracks(&t), 2);
    CHECK(!strcmp(t[1].source, "/music/Pola K. - Mierzeja/Sztorm.mp3"));
    press('l');
    CHECK(stage_picture("text"));
    press(OS_KEY_ESC);
    press(' ');
    os_playing_t st;
    CHECK(stage_playing(&st));
    CHECK_EQ(st.state, OS_PAUSED);
    press('x');
    stage_close();
    stage_file("/music/root.mp3", "");
    stage_open(&app_music);
    stage_wait(120);
    press(OS_KEY_RIGHT);
    press(OS_KEY_ENTER);
    stage_wait(120);
    press(OS_KEY_ENTER);
    CHECK_EQ(stage_tracks(&t), 1);
    CHECK(t && !strcmp(t[0].source, "/music/root.mp3"));
    press('x');
    stage_close();
    stage_card_in(false);
    stage_open(&app_music);
    CHECK(stage_picture("no-card"));
    /* It notices the card by itself, and the text stays while it looks. */
    stage_card_in(true);
    stage_wait(3200);
    CHECK(stage_picture("root"));
    stage_close();
    stage_card_in(false);
    stage_language("ru");
    stage_open(&app_music);
    CHECK(stage_picture("no-card-ru"));
    stage_close();
    TEST_END();
}
