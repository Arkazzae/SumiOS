#include "test.h"
#include "../../components/pce/src/internal.h"
#include "builtin.h"
#include "console.h"
#include "stage/stage.h"
#include <limits.h>

extern const os_app_t app_pce;
static pce_t p;
static uint8_t cart[0x60000 + 512];
static int16_t pcm[256];
static unsigned hash;
/* Keeps a page for eight requests and not one longer. */
static const uint8_t *page(void *user, unsigned n)
{
    static uint8_t kept[8][8192];
    static unsigned next;
    unsigned bank = n & ~PCE_TURNED;
    CHECK(bank < 48);
    if (!user)
        return NULL;
    uint8_t *data = kept[next++ % 8];
    memcpy(data, (const uint8_t *)user + bank * 8192, 8192);
    if (n & PCE_TURNED)
        pce_turn(data);
    return data;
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
    CHECK_EQ(pce_read(&p, 0xffff), 0xe0);
    cart[8191] = 0xe0;
    /* Decimal ADC, then SET and an ORA into zero page[X]. */
    static const uint8_t code[] = {0xf8, 0x18, 0xa9, 0x99, 0x69, 1,    0xd8,
                                   0xa2, 4,    0xf4, 9,    65,   0x80, 0xfe};
    memcpy(cart, code, sizeof code);
    CHECK(pce_init(&p, cart, page, 8192, false));
    for (unsigned i = 0; i < 8; i++)
        pce_run(&p, p.cycles + 1);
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
/* Starts a program at $e000, at full speed, and lets it run for so many clocks. */
static void program(const uint8_t *code, size_t bytes, unsigned clocks)
{
    memcpy(cart, code, bytes);
    cart[8190] = 0;
    cart[8191] = 0xe0;
    CHECK(pce_init(&p, cart, page, 0x60000, false));
    p.cpu.speed = 3;
    pce_run(&p, clocks);
    CHECK(!p.error);
}
static void timer(unsigned reload, unsigned elapsed)
{
    p.reload = p.timer = reload;
    p.enabled = true;
    p.elapsed = elapsed;
}
static void loops(void)
{
    /* Nothing changes, so only time passes: LDA and BEQ, 12 clocks each. */
    static const uint8_t wait[] = {0xa5, 0x10, 0xf0, 0xfc};
    for (unsigned to = 10000; to < 10030; to++) {
        program(wait, sizeof wait, to);
        CHECK_EQ(p.cycles, (to + 11) / 12 * 12);
    }
    /* Without a jump back the clock of the last loop must not run on indefinitely. */
    program(wait, sizeof wait, 0);
    p.cpu.loop_left = INT_MAX;
    pce_run(&p, 1);
    CHECK_EQ(p.cpu.pc, 0xe002);
    /* The timer ends the wait. Instruction by instruction and all at once come out the same. */
    static const uint8_t tick[] = {0xad, 3, 0x14, 0x29, 4, 0xf0, 0xf9, 0xe6, 0x20, 0x80, 0xfe};
    for (unsigned i = 0; i < 40; i += 3) {
        program(tick, sizeof tick, 1);
        timer(4, i);
        while (!p.ram[0x20])
            pce_run(&p, p.cycles + 1);
        unsigned end = p.cycles;
        CHECK(end > 5 * 3072 - 40 && end < 5 * 3072 + 100);
        program(tick, sizeof tick, 1);
        timer(4, i);
        pce_run(&p, end - 1);
        CHECK_EQ(p.ram[0x20], 1);
        CHECK_EQ(p.cycles, end);
    }
    /* A counter in memory, with registers that stay the same: INC, LDA and BNE, 39 clocks. */
    static const uint8_t count[] = {0xee, 0, 0x21, 0xa9, 1, 0xd0, 0xf9};
    program(count, sizeof count, 39 * 200);
    CHECK_EQ(p.ram[0x100], 200);
    /* Reads of the video memory move its address: LDA with a wait and BRA, 30 clocks. */
    static const uint8_t reads[] = {3, 2, 0xad, 3, 0, 0x80, 0xfb};
    program(reads, sizeof reads, 15 + 30 * 500);
    CHECK_EQ(p.reg[1], 500);
}
static void pages(void)
{
    for (unsigned i = 1; i < 48; i++)
        cart[i * 8192] = i * 5 + 1;
    /* Bank 1 stays at $4000 while banks 2 to 49 pass at $6000. */
    static const uint8_t code[] = {0xa9, 1,    0x53, 4,    0xa2, 2,    0x8a, 0x53, 8,
                                   0x18, 0xad, 0,    0x60, 0x6d, 0,    0x40, 0x65, 0x10,
                                   0x85, 0x10, 0xe8, 0xe0, 50,   0xd0, 0xed, 0x80, 0xfe};
    program(code, sizeof code, 20000);
    unsigned sum = 0;
    for (unsigned i = 2; i < 50; i++) {
        unsigned v = cart[p.map[i] * 8192] + 6u;
        sum = (sum + (v & 255) + (v >> 8)) & 255;
    }
    CHECK_EQ(p.cpu.x, 50);
    CHECK_EQ(p.ram[0x10], sum);
}
static void transfers(void)
{
    /* TII clears memory with bytes it has just written. TIA sends an odd number of bytes. */
    static const uint8_t code[] = {0xa9, 7, 0x8d, 0, 0x22, 0x73, 0, 0x22, 1,    0x22,
                                   0x2c, 1, 3,    0, 0x13, 9,    0x23, 0, 3,    2,
                                   0xe3, 0, 0xe0, 2, 0,    7,    0, 0x80, 0xfe};
    program(code, sizeof code, 9000);
    for (unsigned i = 0; i <= 300; i++)
        CHECK_EQ(p.ram[0x200 + i], 7);
    CHECK_EQ(p.ram[0x200 + 301], 0);
    CHECK_EQ(p.vram[9], 0x07a9);
    CHECK_EQ(p.vram[11], 0x7322);
    CHECK_EQ(p.vram[12], 0);
    CHECK_EQ(p.reg[0], 12);
    CHECK_EQ(p.reg[2], 0x7300);
    /* TDD from the video registers down into the cartridge: only its first byte waits. */
    static const uint8_t down[] = {0xc3, 0, 0, 0, 0x30, 100, 0, 0x80, 0xfe};
    for (unsigned to = 200; to < 240; to++) {
        program(down, sizeof down, to);
        CHECK_EQ(p.cycles, 51 + 3 + (to - 54 + 17) / 18 * 18);
    }
}
static void port(unsigned r, unsigned v)
{
    pce_video_write(&p, 0, r);
    pce_video_write(&p, 2, v);
    pce_video_write(&p, 3, v >> 8);
}
static void row(void *user, unsigned y, unsigned w, unsigned h, const uint16_t *pixels)
{
    (void)user;
    CHECK(y < h);
    for (unsigned i = 0; i < w; i++)
        hash = (hash ^ pixels[i]) * 16777619u;
}
/* Lines full of tiles and sprites of every kind, with the hash that the SolOS core gives. */
static void lines(void)
{
    static const uint8_t code[] = {0x80, 0xfe};
    program(code, sizeof code, 1);
    unsigned r = 1;
    port(0, 0);
    pce_video_write(&p, 0, 2);
    for (unsigned i = 0; i < 32768; i++) {
        r = r * 1103515245u + 12345;
        unsigned v = (r >> 8) & (r >> 16);
        if (i >= 0x7f00) /* The table of sprites. */
            v = i & 3 ? (i & 3) == 1 ? (r >> 16) % 310 : r >> 12 : 64 + (r >> 16) % 240;
        pce_video_write(&p, 2, v);
        pce_video_write(&p, 3, v >> 8);
    }
    pce_video_write(&p, 0x402, 0);
    pce_video_write(&p, 0x403, 0);
    for (unsigned i = 0; i < 512; i++) {
        r = r * 1103515245u + 12345;
        pce_video_write(&p, 0x404, r >> 16);
        pce_video_write(&p, 0x405, r >> 24);
    }
    port(19, 0x7f00);
    pce_blank(&p, 4);
    hash = 2166136261u;
    unsigned hits = 0, full = 0;
    static const uint8_t modes[] = {0xc3, 0x43, 0x83, 0xc0};
    for (unsigned i = 0; i < 960; i++) {
        port(5, modes[i / 240]);
        port(7, i * 5);
        port(9, (i % 8) << 4 | (i / 8 % 2) << 2);
        port(11, i % 5 ? 31 : 63);
        p.scroll = i * 3;
        pce_video_read(&p, 0);
        pce_video_line(&p, i % 240, 240, row);
        unsigned flags = p.status;
        hits += flags & 1;
        full += flags >> 1 & 1;
        /* They are the same when nobody sees the line. */
        pce_video_read(&p, 0);
        pce_video_line(&p, i % 240, 240, NULL);
        CHECK_EQ(p.status, flags);
    }
    CHECK_EQ(hash, 0x17b54636u);
    CHECK_EQ(hits, 26);
    CHECK_EQ(full, 246);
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
    stage_bytes("/games/(USA)/Check.PCE", cart, 8192 + 512);
    stage_opened("/games/(USA)/Check.PCE");
    stage_open(&app_pce);
    stage_wait(500);
    /* Only the file name selects a region. */
    CHECK(!((pce_t *)os_memory(NULL))->usa);
    stage_close();
    save = stage_file_bytes("/games/(USA)/Check.PCE.sav", &n);
    CHECK(save && n == 32768 && save[0] == 1);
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
    loops();
    pages();
    transfers();
    lines();
    demo();
    library();
    for (int i = 0; i < LANGUAGES; i++)
        no_games(languages[i]);
    console_fits();
    TEST_END();
}
