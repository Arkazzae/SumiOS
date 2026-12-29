#include "stage/stage.h"
#include "test.h"
#include "words.h"
#include <string.h>
extern const os_app_t app_music;
static void press(unsigned code)
{
    stage_press(code, 0);
}
/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_LOADING, OS_FONT_17_BOLD, 216, 0},
        {TEXT_NO_CARD, OS_FONT_17_BOLD, 216, 0},
        {TEXT_EMPTY, OS_FONT_17_BOLD, 216, 0},
        {TEXT_PUT_CARD, OS_FONT_14, 216, 0},
        {TEXT_AGAIN, OS_FONT_14, 216, 0},
        {TEXT_PUT, OS_FONT_14, 216, 0},
        {TEXT_CARD, OS_FONT_17_BOLD, 216, 0},
        {TEXT_TRACKS, OS_FONT_17_BOLD, 216, 0},
        {TEXT_CARD, OS_FONT_14_BOLD, 216, 0},
        {TEXT_TRACKS, OS_FONT_14_BOLD, 216, 0},
        {TEXT_LIMIT, OS_FONT_14_BOLD, 216, 0},
        {TEXT_LYRICS, OS_FONT_14_BOLD, 216, 0},
        {TEXT_PLAY_FAIL, OS_FONT_14_BOLD, 216, 0},
        {TEXT_LOADING, OS_FONT_14_BOLD, 216, 0},
        {TEXT_PLAY_FAIL, OS_FONT_12_BOLD, 180, 0},
        {TEXT_ROOT, OS_FONT_17_BOLD, 174, 0},
    };
    WORDS_FIT(places);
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
    for (int i = 0; i < LANGUAGES; i++) {
        stage_language(languages[i]);
        stage_open(&app_music);
        CHECK(pictured("no-card", languages[i]));
        stage_close();
    }
    stage_card_in(true);
    stage_file("/mix/live/Nurt.MP3", "");
    stage_file("/mix/live/Nurt.txt", "Intro");
    stage_opened("/mix/live/Nurt.MP3");
    stage_open(&app_music);
    CHECK_EQ(stage_tracks(&t), 1);
    CHECK(t && !strcmp(t[0].source, "/mix/live/Nurt.MP3") && !strcmp(t[0].title, "Nurt"));
    press('l');
    press(OS_KEY_ESC);
    CHECK(stage_is_open());
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    stage_opened("/gone.mp3");
    stage_open(&app_music);
    CHECK_EQ(stage_tracks(&t), 1);
    CHECK(t && !strcmp(t[0].source, "/mix/live/Nurt.MP3"));
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    words();
    TEST_END();
}
