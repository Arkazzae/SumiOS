#include "test.h"
#include "../../components/snes/src/internal.h"
#include "machine.h"
#include "sky.h"
#include "cartridge.h"
#include "stage/stage.h"

extern const os_app_t app_snes;
static snes_t s;
static _Alignas(4) uint8_t mem[SNES_RAM + 32768];
static uint8_t cart[98304 + 512];
static unsigned rom_bytes;

static const uint8_t *page(void *user, unsigned offset)
{
    CHECK_EQ(offset % SNES_PAGE, 0);
    CHECK(offset + SNES_PAGE <= rom_bytes);
    return user ? (const uint8_t *)user + offset : NULL;
}

static snes_result_t boot(unsigned size)
{
    rom_bytes = size;
    return snes_init(&s, mem, sizeof mem, size, page, cart);
}

static uint8_t *header(uint8_t *data, bool high)
{
    uint8_t *h = data + (high ? 0xffc0 : 0x7fc0);
    h[21] = high ? 0x31 : 0x20;
    h[22] = 2;
    h[23] = high ? 6 : 5;
    h[24] = 3;
    h[61] = 128;
    return h;
}

static void mapping(void)
{
    CHECK_EQ(boot(0), SNES_BAD_ROM);
    CHECK_EQ(boot(SNES_MAX + 32768), SNES_BAD_ROM);
    CHECK_EQ(boot(0x8001), SNES_BAD_ROM);
    CHECK_EQ(boot(32768), SNES_BAD_ROM);
    CHECK_EQ(snes_init(&s, mem, sizeof mem, 32768, page, NULL), SNES_IO);
    uint8_t *h = header(cart, false);
    h[22] = 0x13;
    CHECK_EQ(boot(32768), SNES_CHIP);
    h[22] = 2;
    CHECK_EQ(snes_init(&s, mem, SNES_RAM, 32768, page, cart), SNES_NO_RAM);
    h[24] = 5;
    CHECK_EQ(boot(98304), SNES_OK);
    CHECK(!s.hirom && !s.pal && s.battery && !s.dirty);
    CHECK_EQ(s.save_size, 32768);
    cart[0] = 11;
    cart[65536] = 22;
    CHECK_EQ(snes_read(&s, 0x808000), 11);
    CHECK_EQ(snes_read(&s, 0x038000), 22);
    snes_write(&s, 0x700099, 0xab);
    CHECK_EQ(snes_read(&s, 0xf00099), 0xab);
    CHECK(s.dirty);
    snes_write(&s, 0x7e002a, 0x77);
    CHECK_EQ(snes_read(&s, 0x80002a), 0x77);
    memset(cart, 0, sizeof cart);
    h = header(cart, true);
    h[25] = 2;
    CHECK_EQ(boot(65536), SNES_OK);
    CHECK(s.hirom && s.pal);
    cart[32768] = 10;
    CHECK_EQ(snes_read(&s, 0xc08000), 10);
    snes_write(&s, 0xa06003, 0x88);
    CHECK_EQ(snes_read(&s, 0x206003), 0x88);
    CHECK_EQ(s.sram[3], 0x88);
}

static void processor(void)
{
    memset(cart, 0, sizeof cart);
    header(cart, false);
    /* Push twice at $0100, then compute 99 + 1 and 00 - 1 in decimal. */
    static const uint8_t program[] = {
        0xa2, 0,    0x9a, 0xa9, 0x11, 0x48, 0xa9, 0x22, 0x48, 0xf8, 0x18,
        0xa9, 0x99, 0x69, 1,    0x85, 0,    0xe9, 1,    0x85, 1,    0xcb,
    };
    memcpy(cart, program, sizeof program);
    CHECK_EQ(boot(32768), SNES_OK);
    snes_write(&s, 0x4200, 1);
    CHECK_EQ(snes_frame(&s, SNES_A | SNES_B | SNES_LEFT, NULL, NULL), SNES_OK);
    CHECK(s.cpu.wait);
    CHECK_EQ(s.ram[0x100], 0x11);
    CHECK_EQ(s.ram[0x1ff], 0x22);
    CHECK_EQ(s.ram[0], 0);
    CHECK_EQ(s.ram[1], 0x99);
    CHECK_EQ(snes_read(&s, 0x4218), 0x80);
    CHECK_EQ(snes_read(&s, 0x4219), 0x82);
    snes_write(&s, 0x4016, 1);
    snes_write(&s, 0x4016, 0);
    CHECK_EQ(snes_read(&s, 0x4016), 1);
    CHECK_EQ(snes_read(&s, 0x4016), 0);
    CHECK_EQ(snes_read(&s, 0x4210), 0x82);
    CHECK_EQ(snes_read(&s, 0x4210), 2);
    snes_write(&s, 0x4202, 0xff);
    snes_write(&s, 0x4203, 3);
    CHECK_EQ(snes_read(&s, 0x4217), 2);
    snes_write(&s, 0x4204, 7);
    snes_write(&s, 0x4206, 3);
    CHECK_EQ(snes_read(&s, 0x4214), 2);
    CHECK_EQ(snes_read(&s, 0x4216), 1);
}

/* Instructions fetched from ports see the beam at the time of the operand read. */
static void port_operands(void)
{
    memset(cart, 0, sizeof cart);
    header(cart, false);
    /* $2136 returns $09 (ORA immediate). Reading $2137 latches the beam. */
    for (unsigned wide = 0; wide <= 1; wide++) {
        CHECK_EQ(boot(32768), SNES_OK);
        s.ppu.matrix[0] = 0x2400;
        s.ppu.matrix[1] = 0x4000;
        s.cpu.pc = 0x2136;
        if (wide) {
            s.cpu.emu = false;
            s.cpu.p &= ~M;
        }
        snes_execute(&s, 1);
        CHECK_EQ(s.cycles, 2 + wide);
        CHECK_EQ(s.ppu.latched_h, 2 * s.cycles);
    }
    /* $4211 returns $80 (BRA), then $4212 sees horizontal blanking. */
    CHECK_EQ(boot(32768), SNES_OK);
    s.irq = true;
    s.cpu.pc = 0x4211;
    s.cycles = SNES_HBLANK - 1;
    snes_execute(&s, SNES_HBLANK);
    CHECK_EQ(s.cpu.pc, 0x4213 + 64);
}

/* A program changes one IRQ register on line 0 while its handler counts the IRQs of a frame. */
static void interrupts(void)
{
    static const struct {
        uint8_t mode, h, reg, value;
        unsigned count;
        bool blank; /* Every IRQ comes in horizontal blanking. */
    } cases[] = {
        /* Unchanged: every line, one line and one dot of one line. */
        {0x10, 200, 0x07, 200, 262, false},
        {0x20, 200, 0x09, 0, 1, false},
        {0x30, 200, 0x09, 0, 1, false},
        /* Stopped before the dot. */
        {0x10, 200, 0x00, 0, 0, false},
        {0x30, 200, 0x00, 0, 0, false},
        /* Moved to line 5 or 256. V-IRQ alone has already come at the line's start. */
        {0x30, 200, 0x09, 5, 1, false},
        {0x30, 200, 0x0a, 1, 1, false},
        {0x20, 200, 0x09, 5, 2, false},
        /* Moved to a later dot, one that has passed and one that no line has. */
        {0x10, 44, 0x08, 1, 262, true},
        {0x10, 200, 0x07, 0, 261, false},
        {0x30, 200, 0x07, 0, 0, false},
        {0x10, 200, 0x08, 1, 0, false},
        /* Without H the whole line matches. */
        {0x30, 200, 0x00, 0x20, 1, false},
    };
    memset(cart, 0, sizeof cart);
    header(cart, false);
    put_word(cart + 0x7ffe, 0x8010);
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        /* LDA #value, STA $42xx, CLI, then WAI in a loop. */
        const uint8_t program[] = {0xa9, cases[i].value, 0x8d, cases[i].reg, 0x42,
                                   0x58, 0xcb,           0x80, 0xfd};
        /* INC $00, LDA $4212, AND $01, STA $01, LDA $4211, RTI */
        static const uint8_t handler[] = {0xe6, 0, 0xad, 0x12, 0x42, 0x25, 1,
                                          0x85, 1, 0xad, 0x11, 0x42, 0x40};
        memcpy(cart, program, sizeof program);
        memcpy(cart + 16, handler, sizeof handler);
        CHECK_EQ(boot(32768), SNES_OK);
        s.ram[1] = 64;
        snes_write(&s, 0x4207, cases[i].h);
        snes_write(&s, 0x4200, cases[i].mode);
        CHECK_EQ(snes_frame(&s, 0, NULL, NULL), SNES_OK);
        CHECK_EQ(s.ram[0], cases[i].count & 255);
        CHECK_EQ(s.ram[1] == 64, cases[i].blank || !cases[i].count);
        if (!cases[i].count)
            CHECK_EQ(snes_read(&s, 0x4211), 0);
        CHECK_EQ(snes_read(&s, 0x4210), 0x82);
        CHECK_EQ(snes_read(&s, 0x4210), 2);
    }
}

/* The core leaves out the rounds of a loop that only waits. What such a loop sees and when it
 * ends must not change, and a loop with an effect has to run every time. */
static void loops(void)
{
    static const struct {
        uint8_t code[24];
        unsigned at, count; /* A byte of work RAM after three frames. */
    } cases[] = {
        /* INC $20, BRA. */
        {{0xe6, 0x20, 0x80, 0xfc}, 0x20, 54},
        /* LDA $2180, BNE, INC $20, BRA: only the address of the port moves on. */
        {{0xad, 0x80, 0x21, 0xd0, 0xfb, 0xe6, 0x20, 0x80, 0xf7}, 0x20, 174},
        /* LDA $4212, AND #$40, BEQ, INC $20, LDA $4212, AND #$40, BNE, BRA: 3 * 262 lines. */
        {{0xad, 0x12, 0x42, 0x29, 0x40, 0xf0, 0xf9, 0xe6, 0x20, 0xad, 0x12, 0x42, 0x29, 0x40, 0xd0,
          0xf9, 0x80, 0xee},
         0x20,
         786 & 255},
        /* LDA $10, BEQ, STZ $10, INC $20, JMP: once an NMI. */
        {{0xa5, 0x10, 0xf0, 0xfc, 0x64, 0x10, 0xe6, 0x20, 0x4c, 0, 0x81}, 0x20, 3},
        /* LDA $4210, BPL, INC $20, BRA: the flag is there once a frame. */
        {{0xad, 0x10, 0x42, 0x10, 0xfb, 0xe6, 0x20, 0x80, 0xf7}, 0x20, 3},
        /* INY, BNE, INC $20, BRA: only Y changes. */
        {{0xc8, 0xd0, 0xfd, 0xe6, 0x20, 0x80, 0xf9}, 0x20, 103},
        /* LDX $20, INX, STX $20, LDX #0, BRA: only memory changes. */
        {{0xa6, 0x20, 0xe8, 0x86, 0x20, 0xa2, 0, 0x80, 0xf7}, 0x20, 33},
        /* LDA $2139, BNE, INC $20, BRA: only the address in video RAM moves on. */
        {{0xad, 0x39, 0x21, 0xd0, 0xfb, 0xe6, 0x20, 0x80, 0xf7}, 0x20, 173},
        /* LDA #1, STA $4016, STZ $4016, LDA $4016, BEQ, INC $20, BRA: only the pad moves on. */
        {{0xa9, 1, 0x8d, 0x16, 0x40, 0x9c, 0x16, 0x40, 0xad, 0x16, 0x40, 0xf0, 0xfb, 0xe6, 0x20,
          0x80, 0xef},
         0x20,
         214},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        /* LDA #$80, STA $4200, JMP to the end of a page, where another JMP goes on over it. */
        static const uint8_t begin[] = {0xa9, 0x80, 0x8d, 0, 0x42, 0x4c, 0xfe, 0x83};
        static const uint8_t over[] = {0x4c, 0, 0x81};
        static const uint8_t nmi[] = {0xe6, 0x10, 0x40}; /* INC $10, RTI */
        memset(cart, 0, sizeof cart);
        header(cart, false);
        put_word(cart + 0x7ffa, 0x8010);
        memcpy(cart, begin, sizeof begin);
        memcpy(cart + 16, nmi, sizeof nmi);
        memcpy(cart + 0x100, cases[i].code, sizeof cases[i].code);
        memcpy(cart + 0x3fe, over, sizeof over);
        CHECK_EQ(boot(32768), SNES_OK);
        for (int k = 0; k < 300; k++)
            s.ram[0x1000 + k] = k == 299 ? 0 : 1;
        s.waddr = 0x1000;
        memset(s.vram, 1, 600);
        for (int k = 0; k < 3; k++)
            CHECK_EQ(snes_frame(&s, 0, NULL, NULL), SNES_OK);
        CHECK_EQ(s.ram[cases[i].at], cases[i].count);
    }
}

static uint16_t first[SNES_HEIGHT];
/* The colour of the console, red in the lowest bits, from the one of a line. */
static uint16_t bgr(uint32_t c)
{
    unsigned r = (c >> 11) & 31, g = (c >> 22) & 31, b = c & 31;
    CHECK_EQ(c, b | r << 11 | (2 * g + (g >> 4)) << 21);
    return r | g << 5 | b << 10;
}
static void capture(void *user, unsigned y, uint32_t *pixels)
{
    first[y] = bgr(pixels[0]);
    if (user) {
        uint32_t *hash = user;
        for (int i = 0; i < SNES_WIDTH; i++)
            *hash = (*hash ^ bgr(pixels[i])) * 16777619u;
    }
}
static void set_colour(unsigned index, unsigned c)
{
    snes_write(&s, 0x2121, index);
    snes_write(&s, 0x2122, c);
    snes_write(&s, 0x2122, c >> 8);
}

static void graphics(void)
{
    cart[0] = 0xcb; /* WAI */
    CHECK_EQ(boot(32768), SNES_OK);
    /* Direct DMA from WRAM through the alternating VRAM data ports. */
    s.ram[0] = 0x34;
    s.ram[1] = 0x12;
    snes_write(&s, 0x2115, 0x80);
    snes_write(&s, 0x4300, 1);
    snes_write(&s, 0x4301, 0x18);
    snes_write(&s, 0x4304, 0x7e);
    snes_write(&s, 0x4305, 2);
    snes_write(&s, 0x420b, 1);
    CHECK_EQ(word(s.vram), 0x1234);
    CHECK_EQ(s.ppu.va, 1);
    CHECK_EQ(word(s.dma[0] + 5), 0);
    /* HDMA sets the brightness in HBlank, one entry per line. */
    static const uint8_t table[] = {0x82, 15, 0x80, 0};
    memcpy(s.ram + 2, table, sizeof table);
    snes_write(&s, 0x4300, 0);
    snes_write(&s, 0x4301, 0);
    snes_write(&s, 0x420c, 1);
    set_colour(0, 0x1234);
    CHECK_EQ(snes_frame(&s, 0, capture, NULL), SNES_OK);
    CHECK_EQ(first[0], 0);
    CHECK_EQ(first[1], 0x1234);
    CHECK_EQ(first[2], 0);
    /* An identity Mode 7 transform, tile zero, first visible row. */
    s.vram[0] = 0;
    s.vram[17] = 3;
    set_colour(3, 31);
    s.ppu.matrix[0] = s.ppu.matrix[3] = 256;
    snes_write(&s, 0x2100, 15);
    snes_write(&s, 0x2105, 7);
    snes_write(&s, 0x212c, 1);
    snes_render(&s, 0, capture, NULL);
    CHECK_EQ(first[0], 31);
    snes_write(&s, 0x2132, 0x5f);
    snes_write(&s, 0x2131, 1);
    snes_render(&s, 0, capture, NULL);
    CHECK_EQ(first[0], 1023);
}

static uint32_t seed;
static unsigned any(void)
{
    seed = seed * 1103515245 + 12345;
    return seed >> 16;
}
static void set(unsigned reg, unsigned v)
{
    snes_write(&s, 0x2100 + reg, v);
}
/* Lines of a machine full of chance: every mode with sprites, windows, mosaic and colour math.
 * The hashes come from the renderer that worked dot by dot. */
static void chance(void)
{
    static const uint32_t want[8] = {
        0x3540db92u, 0xd165b198u, 0xf2ef2ec9u, 0xc766addau,
        0x167e01f4u, 0xbdc7d394u, 0xf5922ddeu, 0x53302ba7u,
    };
    CHECK_EQ(boot(32768), SNES_OK);
    for (unsigned mode = 0; mode < 8; mode++) {
        uint32_t hash = 2166136261u;
        seed = mode + 1;
        for (unsigned i = 0; i < SNES_VRAM; i++) /* A quarter of the rows is empty. */
            s.vram[i] = (i * 2654435761u >> 9) & 0x60 ? any() & (i & 64 ? any() : 255) : 0;
        for (unsigned i = 0; i < 300; i++) {
            if (!(i & 7)) {
                set(0x21, 0);
                for (unsigned k = 0; k < 512; k++)
                    set(0x22, any());
                set(2, 0);
                set(3, 0);
                for (unsigned k = 0; k < 544; k++)
                    set(4, any());
            }
            for (unsigned r = 1; r <= 0x32; r++)
                if (r != 4 && r != 0x15 && (r < 0x18 || r > 0x19) && r != 0x22) {
                    set(r, r == 5 ? mode | (any() & 0xf8) : any() & (r == 6 && i & 3 ? 15 : 255));
                    if ((r >= 13 && r <= 20) || (r >= 0x1b && r <= 0x20))
                        set(r, any() & (r >= 0x1b && i & 1 ? 1 : 255));
                }
            set(0, i % 5 ? 15 : any() & 15);
            set(0x33, any() & 64);
            snes_render(&s, any() % SNES_HEIGHT, capture, &hash);
            hash = (hash ^ s.ppu.regs[62]) * 16777619u;
        }
        CHECK_EQ(hash, want[mode]);
    }
}

static void sky_post(void)
{
    rom_bytes = sizeof sky_rom;
    CHECK_EQ(snes_init(&s, mem, SNES_RAM, sizeof sky_rom, page, (void *)sky_rom), SNES_OK);
    /* Cumulative hashes over BGR555 values from the Sol OS Rust core. */
    uint32_t hash = 2166136261u;
    for (int i = 0; i < 60; i++) {
        unsigned pad = i == 8 ? SNES_START : i >= 10 && i < 28 ? SNES_RIGHT : 0;
        CHECK_EQ(snes_frame(&s, pad, capture, &hash), SNES_OK);
        if (i == 6)
            CHECK_EQ(hash, 0x62e1ed15u);
        if (i == 12)
            CHECK_EQ(hash, 0x1c8cf4f5u);
    }
    CHECK_EQ(hash, 0x9cf92cbbu);
    CHECK_EQ(s.ram[1], 72);
    CHECK_EQ(s.ram[3], 1);
    CHECK_EQ(s.ram[4], 3);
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
    press(OS_KEY_ENTER);
    stage_wait(200);
}
static void check_save(int counter)
{
    size_t size;
    const uint8_t *data = stage_file_bytes("/snes/First.srm", &size);
    CHECK(data && size == 8192 && data[0] == counter);
}

/* Before the first game is on the card, without one and with one. */
static void no_games(const char *language)
{
    stage_card_in(false);
    stage_language(language);
    stage_open(&app_snes);
    CHECK(pictured("no-card", language));
    stage_close();
    stage_card_in(true);
    stage_open(&app_snes);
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
        snprintf(path, sizeof path, "/snes/note-%d.txt", i);
        stage_file(path, "");
    }
    stage_open(&app_snes);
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
        snprintf(path, sizeof path, "/snes/note-%d.txt", i);
        CHECK(os_remove(path));
    }
}

static void library(void)
{
    stage_language("pl");
    stage_card_in(false);
    stage_open(&app_snes);
    CHECK(stage_picture("no-card"));
    start();
    CHECK(stage_picture("sky-title"));
    start();
    stage_hold(OS_KEY_RIGHT, 300);
    stage_wait(380);
    CHECK(stage_picture("sky-play"));
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    press(OS_KEY_ESC);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("pause"));
    press(OS_KEY_ESC);
    stage_wait(50);
    leave();
    stage_card_in(true);
    stage_file("/snes/.hidden.sfc", "");
    stage_file("/snes/other.txt", "");
    stage_file("/snes/later/hidden.smc", "");
    stage_wait(2200);
    CHECK(stage_picture("empty"));
    memset(cart, 0, sizeof cart);
    header(cart + 512, false);
    /* Count boots in cartridge SRAM. Use a copier header and mixed case. */
    static const uint8_t count[] = {0xaf, 0, 0, 0x70, 0x1a, 0x8f, 0, 0, 0x70, 0xcb};
    memcpy(cart + 512, count, sizeof count);
    stage_bytes("/snes/First.SMC", cart, 32768 + 512);
    stage_bytes("/snes/Second.sfc", sky_rom, sizeof sky_rom);
    press(OS_KEY_TAB);
    press(OS_KEY_DOWN);
    CHECK(stage_picture("list"));
    start();
    leave();
    check_save(1);
    start();
    stage_card_space(0);
    leave();
    CHECK(stage_picture("save-failed"));
    check_save(1);
    stage_card_space(1024);
    press(OS_KEY_ENTER);
    stage_wait(200);
    check_save(2);
    start();
    stage_close();
    check_save(3);
    stage_bytes("/games/set/First.SMC", cart, 32768 + 512);
    stage_opened("/games/set/First.SMC");
    stage_open(&app_snes);
    stage_wait(500);
    stage_close();
    size_t bytes;
    const uint8_t *saved = stage_file_bytes("/games/set/First.SMC.srm", &bytes);
    CHECK(saved && bytes == 8192 && saved[0] == 1);
    check_save(3);
    stage_opened("/games/set/Gone.sfc");
    stage_open(&app_snes);
    stage_wait(500);
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    /* The cartridge comes at once, and without the card the card stands in its place. */
    stage_open(&app_snes);
    stage_key(OS_KEY_ENTER, 0, OS_PRESS);
    CHECK(stage_picture("loading"));
    stage_close();
    stage_open(&app_snes);
    stage_card_in(false);
    start();
    CHECK(stage_picture("unread"));
    stage_card_in(true);
    stage_close();
    stage_language("ru");
    stage_file("/snes/First.srm", "old");
    stage_open(&app_snes);
    start();
    CHECK(stage_picture("bad-save"));
    press(OS_KEY_ENTER);
    CHECK(!strcmp(stage_file_text("/snes/First.srm"), "old"));
    press(OS_KEY_DOWN);
    start();
    CHECK(stage_picture("sky-title"));
    leave();
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    stage_language("en");
    stage_file("/snes/Second.sfc", "broken");
    stage_open(&app_snes);
    start();
    CHECK(stage_picture("bad-rom"));
    stage_close();
}

static void card_cache(void)
{
    /* A HiROM with a 512-byte copier header. Jump around more pages
     * than the cache can hold in a minimum-size application block. */
    memset(cart, 0, sizeof cart);
    uint8_t *rom = cart + 512;
    header(rom, true);
    for (unsigned i = 0; i < 32; ++i) {
        uint8_t *p = rom + 32768 + i * SNES_PAGE;
        p[0] = 0x4c;
        put_word(p + 1, 32768 + ((i + 1) & 31) * SNES_PAGE);
    }
    stage_bytes("/snes/Pages.smc", cart, 65536 + 512);
    stage_open(&app_snes);
    machine_t machine;
    CHECK(!snes_open(&machine, "Pages.smc"));
    CHECK(machine.snes.hirom);
    CHECK(snes_play(&machine, NULL, 0));
    CHECK_EQ(machine.snes.error, SNES_IO);
    CHECK_EQ(machine.misses, MAX_MISSES + 1);
    snes_close(&machine);
    CHECK(!snes_open(&machine, "Pages.smc"));
    stage_card_in(false);
    CHECK(snes_play(&machine, NULL, 0));
    CHECK_EQ(machine.snes.error, SNES_IO);
    CHECK_EQ(machine.misses, 1);
    snes_close(&machine);
    stage_card_in(true);

    /* Sixteen pages pass through the few there are, and each word has to come from the right
     * one while the code stays in place:
     * CLC; XCE; REP #30; LDX #0; loop: LDA C09000,X; STA 7E1000,X; TXA; CLC; ADC #0102;
     * TAX; CPX #1000; BCC loop; STP */
    static const uint8_t walk[] = {0x18, 0xfb, 0xc2, 0x30, 0xa2, 0, 0, 0xbf, 0, 0x90, 0xc0,
                                   0x9f, 0, 0x10, 0x7e, 0x8a, 0x18, 0x69, 2, 1, 0xaa, 0xe0, 0,
                                   0x10, 0x90, 0xed, 0xdb};
    memcpy(rom + 32768, walk, sizeof walk);
    for (unsigned i = 0; i < 4096; i += 2)
        put_word(rom + 0x9000 + i, i * 7 + 1);
    stage_bytes("/snes/Walk.smc", cart, 65536 + 512);
    CHECK(!snes_open(&machine, "Walk.smc"));
    snes_play(&machine, NULL, 0);
    CHECK(machine.misses > machine.slots);
    unsigned words = 0;
    for (unsigned i = 0; i < 4096; i += 0x102, words++)
        CHECK_EQ(machine.snes.ram[0x1000 + i] | machine.snes.ram[0x1001 + i] << 8,
                 (i * 7 + 1) & 65535);
    CHECK_EQ(words, 16);
    snes_close(&machine);
    stage_close();
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_TOO_LARGE, OS_FONT_17_BOLD, 140, 2},
        {TEXT_STOPPED, OS_FONT_17_BOLD, 140, 2},
        {TEXT_NO_RAM, OS_FONT_17_BOLD, 140, 2},
        {TEXT_CACHE, OS_FONT_17_BOLD, 140, 2},
    };
    cartridge_fits();
    WORDS_FIT(places);
    both_fit(TEXT_SKIP, OS_FONT_15_BOLD, TEXT_AUTO, OS_FONT_14, 204);
    both_fit(TEXT_SKIP, OS_FONT_15_BOLD, TEXT_OFF, OS_FONT_14, 204);
}

int main(void)
{
    mapping();
    processor();
    port_operands();
    interrupts();
    loops();
    graphics();
    chance();
    sky_post();
    for (int i = 0; i < LANGUAGES; i++)
        no_games(languages[i]);
    nothing();
    library();
    card_cache();
    words();
    TEST_END();
}
