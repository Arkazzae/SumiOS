#include "test.h"
#include "../../components/sms/src/internal.h"
#include "builtin.h"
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
}
int main(void)
{
    core();
    slots();
    demo();
    library();
    names();
    TEST_END();
}
