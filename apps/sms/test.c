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
/* Port $3E switches the slot that holds the image: bit 6 for a cartridge, bit 3 for a BIOS. */
static void slots(void)
{
    memset(cart, 0x5a, 8192);
    CHECK(sms_init(&s, cart, page, 65536, false, false));
    CHECK_EQ(sms_read(&s, 0), 0x5a);
    sms_out(&s, 0x3e, 0xe0);
    CHECK_EQ(sms_read(&s, 0), 255);
    sms_out(&s, 0x3e, 0xa8);
    CHECK_EQ(sms_read(&s, 0), 0x5a);
    sms_bios(&s);
    CHECK_EQ(s.mem, 0xe0);
    CHECK_EQ(sms_read(&s, 0), 0x5a);
    sms_out(&s, 0x3e, 0xa8);
    CHECK_EQ(sms_read(&s, 0), 255);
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
/* Both consoles run the built-in game, one of them unseen. The sound of the first was taken
 * before the core was made faster, the pictures are in demo(). */
static void unseen(void)
{
    static sms_t blind;
    static const uint8_t buttons[] = {0, SMS_START, SMS_RIGHT, SMS_1, SMS_LEFT | SMS_1, SMS_2};
    memcpy(cart, builtin_rom, sizeof builtin_rom);
    CHECK(sms_init(&s, cart, page, sizeof builtin_rom, false, false));
    CHECK(sms_init(&blind, cart, page, sizeof builtin_rom, false, false));
    unsigned sound = 2166136261u;
    for (unsigned f = 0; f < 900; f++) {
        static int16_t other[256];
        unsigned pad = buttons[f / 20 % 6];
        sms_frame(&s, pad, picture, pcm);
        sms_frame(&blind, pad, NULL, other);
        for (unsigned i = 0; i < s.samples; i++)
            sound = (sound ^ (uint16_t)pcm[i]) * 16777619u;
        CHECK_EQ(blind.samples, s.samples);
        bool same = !memcmp(pcm, other, s.samples * 2) && !memcmp(s.ram, blind.ram, sizeof s.ram) &&
                    !memcmp(&s.cpu, &blind.cpu, sizeof s.cpu) && s.status == blind.status;
        CHECK(same);
        if (!same)
            break;
    }
    CHECK_EQ(sound, 0xaf5eb5a4u);
}
/* A frame of code at the start of the cartridge. */
static void run(const uint8_t *code, size_t size, bool interrupts)
{
    memset(cart, 0, sizeof cart);
    memcpy(cart, code, size);
    /* LD A,($c001); INC A; LD ($c001),A; IN A,($bf); EI; RET */
    static const uint8_t handler[] = {0x3a, 1, 0xc0, 0x3c, 0x32, 1, 0xc0, 0xdb, 0xbf, 0xfb, 0xc9};
    memcpy(cart + 0x38, handler, sizeof handler);
    CHECK(sms_init(&s, cart, page, 65536, false, false));
    if (!interrupts)
        s.vr[1] = 0;
    sms_frame(&s, 0, NULL, pcm);
}
/* A loop that waits is passed over, one that does something is not. */
static void waits(void)
{
    /* EI; LD A,($c001); CP 1; JR NZ; LD ($c002),A; JP to itself */
    static const uint8_t irq[] = {0xfb, 0x3a, 1, 0xc0, 0xfe, 1, 0x20, 0xf9,
                                  0x32, 2, 0xc0, 0xc3, 11, 0};
    run(irq, sizeof irq, true);
    CHECK_EQ(s.ram[1], 1);
    CHECK_EQ(s.ram[2], 1);
    CHECK_EQ(s.idle, 10);
    CHECK_EQ(s.cpu.pc, 11);
    CHECK_EQ(s.cpu.r, 68);
    /* INC (HL); LD A,(DE); OR A; JR Z */
    static const uint8_t counted[] = {0x21, 0, 0xc0, 0x11, 1, 0xc0, 0x34, 0x1a, 0xb7, 0x28, 0xfb};
    run(counted, sizeof counted, false);
    CHECK_EQ(s.idle, 0);
    CHECK_EQ(s.ram[0], 221);
    CHECK_EQ(s.cpu.r, 116);
    /* ADD A,1; NOP; JR: only the registers change. */
    static const uint8_t adding[] = {0xc6, 1, 0, 0x18, 0xfb};
    run(adding, sizeof adding, false);
    CHECK_EQ(s.idle, 0);
    CHECK_EQ(s.cpu.pair[3] & 255, 38);
    /* IN A,($7e); CP 100; JR NZ, then the line is kept. */
    static const uint8_t line[] = {0xdb, 0x7e, 0xfe, 100, 0x20, 0xfa,
                                   0xdb, 0x7e, 0x32, 3, 0xc0, 0x76};
    run(line, sizeof line, false);
    CHECK_EQ(s.ram[3], 100);
    CHECK(s.cpu.halt);
}
/* A bank is switched under the running code, and an instruction lies in two pages. */
static void places(void)
{
    static const uint8_t code[] = {0x31, 0, 0xdf, 0x3e, 3, 0xc3, 0xfb, 0x7f};
    memset(cart, 0, sizeof cart);
    memcpy(cart, code, sizeof code);
    /* LD ($fffe),A at $7ffb in bank 1 goes on at $7ffe in bank 3: LD A,n over the page end. */
    memcpy(cart + 0x7ffb, (uint8_t[]){0x32, 0xfe, 0xff, 0x76}, 4);
    memcpy(cart + 0xfffe, (uint8_t[]){0x01, 0x34}, 2);
    /* Bank 2 follows: the high byte of BC, then PUSH BC; HALT. */
    memcpy(cart + 0x8000, (uint8_t[]){0x12, 0xc5, 0x76}, 3);
    CHECK(sms_init(&s, cart, page, 65536, false, false));
    s.vr[1] = 0;
    sms_frame(&s, 0, NULL, pcm);
    CHECK(s.cpu.halt);
    CHECK_EQ(s.cpu.pc, 0x8003);
    CHECK_EQ(s.ram[0x1efe], 0x34);
    CHECK_EQ(s.ram[0x1eff], 0x12);

    /* The same in the middle of a page: LD A,3; LD ($fffe),A in bank 1, then bank 3 goes on. */
    memset(cart, 0, sizeof cart);
    memcpy(cart, (uint8_t[]){0xc3, 0, 0x41}, 3);
    memcpy(cart + 0x4100, (uint8_t[]){0x3e, 3, 0x32, 0xfe, 0xff, 0x3e, 5}, 7);
    memcpy(cart + 0xc105, (uint8_t[]){0x3e, 9, 0x32, 0, 0xc0, 0x76}, 6);
    CHECK(sms_init(&s, cart, page, 65536, false, false));
    s.vr[1] = 0;
    sms_frame(&s, 0, NULL, pcm);
    CHECK_EQ(s.ram[0], 9);
}
/* Two sprites on one place set the collision flag, seen or not. */
static void collision(void)
{
    for (unsigned apart = 0; apart < 2; apart++)
        for (unsigned drawn = 0; drawn < 2; drawn++) {
            memset(cart, 0, sizeof cart);
            CHECK(sms_init(&s, cart, page, 65536, false, false));
            s.vr[0] = 4;
            s.vr[1] = 64;
            s.vr[5] = 0x7f;
            s.vr[6] = 0;
            memset(s.vram, 255, 32);
            memcpy(s.vram + 0x3f00, (uint8_t[]){50, 50, 208}, 3);
            memcpy(s.vram + 0x3f80, (uint8_t[]){20, 0, (uint8_t)(27 + apart), 0}, 4);
            sms_frame(&s, 0, drawn ? picture : NULL, pcm);
            CHECK_EQ(s.status & 32, apart ? 0 : 32);
        }
}
/* A host with the smallest cache: a page that the program still uses is never given up. */
static unsigned held[SMS_PAGES], asked, loads;
static uint8_t pool[SMS_PAGES][8192];
static const uint8_t *cached(void *user, unsigned n)
{
    static unsigned tags[SMS_PAGES];
    unsigned slot = 0;
    if (!asked)
        memset(tags, 0, sizeof tags);
    for (unsigned i = 0; i < SMS_PAGES; i++) {
        if (tags[i] == n + 1) {
            held[i] = ++asked;
            return pool[i];
        }
        if (held[i] < held[slot])
            slot = i;
    }
    memcpy(pool[slot], (const uint8_t *)user + n * 8192, 8192);
    tags[slot] = n + 1;
    held[slot] = ++asked;
    loads++;
    return pool[slot];
}
static void pages(void)
{
    static uint8_t big[32 * 8192];
    for (unsigned i = 0; i < 32; i++)
        memset(big + i * 8192, (int)i, 8192);
    asked = 0;
    CHECK(sms_init(&s, big, cached, sizeof big, false, false));
    for (unsigned i = 0; i < 200; i++) {
        unsigned bank = 2 + i * 5 % 14;
        sms_write(&s, 0xffff, (uint8_t)bank);
        CHECK_EQ(sms_read(&s, 0x8000), bank * 2);
        CHECK_EQ(sms_read(&s, 0xa000), bank * 2 + 1);
        CHECK_EQ(sms_read(&s, 0x2000), 1);
        CHECK_EQ(sms_read(&s, 0x4000), 2);
        CHECK_EQ(sms_read(&s, 0), 0);
    }
    /* The pages that stay are read from the card once or twice, not each time. */
    CHECK(loads < 200 * 2 + 40);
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
/* What the program in the file writes to its first byte of cartridge RAM. */
static int saved(const char *name, const uint8_t *code, size_t bytes)
{
    char path[OS_PATH_MAX + 1];
    memset(cart, 0, sizeof cart);
    memcpy(cart, code, bytes);
    snprintf(path, sizeof path, "/sms/%s", name);
    stage_bytes(path, cart, 8192);
    stage_open(&app_sms);
    stage_wait(100);
    press(OS_KEY_DOWN);
    start();
    leave();
    stage_close();
    CHECK(os_remove(path));
    strcat(path, ".sav");
    size_t n;
    const uint8_t *save = stage_file_bytes(path, &n);
    int value = save ? save[0] : -1;
    if (save)
        CHECK(os_remove(path));
    return value;
}
static void names(void)
{
    CHECK(os_remove("/sms/Check.SmS") && os_remove("/sms/Tide.GG"));
    /* Select the BIOS slot, then store 7 and halt. A cartridge loses its own code. */
    static const uint8_t bios[] = {0x3e, 0xe0, 0xd3, 0x3e, 0x3e, 8,    0x32,
                                   0xfc, 0xff, 0x3e, 7,    0x32, 0, 0x80, 0x76};
    CHECK_EQ(saved("[BIOS] Check.sms", bios, sizeof bios), 7);
    CHECK(saved("Check.sms", bios, sizeof bios) != 7);
    /* The other way round for an ordinary cartridge. */
    static const uint8_t game[] = {0x3e, 0xa8, 0xd3, 0x3e, 0x3e, 8,    0x32,
                                   0xfc, 0xff, 0x3e, 7,    0x32, 0, 0x80, 0x76};
    CHECK_EQ(saved("Check (Bios).sms", game, sizeof game), 7);
    /* Store the vertical counter after 218: 219 on PAL, back to 213 on NTSC. */
    static const uint8_t counter[] = {0x3e, 8,    0x32, 0xfc, 0xff, 0xdb, 0x7e, 0xfe,
                                      218,  0x20, 0xfa, 0xdb, 0x7e, 0xfe, 218,  0x28,
                                      0xfa, 0x32, 0,    0x80, 0x76};
    static const struct {
        const char *name;
        int next;
    } regions[] = {
        {"Check (Europe).sms", 219},
        {"Check (Europe, Brazil) (En).sms", 219},
        {"Check (E).sms", 219},
        {"Check (USA, Europe).sms", 213},
        {"Check (World).sms", 213},
        {"Check (En,Fr).sms", 213},
        {"Check.sms", 213},
    };
    for (unsigned i = 0; i < sizeof regions / sizeof *regions; i++)
        CHECK_EQ(saved(regions[i].name, counter, sizeof counter), regions[i].next);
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

    stage_bytes("/games/[BIOS]/Check.SmS", cart, 8192 + 512);
    stage_opened("/games/[BIOS]/Check.SmS");
    stage_open(&app_sms);
    stage_wait(500);
    stage_close();
    save = stage_file_bytes("/games/[BIOS]/Check.SmS.sav", &n);
    CHECK(save && n == 32768 && save[0] == 1);
    stage_opened("/sms/Tide.GG");
    stage_open(&app_sms);
    stage_wait(350);
    CHECK(((sms_t *)os_memory(NULL))->gg);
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
    slots();
    unseen();
    waits();
    places();
    collision();
    pages();
    demo();
    library();
    names();
    for (int i = 0; i < LANGUAGES; i++)
        no_games(languages[i]);
    console_fits();
    TEST_END();
}
