#include "picker.h"
#include "test.h"
#include "jpeg.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_video;
static unsigned char movie[4 + 17790 * 4] = "SVI1";
/* Every way of having nothing to play, before the first file is on the card. */
static void nothing(void)
{
    stage_card_in(false);
    stage_language("pl");
    stage_open(&app_video);
    CHECK(stage_picture("no-card"));
    stage_card_in(true);
    stage_press('r', 0);
    CHECK(stage_picture("empty-pl"));
    stage_close();
    for (int i = 0; i < LANGUAGES; i++) {
        stage_language(languages[i]);
        stage_open(&app_video);
        CHECK(pictured("empty", languages[i]));
        stage_close();
    }
    stage_language("en");
    /* A long folder: no word for the first moment, and never that it is empty. */
    for (int i = 0; i < 750; i++) {
        char path[40];
        snprintf(path, sizeof path, "/video/note-%d.txt", i);
        stage_file(path, "");
    }
    stage_open(&app_video);
    CHECK(stage_picture("starting"));
    stage_wait(350);
    CHECK(stage_picture("starting"));
    stage_wait(100);
    CHECK(stage_picture("reading"));
    stage_wait(400);
    CHECK(stage_picture("empty"));
    stage_close();
}
/* A minimal SVI2 frame. One 1-bit code per table, zero DC and EOB,
 * makes a solid grey image with 135 MCUs and six blocks per MCU. */
static size_t grey(uint8_t *p)
{
    static const uint8_t head[] = {255, 216, 255, 219, 0, 67, 0};
    static const uint8_t scan[] = {
        255, 192, 0,   17,  8, 0,  135, 0, 240, 3, 1,  34, 0,  2, 17, 0, 3,
        17,  0,   255, 218, 0, 12, 3,   1, 0,   2, 17, 3,  17, 0, 63, 0,
    };
    uint8_t *at = p;
    memcpy(at, head, sizeof head);
    at += sizeof head;
    memset(at, 1, 64);
    at += 64;
    for (int i = 0; i < 4; i++) {
        uint8_t table[22] = {255, 196, 0, 20, (uint8_t)((i / 2) * 16 + i % 2), 1};
        memcpy(at, table, sizeof table);
        at += sizeof table;
    }
    memcpy(at, scan, sizeof scan);
    at += sizeof scan;
    memset(at, 0, 202);
    at += 202;
    *at++ = 15;
    *at++ = 255;
    *at++ = 217;
    return at - p;
}

static void full_screen(void)
{
    static jpeg_t decoder;
    static uint16_t pixels[WIDTH * HEIGHT];
    uint8_t jpeg[512];
    size_t n = grey(jpeg);
    CHECK(video_jpeg(&decoder, jpeg, n, pixels, false));
    CHECK_EQ(pixels[0], 0x8410);
    CHECK_EQ(pixels[WIDTH * HEIGHT - 1], 0x8410);
    for (size_t i = 0; i < n; i++)
        CHECK(!video_jpeg(&decoder, jpeg, i, pixels, false));
    jpeg[76] = 3; /* Oversubscribed Huffman tree. */
    CHECK(!video_jpeg(&decoder, jpeg, n, pixels, false));
    jpeg[76] = 1;

    enum { FPS = 24, FRAMES = FPS * 7 };
    static uint8_t clip[256000];
    uint32_t offsets[FRAMES];
    size_t at = 16;
    for (int i = 0; i < FRAMES; i++) {
        offsets[i] = at;
        int count = (i + 1) * 11025 / FPS - i * 11025 / FPS;
        uint16_t packet[] = {(uint16_t)n, 4};
        memcpy(clip + at, packet, 4);
        at += 4 + 2 * count;
        memcpy(clip + at, "test", 4);
        at += 4;
        memcpy(clip + at, jpeg, n);
        at += n;
    }
    uint32_t h[] = {FPS, FRAMES, (uint32_t)at};
    memcpy(clip, "SVI2", 4);
    memcpy(clip + 4, h, sizeof h);
    memcpy(clip + at, offsets, sizeof offsets);
    size_t size = at + sizeof offsets;
    stage_card_in(true);
    stage_bytes("/video/a.svi", clip, size);
    stage_open(&app_video);
    stage_wait(1000);
    CHECK_EQ(stage_pixels()[32 * WIDTH + 14], 0x8410);
    int64_t began = stage_now();
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    stage_run(began + 990000);
    CHECK_EQ(stage_replayed(), 11025);
    CHECK_EQ(stage_pixels()[120 * WIDTH + 120], gfx_rgb(20, 27, 41));
    stage_press('s', 0);
    stage_wait(350);
    CHECK_EQ(stage_pixels()[120 * WIDTH + 120], 0x8410);
    stage_press('f', 0);
    CHECK_EQ(stage_pixels()[6 * WIDTH + 6], gfx_rgb(20, 27, 41));
    stage_press(OS_KEY_RIGHT, 0);
    stage_close();
    stage_open(&app_video);
    stage_wait(1000);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(1000);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF); /* Resumed in the last second. */
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(7100);
    CHECK_EQ(stage_replayed(), 7 * 11025);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    stage_press('b', 0);
    stage_wait(300);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK_EQ(stage_pixels()[WIDTH * 60 + 120], 0x8410);
    stage_wait(3000);
    CHECK_EQ(stage_pixels()[WIDTH * 60 + 120], gfx_rgb(20, 27, 41));
    stage_press(OS_KEY_ENTER, 0);
    stage_close();
    /* The trailing seek table must be complete. */
    stage_bytes("/video/a.svi", clip, size - 1);
    stage_open(&app_video);
    stage_wait(1000);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    stage_close();

    /* A bookmark belongs to one path, even with an identical name and size. */
    stage_bytes("/other/a.svi", clip, size);
    stage_bytes("/a.svi", clip, size);
    stage_opened("/other/a.svi");
    stage_open(&app_video);
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    stage_wait(1400);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open() && stage_voice() == OS_VOICE_OFF);
    stage_opened("/a.svi");
    stage_open(&app_video);
    stage_wait(1000);
    CHECK_EQ(stage_voice(), OS_SPEAKER); /* It did not borrow the other clip's position. */
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    stage_opened("/a.svi");
    stage_open(&app_video);
    stage_wait(1200);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF); /* This time it did resume in the last second. */
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    /* Losing the card during playback or a seek has the same explanation
     * as opening that clip without the card. Retry the original path. */
    stage_card_in(false);
    stage_opened("/other/a.svi");
    stage_open(&app_video);
    memcpy(pixels, stage_pixels(), sizeof pixels);
    stage_card_in(true);
    stage_press('r', 0);
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    stage_card_in(false);
    stage_wait(250);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(!memcmp(pixels, stage_pixels(), sizeof pixels));
    stage_card_in(true);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    stage_press(' ', 0);
    stage_card_in(false);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(!memcmp(pixels, stage_pixels(), sizeof pixels));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    stage_card_in(true);
    stage_opened("/video/a.svi"); /* The truncated one. */
    stage_open(&app_video);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(memcmp(pixels, stage_pixels(), sizeof pixels));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_MUTE, OS_FONT_12_BOLD, 100, 0},
        {TEXT_PAUSED, OS_FONT_12_BOLD, 100, 0},
        {TEXT_HINT, OS_FONT_12, 216, 0},
        {TEXT_RETURN, OS_FONT_12, 152, 0},
    };
    picker_fits();
    WORDS_FIT(places);
    both_fit(TEXT_TITLE, OS_FONT_17_BOLD, TEXT_BENCH, OS_FONT_12_BOLD, 216);
    both_fit(TEXT_STATS, OS_FONT_12_BOLD, TEXT_MORE, OS_FONT_12_BOLD, 216);
    both_fit(TEXT_STATS, OS_FONT_12_BOLD, TEXT_REFRESH, OS_FONT_12_BOLD, 216);
}

int main(void)
{
    nothing();
    stage_open(&app_video);
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 120 * 68; j++) {
            movie[4 + 17790 * i + 2 * j] = (unsigned char)(j % 120 / 4);
            movie[5 + 17790 * i + 2 * j] = (unsigned char)(j / 120 + 24 * i);
        }
    stage_card_in(true);
    stage_bytes("/video/broken.svi", movie, sizeof movie - 1);
    stage_bytes("/video/blue.svi", movie, sizeof movie);
    stage_press('r', 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK_EQ(stage_replayed(), 735);
    stage_wait(80);
    CHECK_EQ(stage_replayed(), 1470);
    stage_press(' ', 0);
    stage_wait(1000);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(stage_picture("pause"));
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(' ', 0);
    stage_press('m', 0);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    stage_wait(400);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("invalid"));
    /* Without the card it is not the file's fault. */
    stage_press(OS_KEY_ESC, 0);
    stage_card_in(false);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("card-gone"));
    stage_close();
    full_screen();
    words();
    TEST_END();
}
