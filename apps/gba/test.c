#include "test.h"
#include "../../components/gba/src/internal.h"
#include "builtin.h"
#include "console.h"
#include "machine.h"
#include "stage/stage.h"

extern const os_app_t app_gba;
static _Alignas(gba_t) uint8_t ram[OS_BLOCK_MAX];
static gba_t *const g = (gba_t *)(void *)ram;
static uint8_t pages[GBA_WRITABLE * GBA_PAGE];
static uint32_t hash;
static bool read_rom(void *user, unsigned off, void *data, unsigned bytes)
{
    (void)user;
    CHECK(off + bytes <= sizeof sun_rom);
    memcpy(data, sun_rom + off, bytes);
    return true;
}
static bool spill(void *user, unsigned offset, void *data, bool write)
{
    (void)user;
    CHECK(offset + GBA_PAGE <= sizeof pages);
    if (write)
        memcpy(pages + offset, data, GBA_PAGE);
    else
        memcpy(data, pages + offset, GBA_PAGE);
    return true;
}
static void capture(void *user, unsigned y, const uint16_t *p)
{
    (void)user;
    CHECK(y < 160);
    for (unsigned x = 0; x < 240; x++)
        hash = (hash ^ p[x]) * 16777619u;
}
static void demo(void)
{
    CHECK_EQ(gba_init(g, 1024, NULL, sizeof sun_rom, read_rom, NULL), GBA_MEMORY);
    CHECK_EQ(gba_init(g, sizeof ram, NULL, 0, read_rom, NULL), GBA_BAD);
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
    /* Cumulative BGR555 hashes from the SolOS Rust implementation. */
    hash = 2166136261u;
    for (int i = 0; i < 60; i++) {
        unsigned pad = i == 8 ? GBA_START : i >= 10 && i < 28 ? GBA_UP : 0;
        CHECK_EQ(gba_frame(g, pad, capture), GBA_OK);
        if (i == 6)
            CHECK_EQ(hash, 0xb3aad06au);
        if (i == 12)
            CHECK_EQ(hash, 0xb032b1b4u);
    }
    CHECK_EQ(hash, 0xeb46921au);
    CHECK_EQ(g->oam[0], 36);
    CHECK_EQ(g->swapped, 0);
}
static void paging(void)
{
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, spill), GBA_OK);
    gba_fill(g, 0x02000000, 262144, 0x12345678);
    CHECK_EQ(g->used, 1);
    CHECK_EQ(gba_read(g, 0x0203fffe, 2), 0x1234);
    for (unsigned i = 0; i < 256; i++) {
        if (!(i % 32))
            g->reads = g->writes = 0;
        gba_write(g, 0x02000004 + i * 1024, 0x43210000 + i, 4);
    }
    CHECK(g->swapped > 0);
    for (unsigned i = 0; i < 256; i++) {
        if (!(i % 32))
            g->reads = g->writes = 0;
        CHECK_EQ(gba_read(g, 0x02000004 + i * 1024, 4), 0x43210000 + i);
        CHECK_EQ(gba_read(g, 0x02000008 + i * 1024, 4), 0x12345678);
    }
    gba_fill(g, 0x02000000, 262144, 0);
    CHECK_EQ(gba_read(g, 0x02000004, 4), 0);
    CHECK_EQ(gba_read(g, 0x0203fc04, 4), 0);
    CHECK_EQ(g->error, GBA_OK);
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
    for (unsigned i = 0; i <= g->slots; i++)
        gba_write(g, 0x02000004 + i * 1024, i + 1, 4);
    CHECK_EQ(g->error, GBA_MEMORY);
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, spill), GBA_OK);
    for (unsigned i = 0; i < 256; i++)
        gba_write(g, 0x02000004 + i * 1024, i + 1, 4);
    CHECK_EQ(g->error, GBA_BUSY);
}
static void pipeline(void)
{
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
    /* STR overwrites the next word. An ARM7 has already fetched it. */
    g->cpu.pc = 0x06014000;
    g->cpu.r[0] = g->cpu.pc + 4;
    wr32(g->vram + 0x14000, 0xe5801000);
    wr32(g->vram + 0x14004, 0xe3a0202a);
    wr32(g->vram + 0x14008, 0xeafffffe);
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.r[2], 42);
    CHECK_EQ(rd32(g->vram + 0x14004), 0);
    /* The polling shortcut can wait on VCOUNT. It must not swallow a
     * decrement loop or skip over a display event. */
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
    g->cpu.pc = 0x03000000;
    g->cpu.psr |= THUMB;
    g->cpu.r[1] = 0x04000006;
    wr16(g->iwram, 0x8808);
    wr16(g->iwram + 2, 0x2807);
    wr16(g->iwram + 4, 0xd3fc);
    wr16(g->iwram + 6, 0xe7fe);
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.r[0], 7);
    CHECK_EQ(g->cpu.pc, 0x03000006);
}
static void press(unsigned code)
{
    stage_press(code, 0);
}
static void start(void)
{
    press(OS_KEY_ENTER);
    stage_wait(260);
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
    stage_open(&app_gba);
    CHECK(stage_picture("no-card"));
    start();
    CHECK(stage_picture("sun-run"));
    start();
    CHECK(stage_picture("flight"));
    press(OS_KEY_ESC);
    CHECK(stage_picture("pause"));
    press(OS_KEY_UP);
    start();
    stage_card_in(true);
    /* An ARM counter in battery RAM. Default SRAM is erased to FF. */
    uint8_t cart[512] = {0};
    wr32(cart, 0xea00002e);
    wr32(cart + 192, 0xe3a0040e);
    wr32(cart + 196, 0xe5d01000);
    wr32(cart + 200, 0xe2811001);
    wr32(cart + 204, 0xe5c01000);
    wr32(cart + 208, 0xeafffffe);
    stage_bytes("/gba/Counter.GBA", cart, sizeof cart);
    stage_bytes("/gba/Flight.gba", sun_rom, sizeof sun_rom);
    stage_file("/gba/ignored.gb", "");
    stage_file("/gba/.hidden.gba", "");
    press(OS_KEY_TAB);
    press(OS_KEY_DOWN);
    CHECK(stage_picture("list"));
    start();
    leave();
    size_t n;
    const uint8_t *save = stage_file_bytes("/gba/Counter.GBA.sav", &n);
    CHECK(save && n == 32768 && save[0] == 0 && save[1] == 255);
    start();
    stage_close();
    save = stage_file_bytes("/gba/Counter.GBA.sav", &n);
    CHECK(save && save[0] == 1);
    stage_language("ru");
    stage_file("/gba/Counter.GBA.sav", "bad");
    stage_open(&app_gba);
    start();
    CHECK(stage_picture("bad-save"));
    stage_close();
    CHECK(!strcmp(stage_file_text("/gba/Counter.GBA.sav"), "bad"));
    stage_language("en");
    stage_open(&app_gba);
    machine_t m;
    CHECK(!gba_open(&m, "Flight.gba"));
    CHECK(!gba_play(&m, NULL, 0));
    for (unsigned i = 0; i < m.gba->slots + 2; i++)
        gba_write(m.gba, 0x02000004 + i * 1024, i + 1, 4);
    CHECK(m.scratch && m.gba->swapped);
    CHECK_EQ(gba_read(m.gba, 0x02000004, 4), 1);
    /* A save must survive leaving SRAM on the card and reading it
     * back into a full cache with no spare app-sized buffers. */
    for (unsigned i = 0; i < 32; i++)
        gba_write(m.gba, 0x0e000003 + i * 1024, i + 1, 1);
    for (unsigned i = 0; i < m.gba->slots; i++) {
        if (!(i % 16))
            m.gba->reads = m.gba->writes = 0;
        gba_write(m.gba, 0x02000008 + i * 1024, i + 1, 4);
    }
    CHECK(!m.gba->resident[256]);
    CHECK(gba_save(&m));
    save = stage_file_bytes("/gba/Flight.gba.sav", &n);
    CHECK(save && n == 32768);
    if (save && n == 32768)
        for (unsigned i = 0; i < 32; i++)
            CHECK_EQ(save[i * 1024 + 3], i + 1);

    gba_close(&m);
    stage_card_in(true);
    CHECK(!gba_open(&m, "Flight.gba"));
    stage_card_in(false);
    CHECK_EQ(gba_read(m.gba, 0x08001400, 4), 0);
    CHECK_EQ(m.gba->error, GBA_IO);
    stage_card_in(true);
    gba_close(&m);
    stage_close();
}
/* The list with nothing but the built-in game, in the languages of the other pictures. */
static void no_games(const char *language)
{
    stage_card_in(false);
    stage_language(language);
    stage_open(&app_gba);
    CHECK(pictured("no-card", language));
    stage_close();
    stage_card_in(true);
    stage_language("en");
}
/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_READING, OS_FONT_14, 216, 0},
        {TEXT_UNSUPPORTED, OS_FONT_17_BOLD, 216, 0},
        {TEXT_STOPPED, OS_FONT_17_BOLD, 216, 0},
    };
    console_fits();
    WORDS_FIT(places);
}
int main(void)
{
    demo();
    paging();
    pipeline();
    library();
    for (int i = 0; i < LANGUAGES; i++)
        no_games(languages[i]);
    words();
    TEST_END();
}
