#include "test.h"
#include "../../components/pce/src/internal.h"
#include "builtin.h"
#include "console.h"
#include "stage/stage.h"

extern const os_app_t app_pce;
static pce_t p;
static uint8_t cart[0x60000 + 512];
static int16_t pcm[256];
static unsigned hash;
static const uint8_t *page(void *user, unsigned n)
{
    CHECK(n < 48);
    return user ? (const uint8_t *)user + n * 8192 : NULL;
}
static void picture(void *user, unsigned y, unsigned w, unsigned h, const uint16_t *pixels)
{
    (void)user;
    CHECK(y < h);
    CHECK_EQ(w, 256);
    CHECK_EQ(h, 224);
    for (unsigned i = 0; i < w; i++)
        hash = (hash ^ pixels[i]) * 16777619u;
}
static void core(void)
{
    CHECK(!pce_init(&p, NULL, page, 0, false));
    CHECK(!pce_init(&p, NULL, page, 8192, false));
    cart[8191] = 7;
    CHECK(pce_init(&p, cart, page, 0x60000, false));
    CHECK(p.usa && p.reversed);
    CHECK_EQ(p.cpu.pc, 0xe000);
    CHECK_EQ(p.map[32], 0);
    CHECK_EQ(p.map[64], 32);
    CHECK_EQ(p.map[127], 47);
    cart[8191] = 0xe0;
    /* Decimal ADC, then SET and an ORA into zero page[X]. */
    static const uint8_t code[] = {0xf8, 0x18, 0xa9, 0x99, 0x69, 1,    0xd8,
                                   0xa2, 4,    0xf4, 9,    65,   0x80, 0xfe};
    memcpy(cart, code, sizeof code);
    CHECK(pce_init(&p, cart, page, 8192, false));
    for (unsigned i = 0; i < 8; i++)
        pce_step(&p);
    CHECK_EQ(p.cpu.a, 0);
    CHECK_EQ(p.ram[4], 65);
    CHECK(p.cpu.p & 1);
    pce_write(&p, 0xc00, 0);
    pce_write(&p, 0xc01, 1);
    pce_frame(&p, PCE_I, NULL, pcm);
    CHECK(p.fired);
    CHECK_EQ(pce_read(&p, 0x1000), 254);
    pce_write(&p, 0x1403, 0);
    CHECK(!p.fired);
    pce_video_write(&p, 0, 2);
    pce_video_write(&p, 2, 45);
    pce_video_write(&p, 3, 12);
    CHECK_EQ(p.vram[0], 3117);
    p.reg[17] = 512;
    pce_video_write(&p, 0, 18);
    pce_video_write(&p, 3, 0);
    CHECK(p.dma);
    pce_finish_dma(&p);
    CHECK_EQ(p.vram[512], 3117);
}
static void demo(void)
{
    memcpy(cart, builtin_rom, sizeof builtin_rom);
    CHECK(pce_init(&p, cart, page, sizeof builtin_rom, false));
    for (unsigned f = 1; f <= 165; f++) {
        hash = 2166136261u;
        pce_frame(&p, f >= 30 && f < 50 ? PCE_RIGHT : 0, f == 1 ? NULL : picture, pcm);
        CHECK(!p.error && p.samples >= 183 && p.samples <= 185);
        if (f == 16)
            CHECK_EQ(hash, 0x46a21daeu);
        if (f == 49)
            CHECK_EQ(hash, 0x153dc96du);
    }
    CHECK_EQ(hash, 0x31b39962u);
    bool sounded = false;
    for (unsigned i = 0; i < 140; i++) {
        pce_frame(&p, 0, NULL, pcm);
        for (unsigned j = 0; j < p.samples; j++)
            sounded |= pcm[j] != 0;
    }
    CHECK(sounded);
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
    stage_language("en");
    stage_card_in(false);
    stage_open(&app_pce);
    CHECK(stage_picture("no-card"));
    start();
    CHECK(stage_picture("firefly"));
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    press(OS_KEY_ESC);
    CHECK(stage_picture("pause"));
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    press(OS_KEY_UP);
    start();
    stage_card_in(true);
    memset(cart, 0, sizeof cart);
    /* RAM board with a copier header. Boot counter in page $40. */
    static const uint8_t count[] = {0xd4, 0xa9, 64, 0x53, 4, 0xee, 0, 64, 0x80, 0xfe};
    memcpy(cart + 512, count, sizeof count);
    memcpy(cart + 512 + 0x1f26, "POPULOUS", 8);
    cart[512 + 8191] = 0xe0;
    stage_bytes("/pce/Check.PCE", cart, 8192 + 512);
    stage_bytes("/pce/Forest.pce", builtin_rom, sizeof builtin_rom);
    stage_file("/pce/.hidden.pce", "");
    stage_file("/pce/data.gg", "");
    press(OS_KEY_TAB);
    press(OS_KEY_DOWN);
    CHECK(stage_picture("list"));
    start();
    leave();
    size_t n;
    const uint8_t *save = stage_file_bytes("/pce/Check.PCE.sav", &n);
    CHECK(save && n == 32768 && save[0] == 1);
    start();
    stage_close();
    save = stage_file_bytes("/pce/Check.PCE.sav", &n);
    CHECK(save && save[0] == 2);
    stage_language("ru");
    stage_file("/pce/Check.PCE.sav", "bad");
    stage_open(&app_pce);
    start();
    CHECK(stage_picture("bad-save"));
    stage_close();
}
/* The list with nothing but the built-in game, in the languages of the other pictures. */
static void no_games(const char *language)
{
    stage_card_in(false);
    stage_language(language);
    stage_open(&app_pce);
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
