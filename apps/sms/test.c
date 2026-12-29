#include "test.h"
#include "../../components/sms/src/internal.h"
#include "builtin.h"
#include "console.h"
#include "star_gear.h"
#include "stage/stage.h"

extern const os_app_t app_sms;
static sms_t s;
static uint8_t cart[65536 + 512];
static int16_t pcm[256];
static unsigned hash;
static const uint8_t *page(void *user, unsigned n)
{
    CHECK(n < 8);
    return user ? (const uint8_t *)user + n * 8192 : NULL;
}
static void picture(void *user, unsigned y, unsigned w, unsigned h, const uint16_t *pixels)
{
    (void)user;
    CHECK(y < h);
    CHECK_EQ(w, s.gg ? 160 : 256);
    CHECK_EQ(h, s.gg ? 144 : 192);
    for (unsigned i = 0; i < w; i++)
        hash = (hash ^ pixels[i]) * 16777619u;
}
static void core(void)
{
    CHECK(!sms_init(&s, NULL, page, 0, false, false));
    CHECK(!sms_init(&s, NULL, page, 8192, false, false));
    CHECK(sms_init(&s, cart, page, 65536, false, false));
    cart[49153] = 73;
    sms_write(&s, 0xfffd, 3);
    CHECK_EQ(sms_read(&s, 1), 0);
    sms_write(&s, 0xfffe, 3);
    CHECK_EQ(sms_read(&s, 16385), 73);
    sms_write(&s, 0xfffc, 12);
    sms_write(&s, 0x8001, 87);
    CHECK_EQ(s.save[16385], 87);
    sms_write(&s, 0xfffc, 8);
    CHECK_EQ(sms_read(&s, 0x8001), 0);
    /* DD CB indexed rotate, followed by EI and HALT. */
    static const uint8_t code[] = {0xdd, 0x21, 0x10, 0xc0, 0xdd, 0x36, 0xfe,
                                   0x81, 0xdd, 0xcb, 0xfe, 6,    0xfb, 0x76};
    memcpy(cart, code, sizeof code);
    for (int i = 0; i < 8; i++)
        sms_step(&s, false);
    CHECK_EQ(s.ram[14], 3);
    CHECK(s.cpu.halt && s.cpu.iff);
    sms_step(&s, true);
    CHECK_EQ(s.cpu.pc, 56);
    CHECK(sms_init(&s, cart, page, 65536, true, false));
    sms_out(&s, 0xbf, 32);
    sms_out(&s, 0xbf, 192);
    sms_out(&s, 0xbe, 15);
    sms_out(&s, 0xbe, 0);
    CHECK_EQ(s.palette[16], 0xf800);
    hash = 2166136261u;
    sms_frame(&s, SMS_START, picture, pcm);
    CHECK_EQ(sms_in(&s, 0), 64);
    CHECK(sms_init(&s, cart, page, 65536, false, true));
    sms_frame(&s, SMS_START, NULL, pcm);
    CHECK(s.samples > 210 && s.samples < 230);
}
static void demo(void)
{
    memcpy(cart, builtin_rom, sizeof builtin_rom);
    CHECK(sms_init(&s, cart, page, sizeof builtin_rom, false, false));
    bool sounded = false;
    for (unsigned f = 1; f <= 165; f++) {
        hash = 2166136261u;
        sms_frame(&s, f >= 30 && f < 50 ? SMS_RIGHT : 0, picture, pcm);
        CHECK(!s.error && s.samples >= 183 && s.samples <= 185);
        for (unsigned i = 0; i < s.samples; i++)
            sounded |= pcm[i] != 0;
        if (f == 16)
            CHECK_EQ(hash, 0x3234ce0cu);
        if (f == 49)
            CHECK_EQ(hash, 0xdd137c02u);
    }
    CHECK_EQ(hash, 0x8f7a664eu);
    CHECK(!sounded);
    for (unsigned i = 0; i < 95; i++) {
        sms_frame(&s, 0, NULL, pcm);
        for (unsigned j = 0; j < s.samples; j++)
            sounded |= pcm[j] != 0;
    }
    CHECK(sounded);

    /* A Game Gear header alone selects the cropped display and 12-bit palette. */
    memcpy(cart, gear_rom, sizeof gear_rom);
    CHECK(sms_init(&s, cart, page, sizeof gear_rom, false, false));
    CHECK(s.gg);
    for (unsigned f = 1; f <= 165; f++) {
        hash = 2166136261u;
        sms_frame(&s, f >= 30 && f < 50 ? SMS_RIGHT : 0, picture, pcm);
        if (f == 16)
            CHECK_EQ(hash, 0x0c9b7935u);
        if (f == 49)
            CHECK_EQ(hash, 0x62c68307u);
    }
    CHECK_EQ(hash, 0x9dfd1b33u);
    CHECK_EQ(s.ram[3], 1);
}
static void press(unsigned k)
{
    stage_press(k, 0);
}
static void start(void)
{
    press(OS_KEY_ENTER);
    stage_wait(350);
}
static void leave(void)
{
    press(OS_KEY_ESC);
    press(OS_KEY_UP);
    start();
}
static void library(void)
{
    stage_language("pl");
    stage_card_in(false);
    stage_open(&app_sms);
    CHECK(stage_picture("no-card"));
    start();
    CHECK(stage_picture("tide"));
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    press(OS_KEY_ESC);
    CHECK(stage_picture("pause"));
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    press(OS_KEY_UP);
    start();
    stage_card_in(true);
    memset(cart, 0, sizeof cart);
    /* Enable slot 2 SRAM, increment the boot count and halt. */
    static const uint8_t count[] = {0x3e, 8, 0x32, 0xfc, 0xff, 0x21, 0, 0x80, 0x34, 0x76};
    memcpy(cart + 512, count, sizeof count);
    stage_bytes("/sms/Check.SmS", cart, 8192 + 512);
    stage_bytes("/sms/Tide.GG", gear_rom, sizeof gear_rom);
    stage_file("/sms/.hidden.gg", "");
    stage_file("/sms/data.pce", "");
    press(OS_KEY_TAB);
    press(OS_KEY_DOWN);
    CHECK(stage_picture("list"));
    start();
    leave();
    size_t n;
    const uint8_t *save = stage_file_bytes("/sms/Check.SmS.sav", &n);
    CHECK(save && n == 32768 && save[0] == 1);
    start();
    stage_card_space(0);
    leave();
    CHECK(stage_picture("save-failed"));
    stage_card_space(1024);
    start();
    save = stage_file_bytes("/sms/Check.SmS.sav", &n);
    CHECK(save && n == 32768 && save[0] == 2);
    press(OS_KEY_DOWN);
    start();
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK(stage_picture("gear"));
    leave();
    stage_close();
}
/* The list with nothing but the built-in game, in the languages of the other pictures. */
static void no_games(const char *language)
{
    stage_card_in(false);
    stage_language(language);
    stage_open(&app_sms);
    CHECK(pictured("no-card", language));
    stage_close();
    stage_card_in(true);
    stage_language("en");
}
int main(void)
{
    core();
    demo();
    library();
    for (int i = 0; i < LANGUAGES; i++)
        no_games(languages[i]);
    console_fits();
    TEST_END();
}
