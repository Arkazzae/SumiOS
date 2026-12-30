/* A tiny program made here. No boot image, external ROM or game assets. */
#include <string.h>
#include "machine.h"
#include "stage/stage.h"
#include "cartridge.h"
#include "test.h"

extern const os_app_t app_gameboy;

static uint8_t rom[4 * GB_BANK];

/* Two ridges, sun, stars and water. Pack the unique 8 x 8 tiles in the
 * cartridge and let the program copy them and the map to video RAM. */
static int shade(int x, int y)
{
    if (y >= 91) {
        int wave = (x + (y % 11) * 31 + y / 11) % 39;
        return wave < 9 && y % 3 == 0 ? 1 : 2;
    }
    int rear = 47 + abs(x % 80 - 40) / 2;
    int front = 63 + abs((x + 29) % 106 - 53) / 2;
    if (y >= front)
        return 3;
    if (y >= rear)
        return y < rear + 3 && rear < 53 ? 0 : 2;
    if ((x - 110) * (x - 110) + (y - 31) * (y - 31) <= 16 * 16)
        return 0;
    return (x + 11 * y) % 43 == 7 && (y + 3) % 13 == 0 ? 0 : 1;
}

static void picture(void)
{
    unsigned count = 0;
    for (int y = 0; y < 18; y++) {
        for (int x = 0; x < 20; x++) {
            uint8_t tile[16] = {0};
            for (int i = 0; i < 8; i++) {
                for (int j = 0; j < 8; j++) {
                    int c = shade(x * 8 + j, y * 8 + i);
                    tile[i * 2] |= (c & 1) << (7 - j);
                    tile[i * 2 + 1] |= (c >> 1) << (7 - j);
                }
            }
            unsigned k = 0;
            while (k < count && memcmp(rom + 0x200 + k * 16, tile, sizeof tile))
                k++;
            if (k == count) {
                memcpy(rom + 0x200 + k * 16, tile, sizeof tile);
                count++;
            }
            rom[0x1a00 + y * 32 + x] = (uint8_t)k;
        }
    }
    CHECK(count <= 256);
}

static void cartridge(unsigned type, unsigned ram)
{
    memset(rom, 0, sizeof rom);
    rom[0x147] = (uint8_t)type;
    rom[0x149] = (uint8_t)ram;
    rom[3 * GB_BANK] = 0x6a;
    memcpy(rom + 0x100, (uint8_t[]){0xc3, 0x50, 0x01}, 3);
    static const uint8_t program[] = {
        0xf3, 0xaf, 0xe0, 0x40,               /* di, LCD off */
        0x21, 0x00, 0x02, 0x11, 0x00, 0x80,   /* hl=0200, de=8000 */
        0x01, 0x00, 0x1c,                     /* bc=1c00 */
        0x2a, 0x12, 0x13, 0x0b, 0x78, 0xb1, 0x20, 0xf8, /* copy */
        0x3e, 0xe4, 0xe0, 0x47, 0x3e, 0x91, 0xe0, 0x40, /* palette, LCD on */
        0x3e, 0x0a, 0xea, 0x00, 0x00,         /* enable RAM */
        0x21, 0x00, 0xa0, 0x34,               /* inc (a000), launch count */
        0x3e, 0x03, 0xea, 0x00, 0x20,         /* select ROM bank 3 */
        0xfa, 0x00, 0x40, 0xea, 0x01, 0xa0,   /* copy bank signature */
        0x3e, 0x10, 0xe0, 0x00, 0xf0, 0x00, 0xea, 0x02, 0xa0, /* buttons */
        0x3e, 0x20, 0xe0, 0x00, 0xf0, 0x00, 0xea, 0x03, 0xa0, /* arrows */
        0x18, 0xec,                            /* repeat both reads */
    };
    memcpy(rom + 0x150, program, sizeof program);
    picture();
}

/* Use the same landscape on Color. Load eight palettes through BGPD and DMA a
 * second map, this time of palette numbers, into the other video bank. */
static void sunset(void)
{
    cartridge(0x1b, 3);
    rom[0x143] = 0xc0;
    memcpy(rom + 0x100, (uint8_t[]){0xc3, 0x00, 0x20}, 3);
    static const uint8_t setup[] = {
        0xf3, 0xaf, 0xe0, 0x40,               /* di, LCD off */
        0x3e, 0x80, 0xe0, 0x68,               /* BGPI auto-increment */
        0x21, 0x00, 0x21, 0x06, 0x40,         /* hl=2100, b=64 */
        0x2a, 0xe0, 0x69, 0x05, 0x20, 0xfa,   /* copy palettes */
        0x3e, 0x01, 0xe0, 0x4f,               /* VBK=1 */
        0x3e, 0x22, 0xe0, 0x51, 0xaf, 0xe0, 0x52, /* source 2200 */
        0x3e, 0x18, 0xe0, 0x53, 0xaf, 0xe0, 0x54, /* destination 9800 */
        0x3e, 0x23, 0xe0, 0x55,               /* 36 blocks */
        0xaf, 0xe0, 0x4f, 0xc3, 0x54, 0x01,   /* VBK=0, copy tiles as usual */
    };
    memcpy(rom + 0x2000, setup, sizeof setup);
    static const unsigned palettes[][4] = {
        {0xfff8cf, 0x473d91, 0xa26599, 0x241d49},
        {0xfff8cf, 0x7650a1, 0xa26599, 0x241d49},
        {0xfff8cf, 0xb862a0, 0xa26599, 0x241d49},
        {0xfff8cf, 0xe77f91, 0x85518d, 0x241d49},
        {0xfff8cf, 0xffb378, 0x85518d, 0x241d49},
        {0xfff8cf, 0xffcc98, 0x398aa6, 0x241d49},
        {0xfff8cf, 0x87ddd5, 0x276083, 0x241d49},
        {0xfff8cf, 0x539da7, 0x183359, 0x241d49},
    };
    static const uint8_t rows[18] = {0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 7, 7};
    for (int i = 0; i < 32; i++) {
        unsigned rgb = palettes[i / 4][i % 4];
        unsigned c = (rgb >> 19) | ((rgb >> 11 & 31) << 5) | ((rgb >> 3 & 31) << 10);
        rom[0x2100 + 2 * i] = (uint8_t)c;
        rom[0x2101 + 2 * i] = (uint8_t)(c >> 8);
    }
    for (int y = 0; y < 18; y++)
        memset(rom + 0x2200 + y * 32, rows[y], 32);
}

static void press(unsigned code)
{
    stage_press(code, 0);
}

static void start(void)
{
    press(OS_KEY_ENTER);
    stage_wait(600);
}

static void leave(void)
{
    press(OS_KEY_ESC);
    press(OS_KEY_UP);
    press(OS_KEY_ENTER);
    stage_wait(500);
}

/* Before the first game is on the card, without one and with one. */
static void no_games(const char *language)
{
    stage_card_in(false);
    stage_language(language);
    stage_open(&app_gameboy);
    CHECK(pictured("no-card", language));
    stage_close();
    stage_card_in(true);
    stage_open(&app_gameboy);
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
        snprintf(path, sizeof path, "/gb/note-%d.txt", i);
        stage_file(path, "");
    }
    stage_open(&app_gameboy);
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
        snprintf(path, sizeof path, "/gb/note-%d.txt", i);
        CHECK(os_remove(path));
    }
}

static void library(void)
{
    stage_language("pl");
    stage_card_in(false);
    stage_open(&app_gameboy);
    CHECK(stage_picture("no-card"));
    start();
    const console_t *console = os_memory(NULL);
    CHECK_EQ(console->gb.error, GB_OK);
    CHECK_EQ(gb_peek(&console->gb, 0x147), 0);
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK(stage_replayed() >= 5000);
    CHECK(stage_picture("flux-title"));
    press(OS_KEY_ENTER);
    stage_wait(200);
    CHECK(stage_picture("flux-run"));
    press('x');
    stage_wait(400);
    CHECK(stage_picture("flux-flip"));
    CHECK_EQ(console->gb.oam[0], 48); /* Now on the ceiling. */
    stage_wait(1500);
    CHECK(stage_picture("flux-over"));
    CHECK_EQ(console->gb.vram[0x1800 + 9 * 32 + 12], '3'); /* Diamond and first gate. */
    press(OS_KEY_ENTER);
    stage_wait(240);
    CHECK_EQ(console->gb.oam[0], 120); /* Restart on the floor. */
    CHECK_EQ(console->gb.error, GB_OK);
    press(OS_KEY_ESC);
    CHECK(stage_picture("pause-flux"));
    press(OS_KEY_UP);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("no-card"));
    stage_card_in(true);
    stage_file("/gb/hidden/readme.gb", "");
    stage_file("/gb/.index.gb", "");
    stage_file("/gb/notes.txt", "ignore me");
    stage_wait(2200);
    CHECK(stage_picture("empty"));
    cartridge(0x10, 2);
    stage_bytes("/gb/Zatoka.gb", rom, 2 * GB_BANK);
    stage_bytes("/gb/Aurora.GB", rom, sizeof rom);
    stage_bytes("/gb/Orbita.gb", rom, sizeof rom);
    stage_bytes("/gb/Miasto nocą.gb", rom, sizeof rom);
    press(OS_KEY_TAB);
    CHECK(stage_picture("built-in"));
    press(OS_KEY_DOWN);
    CHECK(stage_picture("list"));
    press(OS_KEY_RIGHT);
    CHECK(stage_picture("last"));
    press(OS_KEY_LEFT);
    CHECK(stage_picture("list"));
}

static void play(void)
{
    start();
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK(stage_replayed() >= 5000 && stage_replayed() < 7500);
    CHECK(stage_picture("play"));
    const console_t *console = os_memory(NULL);
    CHECK_EQ(gb_peek(&console->gb, 0xa000), 1);
    CHECK_EQ(gb_peek(&console->gb, 0xa001), 0x6a);
    unsigned keys[] = {'X', 'z', OS_KEY_TAB, OS_KEY_ENTER, OS_KEY_RIGHT, OS_KEY_LEFT,
                       OS_KEY_UP, OS_KEY_DOWN};
    for (int i = 0; i < 8; i++) {
        int addr = i < 4 ? 0xa002 : 0xa003;
        stage_key(keys[i], 0, OS_PRESS);
        stage_wait(25);
        CHECK_EQ(gb_peek(&console->gb, (uint16_t)addr) & 15, 15 ^ (1 << (i % 4)));
        stage_key(keys[i], 0, OS_RELEASE);
        stage_wait(25);
        CHECK_EQ(gb_peek(&console->gb, (uint16_t)addr) & 15, 15);
    }
    press(OS_KEY_ESC);
    CHECK(stage_picture("pause"));
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    unsigned draws = stage_drawn();
    stage_wait(2000);
    CHECK_EQ(stage_drawn(), draws);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    press(OS_KEY_ESC);
    stage_wait(50);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(stage_picture("play"));
    press(OS_KEY_ESC);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    press(OS_KEY_ESC);
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    leave();
    CHECK(stage_picture("list"));
    size_t size;
    const uint8_t *save = stage_file_bytes("/gb/Aurora.sav", &size);
    CHECK(save && size == 8192 + GB_CLOCK_SAVE && save[0] == 1 && save[1] == 0x6a);
    CHECK(save && size > 8192 && save[8192] >= 2); /* MBC3 clock counted the pause. */
    start();
    CHECK_EQ(gb_peek(&console->gb, 0xa000), 2);
    stage_card_space(0);
    leave();
    CHECK(stage_picture("save-failed"));
    save = stage_file_bytes("/gb/Aurora.sav", &size);
    CHECK(save && size == 8192 + GB_CLOCK_SAVE && save[0] == 1);
    stage_card_space(1024);
    press(OS_KEY_ENTER);
    stage_wait(200);
    CHECK(stage_picture("list"));
    save = stage_file_bytes("/gb/Aurora.sav", &size);
    CHECK(save && size == 8192 + GB_CLOCK_SAVE && save[0] == 2);
    start();
    press(OS_KEY_ESC);
    press(OS_KEY_UP);
    stage_key(OS_KEY_ENTER, 0, OS_PRESS);
    stage_close(); /* System close before the first chunk. */
    save = stage_file_bytes("/gb/Aurora.sav", &size);
    CHECK(save && size == 8192 + GB_CLOCK_SAVE && save[0] == 3);
}

/* The card holds a save of another size. The app leaves it as it is. */
static void old_save(const char *language)
{
    stage_language(language);
    stage_file("/gb/Aurora.sav", "old");
    stage_open(&app_gameboy);
    start();
    CHECK(pictured("save", language));
    press(OS_KEY_ENTER);
    CHECK(!strcmp(stage_file_text("/gb/Aurora.sav"), "old"));
    stage_close();
    CHECK(os_remove("/gb/Aurora.sav"));
}

static void too_large(const char *language)
{
    stage_language(language);
    stage_open(&app_gameboy);
    start();
    CHECK(pictured("memory", language));
    press(OS_KEY_ESC);
    CHECK(stage_is_open());
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
}

static void failures(void)
{
    for (int i = 0; i < LANGUAGES; i++)
        old_save(languages[i]);
    /* A 128 KiB save and the Color banks need more than the stage's 200 KiB. */
    cartridge(0x1b, 4);
    rom[0x143] = 0xc0;
    stage_bytes("/gb/Aurora.GB", rom, sizeof rom);
    for (int i = 0; i < LANGUAGES; i++)
        too_large(languages[i]);
}

static void large_save(void)
{
    stage_language("en");
    cartridge(0x1b, 4);
    stage_bytes("/gb/Aurora.GB", rom, sizeof rom);
    stage_open(&app_gameboy);
    start();
    stage_close();
    size_t size;
    const uint8_t *save = stage_file_bytes("/gb/Aurora.sav", &size);
    CHECK(save && size == 131072 && save[0] == 1 && save[1] == 0x6a);
    stage_open(&app_gameboy);
    start();
    press(OS_KEY_ESC);
    press(OS_KEY_UP);
    press(OS_KEY_ENTER);
    stage_wait(50);
    stage_card_in(false);
    stage_wait(50);
    stage_card_in(true);
    save = stage_file_bytes("/gb/Aurora.sav", &size);
    CHECK(save && size == 131072 && save[0] == 1);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    stage_close();
    save = stage_file_bytes("/gb/Aurora.sav", &size);
    CHECK(save && size == 131072 && save[0] == 1);
}

static void interrupted_transfers(void)
{
    /* A large save spans 16 draws. Cancelling a load must not save the prefix. */
    stage_open(&app_gameboy);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("loading"));
    stage_wait(40);
    CHECK(stage_picture("loading"));
    press(OS_KEY_ESC);
    stage_close();
    size_t size;
    const uint8_t *save = stage_file_bytes("/gb/Aurora.sav", &size);
    CHECK(save && size == 131072 && save[0] == 1);

    stage_open(&app_gameboy);
    press(OS_KEY_ENTER);
    stage_wait(40);
    stage_card_in(false);
    stage_wait(50);
    stage_card_in(true);
    stage_close();
    save = stage_file_bytes("/gb/Aurora.sav", &size);
    CHECK(save && size == 131072 && save[0] == 1);

    stage_open(&app_gameboy);
    stage_card_in(false);
    press(OS_KEY_ENTER);
    stage_wait(40);
    CHECK(stage_picture("unread"));
    stage_card_in(true);
    stage_close();

    /* A system close during a write must finish the whole save. */
    stage_open(&app_gameboy);
    start();
    press(OS_KEY_ESC);
    press(OS_KEY_UP);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("loading")); /* The same cartridge while it saves. */
    stage_wait(40);
    stage_close();
    save = stage_file_bytes("/gb/Aurora.sav", &size);
    CHECK(save && size == 131072 && save[0] == 2);
}

static void silent(void)
{
    /* No battery, no speaker. Skip an entire chunk of unrelated files. */
    cartridge(0x01, 0);
    stage_bytes("/gb/Aurora.GB", rom, sizeof rom);
    CHECK(os_remove("/gb/Aurora.sav"));
    for (int i = 0; i < 32; i++) {
        char path[40];
        snprintf(path, sizeof path, "/gb/skip-%d.txt", i);
        stage_file(path, "");
    }
    stage_id("no-speaker");
    stage_open(&app_gameboy);
    stage_wait(100);
    CHECK(stage_picture("list-en"));
    start();
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(stage_picture("play"));
    leave();
    CHECK(stage_picture("list-en"));
    stage_close();
    stage_id(NULL);
    os_entry_t e;
    CHECK(!os_look("/gb/Aurora.sav", &e));
}

static void bad_rom(void)
{
    stage_file("/gb/Aurora.GB", "too short");
    stage_open(&app_gameboy);
    stage_wait(100);
    start();
    CHECK(stage_picture("bad-rom"));
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    stage_close();

    /* With 128 KiB of RAM, three ROM pages fit. Cycle through four banks
     * forever. This must return to the menu instead of hanging the system. */
    cartridge(0x1a, 4);
    static const uint8_t loop[] = {
        0x3e, 0x02, 0xea, 0x00, 0x20, 0x3e, 0x03, 0xea, 0x00, 0x20,
        0x3e, 0x01, 0xea, 0x00, 0x20, 0x18, 0xef,
    };
    memcpy(rom + 0x150, loop, sizeof loop);
    stage_bytes("/gb/Aurora.GB", rom, sizeof rom);
    stage_open(&app_gameboy);
    stage_wait(100);
    start();
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    press(OS_KEY_ESC);
    stage_wait(100);
    CHECK(stage_picture("list-en"));
    stage_close();
}

static void same_name(void)
{
    /* A file named after the built-in game is a separate entry with its own
     * save. It keeps its selection across refreshes and reopening. */
    stage_forget();
    cartridge(0x10, 2);
    stage_bytes("/gb/Flux Flip.gb", rom, sizeof rom);
    stage_open(&app_gameboy);
    start(); /* Enter while the card scan is in progress. */
    const console_t *console = os_memory(NULL);
    CHECK_EQ(gb_peek(&console->gb, 0x147), 0);
    leave();
    os_entry_t e;
    CHECK(!os_look("/gb/Flux Flip.sav", &e));
    press(OS_KEY_DOWN);
    press(OS_KEY_DOWN);
    start();
    CHECK(stage_picture("play"));
    CHECK_EQ(gb_peek(&console->gb, 0xa000), 1);
    leave();
    CHECK(os_look("/gb/Flux Flip.sav", &e) && e.size == 8192 + GB_CLOCK_SAVE);
    stage_close();
    stage_open(&app_gameboy);
    stage_wait(100);
    press(OS_KEY_TAB);
    stage_wait(100);
    start();
    CHECK(stage_picture("play"));
    console = os_memory(NULL);
    CHECK_EQ(gb_peek(&console->gb, 0xa000), 2);
    stage_close();
}

static void color(void)
{
    stage_forget();
    sunset();
    stage_bytes("/gb/Amber.GbC", rom, sizeof rom);
    stage_file("/gb/AAA.gbc.zip", "ignore");
    stage_file("/gb/.test.gbc", "ignore");
    stage_open(&app_gameboy);
    stage_wait(100);
    press(OS_KEY_DOWN);
    CHECK(stage_picture("color-list"));
    start();
    const console_t *console = os_memory(NULL);
    CHECK_EQ(console->gb.error, GB_OK);
    CHECK(console->gb.link.host.color);
    CHECK_EQ(gb_peek(&console->gb, 0xa000), 1);
    CHECK(stage_picture("color"));
    leave();
    size_t size;
    const uint8_t *save = stage_file_bytes("/gb/Amber.sav", &size);
    CHECK(save && size == 32768 && save[0] == 1 && save[1] == 0x6a);
    start();
    CHECK_EQ(gb_peek(&console->gb, 0xa000), 2);
    CHECK(stage_picture("color"));
    leave();
    stage_close();

    /* Even with a .gb suffix a dual-mode cartridge selects Color. */
    rom[0x143] = 0x80;
    stage_bytes("/gb/Aurora.GB", rom, sizeof rom);
    stage_open(&app_gameboy);
    stage_wait(100);
    press(OS_KEY_DOWN);
    start();
    console = os_memory(NULL);
    CHECK(console->gb.link.host.color);
    CHECK_EQ(gb_peek(&console->gb, 0xa000), 1);
    CHECK(stage_picture("color"));
    stage_close();

    /* A same-name Color file cannot overwrite a pre-existing .gb save. */
    stage_bytes("/gb/Aurora.gbc", rom, sizeof rom);
    stage_open(&app_gameboy);
    stage_wait(100);
    press(OS_KEY_DOWN);
    start();
    console = os_memory(NULL);
    CHECK_EQ(gb_peek(&console->gb, 0xa000), 1);
    stage_close();
    CHECK(os_remove("/gb/Aurora.GB"));
    stage_open(&app_gameboy);
    stage_wait(100);
    start();
    console = os_memory(NULL);
    CHECK_EQ(gb_peek(&console->gb, 0xa000), 2);
    stage_close();
    save = stage_file_bytes("/gb/Aurora.sav", &size);
    CHECK(save && size == 32768 && save[0] == 1);
    save = stage_file_bytes("/gb/Aurora.gbc.sav", &size);
    CHECK(save && size == 32768 && save[0] == 2);

    /* Files does not scan /gb first. The .gb game still owns its old save. */
    stage_bytes("/gb/Twin.gb", rom, sizeof rom);
    stage_bytes("/gb/Twin.gbc", rom, sizeof rom);
    stage_file("/gb/Twin.sav", "keep");
    stage_opened("/gb/Twin.gbc");
    stage_open(&app_gameboy);
    stage_wait(600);
    stage_close();
    CHECK(!strcmp(stage_file_text("/gb/Twin.sav"), "keep"));
    save = stage_file_bytes("/gb/Twin.gbc.sav", &size);
    CHECK(save && size == 32768 && save[0] == 1);

    stage_bytes("/games/set/Amber.GbC", rom, sizeof rom);
    stage_opened("/games/set/Amber.GbC");
    stage_open(&app_gameboy);
    stage_wait(600);
    stage_close();
    save = stage_file_bytes("/games/set/Amber.GbC.sav", &size);
    CHECK(save && size == 32768 && save[0] == 1);
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_NO_ROOM, OS_FONT_17_BOLD, 140, 2},
        {TEXT_LOADING, OS_FONT_17_BOLD, 140, 2},
        {TEXT_SAVING, OS_FONT_17_BOLD, 140, 2},
    };
    cartridge_fits();
    WORDS_FIT(places);
    both_fit(TEXT_SOUND, OS_FONT_15_BOLD, TEXT_UNAVAILABLE, OS_FONT_14, 204);
}

int main(void)
{
    for (int i = 0; i < LANGUAGES; i++)
        no_games(languages[i]);
    nothing();
    library();
    play();
    failures();
    large_save();
    interrupted_transfers();
    silent();
    bad_rom();
    same_name();
    color();
    words();
    TEST_END();
}
