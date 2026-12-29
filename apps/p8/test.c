#include "test.h"
#include "machine.h"
#include "p8_carts.h"
#include "cartridge.h"
#include "stage/stage.h"
#include <string.h>

extern const os_app_t app_p8;
static p8_t p;
static int16_t pcm[P8_SAMPLES];
static size_t samples;

#define CART "pico-8 cartridge // http://www.pico-8.com\nversion 42\n__lua__\n"

static p8_result_t load(const char *cart)
{
    return p8_load(&p, cart, strlen(cart), NULL);
}

static void tick(uint8_t buttons)
{
    CHECK_EQ(p8_frame(&p, buttons, pcm, &samples), P8_OK);
}

static void interpreter(void)
{
    CHECK_EQ(load(CART "local n=0\n"
                       "function pow2(k) if k==0 then return 1 end return 2*pow2(k-1) end\n"
                       "function _init() a,b=1,2 a,b=b,a t={x=2,3,4} t.x+=a+b\n"
                       " for i=3,1,-1 do n+=i end\n"
                       " for v in all(t) do n+=v end\n"
                       " if (n==13) n+=t.x\n"
                       " poke(1,n,pow2(4),-5%3,flr(-1.5),ceil(0.5),0x1a,0b110)\n"
                       " poke4(8,3.5*2.5) poke(12,peek4(8)*4)\n"
                       " if false and bad() or true then poke(13,1) end end\n"
                       "function _update60() if btnp(4) then n+=1 end poke(0,n) end\n"
                       "function _draw() cls(n) end\n"),
             P8_OK);
    tick(P8_O);
    CHECK_EQ(p.fps, 60);
    static const uint8_t expected[] = {19, 18, 16, 1, 254, 1, 26, 6, 0, 192, 8, 0, 35, 1};
    CHECK(!memcmp(p.ram, expected, sizeof expected));
    CHECK_EQ(p8_pixel(&p, 0, 0), 3);
    size_t total = samples;
    for (int i = 1; i < 60; i++) {
        tick(i < 31 ? P8_O : 0);
        total += samples;
    }
    CHECK_EQ(total, P8_RATE);
    CHECK_EQ(p.ram[0], 20);
    tick(P8_O);
    CHECK_EQ(p.ram[0], 21);

    CHECK_EQ(load(CART "function _update60() end\n"
                       "function _draw() poke4(0,t()) _update60=nil end"),
             P8_OK);
    tick(0);
    CHECK_EQ(samples, 183);
    tick(0);
    CHECK_EQ(samples, 368);
    CHECK_EQ(p.ram[0] + 256 * p.ram[1], 65536 / 60);

    CHECK_EQ(load(CART "a={1,2,3,4} sum=0\n"
                       "foreach(a,function(i) sum+=i del(a,i) end)\n"
                       "function _update()\n"
                       " if (btn(⬅️) and btn(❎)) poke(0,sum) else poke(0,#a)\n"
                       "end"),
             P8_OK);
    tick(P8_LEFT | P8_X);
    CHECK_EQ(p.ram[0], 10);
    tick(P8_O);
    CHECK_EQ(p.ram[0], 0);
    CHECK_EQ(load(CART "while true do for i=1,4 do cls(i) flip() end end"), P8_OK);
    for (int i = 0; i < 30; i++) {
        tick(0);
        CHECK_EQ(p8_pixel(&p, 127, 127), 1 + i % 4);
    }
    CHECK_EQ(p.fps, 30);

    CHECK_EQ(load(CART "a={} x=0 function _update() x+=1 local t={x=x} t.self=t add(a,t)\n"
                       " for v in all(a) do if v.x<=x-5 then del(a,v) end end\n"
                       " poke(0,#a,a[1].x) end\n"
                       "function _draw() cls() print('frame '..x,0,0,7) end"),
             P8_OK);
    for (int i = 0; i < 2000; i++)
        tick(0);
    CHECK_EQ(p.ram[0], 5);
    CHECK_EQ(p.ram[1], 1996 & 255);
}

#define Z16  "0000000000000000"
#define Z64  Z16 Z16 Z16 Z16
#define Z128 Z64 Z64
static void cartridge(void)
{
    static const char cart[] =
        CART "function _init() sfx(0) end\n"
             "function _draw() cls(1) spr(1,1,1) map(0,0,10,10,1,1,4)\n"
             " camera(1,1) clip(20,20,10,10) rectfill(-100,-100,100,100,9) clip() camera()\n"
             " pal(9,12,1) line(90,40,90,80,7) circfill(100,100,4,8)\n"
             " mset(1,32,14) poke(0x4300,sget(2,64),fget(1)) end\n"
             "__gfx__\n000000008b000000" Z16 Z16 Z16 Z64 "\n"
             "__gff__\n0004000000000000" Z16 Z16 Z16 Z64 Z128 "\n"
             "__map__\n0100000000000000" Z16 Z16 Z16 Z64 Z128 "\n"
             "__sfx__\n0003000018570000" Z128 Z16 "00000000\n"
             "__music__\n04 00414243\n";
    memcpy(p.cart, cart, sizeof cart);
    CHECK_EQ(p8_load(&p, p.cart, sizeof cart - 1, NULL), P8_OK);
    tick(0);
    CHECK_EQ(p.ram[4], 0xb8);
    CHECK_EQ(p.ram[0x4300], 14);
    CHECK_EQ(p.ram[0x4301], 4);
    CHECK_EQ(p.ram[0x3102], 0xc2);
    CHECK_EQ(p8_pixel(&p, 1, 1), 8);
    CHECK_EQ(p8_pixel(&p, 2, 1), 11);
    CHECK_EQ(p8_pixel(&p, 3, 1), 1);
    CHECK_EQ(p8_pixel(&p, 10, 10), 8);
    CHECK_EQ(p8_pixel(&p, 11, 10), 11);
    CHECK_EQ(p8_pixel(&p, 20, 20), 12);
    CHECK_EQ(p8_pixel(&p, 30, 30), 1);
    CHECK_EQ(p8_pixel(&p, 90, 61), 7);
    CHECK_EQ(p8_pixel(&p, 100, 102), 8);
    bool sound = false;
    for (size_t i = 0; i < samples; i++)
        if (pcm[i])
            sound = true;
    CHECK(sound);
    size_t total = samples;
    for (int i = 1; i < 30; i++) {
        tick(0);
        total += samples;
    }
    CHECK_EQ(total, P8_RATE);
    for (size_t i = 0; i < samples; i++)
        CHECK_EQ(pcm[i], 0);
}

static void pngs(void)
{
    static const struct {
        const uint8_t *data;
        size_t size;
    } carts[] = {
        {png_plain, sizeof png_plain}, {png_legacy, sizeof png_legacy}, {png_pxa, sizeof png_pxa}};
    for (unsigned i = 0; i < 3; i++) {
        CHECK_EQ(p8_load(&p, carts[i].data, carts[i].size, NULL), P8_OK);
        tick(0);
        CHECK_EQ(p8_pixel(&p, 0, 0), 11);
        CHECK_EQ(p8_pixel(&p, 1, 0), 7);
        CHECK_EQ(p8_pixel(&p, 2, 0), 12);
    }
    CHECK_EQ(p8_load(&p, png_bad, sizeof png_bad, NULL), P8_BAD_CART);
    CHECK_EQ(p8_load(&p, png_pxa, sizeof png_pxa - 1, NULL), P8_BAD_CART);
    memcpy(p.cart, png_plain, sizeof png_plain);
    p.cart[45] ^= 1;
    CHECK_EQ(p8_load(&p, p.cart, sizeof png_plain, NULL), P8_BAD_CART);
}

static void limits(void)
{
    CHECK_EQ(load("garbage"), P8_BAD_CART);
    CHECK_EQ(load(CART "cls()\n__gfx__\nzzzz\n"), P8_BAD_CART);
    CHECK_EQ(load(CART "cls()\n__sfx__\n1234"), P8_BAD_CART);
    CHECK_EQ(load(CART "a=1\nif then"), P8_SYNTAX);
    CHECK_EQ(p.line, 2);
    CHECK_EQ(load(CART "t={} t[1]=t t.missing()"), P8_OK);
    CHECK_EQ(p8_frame(&p, 0, NULL, &samples), P8_RUNTIME);
    CHECK_EQ(samples, 0);
    CHECK_EQ(load(CART "while true do end"), P8_OK);
    CHECK_EQ(p8_frame(&p, 0, NULL, NULL), P8_BUDGET);
    CHECK_EQ(load(CART "function f() f() end f()"), P8_OK);
    CHECK_EQ(p8_frame(&p, 0, NULL, NULL), P8_FULL);
    CHECK_EQ(load(CART "a=(((((((((((((((((((((((((((((((((((((1"), P8_FULL);
    CHECK_EQ(load(CART "for i=1,500 do t={} end"), P8_OK);
    CHECK_EQ(p8_frame(&p, 0, NULL, NULL), P8_FULL);
    CHECK_EQ(load(CART "cls(6) stop() cls(9)"), P8_OK);
    tick(0);
    CHECK(p.stopped);
    CHECK_EQ(p8_pixel(&p, 0, 0), 6);
}

static void press(unsigned code)
{
    stage_press(code, 0);
}
static void start(void)
{
    press(OS_KEY_ENTER);
    stage_wait(300);
}
static void leave(void)
{
    press(OS_KEY_ESC);
    press(OS_KEY_UP);
    press(OS_KEY_ENTER);
    stage_wait(250);
}

/* Before the first game is on the card, without one and with one. */
static void no_games(const char *language)
{
    stage_card_in(false);
    stage_language(language);
    stage_open(&app_p8);
    CHECK(pictured("no-card", language));
    stage_close();
    stage_card_in(true);
    stage_open(&app_p8);
    CHECK(pictured("empty", language));
    stage_close();
}

/* A long folder gets no word for the first moment, and the places stay as they are while the app
 * looks at the card again. */
static void nothing(void)
{
    stage_language("en");
    char path[40];
    for (int i = 0; i < 1100; i++) {
        snprintf(path, sizeof path, "/p8/note-%d.txt", i);
        stage_file(path, "");
    }
    stage_open(&app_p8);
    CHECK(stage_picture("starting"));
    stage_wait(350);
    CHECK(stage_picture("starting"));
    stage_wait(100);
    CHECK(stage_picture("reading"));
    stage_wait(300);
    CHECK(stage_picture("empty-en"));
    for (int i = 0; i < 60; i++) {
        stage_wait(50);
        CHECK(stage_picture("empty-en"));
    }
    stage_close();
    for (int i = 0; i < 1100; i++) {
        snprintf(path, sizeof path, "/p8/note-%d.txt", i);
        CHECK(os_remove(path));
    }
}

static void builtin(void)
{
    stage_card_in(false);
    stage_language("pl");
    stage_open(&app_p8);
    CHECK(stage_picture("no-card"));
    start();
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK(stage_picture("glow-title"));
    CHECK(stage_replayed() > 2000);
    press(OS_KEY_ENTER);
    stage_hold(OS_KEY_RIGHT, 400);
    CHECK(stage_picture("glow-play"));
    press('z');
    stage_wait(200);
    CHECK(stage_picture("glow-pulse"));
    press(OS_KEY_ESC);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(stage_picture("pause"));
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    press(OS_KEY_ESC);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    press(OS_KEY_ESC);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    press(OS_KEY_ESC);
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    leave();
    stage_close();
    stage_card_in(true);
}

/* A cartridge the player does not understand. */
static void syntax(const char *language)
{
    stage_language(language);
    stage_open(&app_p8);
    press(OS_KEY_DOWN);
    start();
    CHECK(pictured("syntax", language));
    stage_close();
}

static void files(void)
{
    stage_language("en");
    stage_file("/p8/test.txt", "ignore");
    stage_file("/p8/.hidden.p8", "ignore");
    stage_file("/p8/Unknown.p8", "bad");
    stage_file("/p8/Loop.p8", CART "while true do end");
    stage_file("/p8/Glow Tide.P8", CART "function _init() cartdata('abc') dset(0,dget(0)+1) end\n"
                                        "function _update() if btnp(5) then dset(1,3.5) end end\n"
                                        "function _draw() cls(12) end");
    stage_open(&app_p8);
    CHECK(stage_picture("list"));
    press(OS_KEY_DOWN);
    start();
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK(stage_picture("card"));
    press('x');
    stage_wait(50);
    leave();
    size_t n;
    const uint8_t *save = stage_file_bytes("/p8/Glow Tide.sav", &n);
    CHECK(save && n == P8_SAVE && save[2] == 1 && save[5] == 128 && save[6] == 3);
    stage_close();
    stage_open(&app_p8);
    CHECK(stage_picture("selected"));
    start();
    stage_card_space(0);
    leave();
    CHECK(stage_picture("save-failed"));
    save = stage_file_bytes("/p8/Glow Tide.sav", &n);
    CHECK(save && save[2] == 1);
    stage_card_space(1024);
    press(OS_KEY_ENTER);
    stage_wait(100);
    save = stage_file_bytes("/p8/Glow Tide.sav", &n);
    CHECK(save && save[2] == 2);
    press(OS_KEY_DOWN);
    start();
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(stage_picture("loop"));
    press(OS_KEY_ESC);
    press(OS_KEY_DOWN);
    start();
    CHECK(stage_picture("bad-cart"));
    press(OS_KEY_ENTER);
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    stage_file("/p8/Unknown.p8", CART "function _init(\n");
    for (int i = 0; i < LANGUAGES; i++)
        syntax(languages[i]);
    stage_language("ru");
    stage_file("/p8/Glow Tide.sav", "bad");
    stage_open(&app_p8);
    press(OS_KEY_UP);
    start();
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(stage_picture("bad-save"));
    stage_close();
    CHECK(!strcmp(stage_file_text("/p8/Glow Tide.sav"), "bad"));
    stage_bytes("/p8/Glow Tide.p8.PNG", png_pxa, sizeof png_pxa);
    stage_file("/p8/Glow Tide.png", "ignored");
    stage_open(&app_p8);
    press(OS_KEY_UP);
    start();
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK_EQ(stage_pixels()[LCD_Y * 240 + LCD_X], gfx_rgb(0, 228, 54));
    stage_close();

    stage_file("/games/set/Counter.p8",
               CART "function _init() cartdata('abc') dset(0,dget(0)+1) end");
    stage_opened("/games/set/Counter.p8");
    stage_open(&app_p8);
    stage_wait(500);
    stage_close();
    save = stage_file_bytes("/games/set/Counter.p8.sav", &n);
    CHECK(save && n == P8_SAVE && save[2] == 1);
}

static void long_reads(void)
{
    /* Padding in the ignored label section takes the file to the exact limit. */
    static char large[P8_CART_MAX + 1] = CART "cls(11)\n__label__\n";
    size_t start_padding = strlen(large);
    memset(large + start_padding, '0', sizeof large - start_padding);
    CHECK_EQ(p8_load(&p, large, sizeof large, NULL), P8_BAD_CART);
    stage_forget();
    stage_language("pl");
    stage_bytes("/p8/A.p8", large, P8_CART_MAX);
    stage_bytes("/p8/B.p8", large, sizeof large);
    stage_open(&app_p8);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    stage_wait(50);
    press(OS_KEY_ESC);
    stage_wait(500);
    CHECK(stage_is_open() && stage_voice() == OS_VOICE_OFF);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("loading"));
    stage_card_in(false);
    stage_wait(500);
    CHECK(stage_picture("unread"));
    CHECK(stage_is_open() && stage_voice() == OS_VOICE_OFF);
    stage_card_in(true);
    press(OS_KEY_ESC);
    press(OS_KEY_ENTER);
    stage_wait(500);
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK_EQ(stage_pixels()[LCD_Y * 240 + LCD_X], gfx_rgb(0, 228, 54));
    leave();
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    stage_wait(500);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    press(OS_KEY_ESC);
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_TOO_LARGE, OS_FONT_17_BOLD, 140, 2},
        {TEXT_RUNTIME, OS_FONT_17_BOLD, 140, 2},
        {TEXT_BUDGET, OS_FONT_17_BOLD, 140, 2},
        {TEXT_FULL, OS_FONT_17_BOLD, 140, 2},
        {TEXT_LOADING, OS_FONT_17_BOLD, 140, 2},
        {TEXT_SAVING, OS_FONT_17_BOLD, 140, 2},
        {TEXT_PAUSE, OS_FONT_12, 48, 0},
    };
    cartridge_fits();
    WORDS_FIT(places);
    both_fit(TEXT_SOUND, OS_FONT_15_BOLD, TEXT_UNAVAILABLE, OS_FONT_14, 204);
}

int main(void)
{
    interpreter();
    cartridge();
    pngs();
    limits();
    for (int i = 0; i < LANGUAGES; i++)
        no_games(languages[i]);
    nothing();
    builtin();
    files();
    long_reads();
    words();
    TEST_END();
}
