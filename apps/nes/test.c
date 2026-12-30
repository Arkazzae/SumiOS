/* Each cartridge below is made in memory for its test. */
#include "machine.h"
#include "orbit.h"
#include "stage/stage.h"
#include "cartridge.h"
#include "test.h"
#include <string.h>

extern const os_app_t app_nes;

static uint8_t rom[IMAGE_MAX];
static nes_t console;
static uint8_t seen[NES_HEIGHT][NES_WIDTH];

static size_t image(unsigned mapper, unsigned prg, unsigned chr)
{
    memset(rom, 0, sizeof rom);
    memcpy(rom, "NES\032", 4);
    rom[4] = (uint8_t)prg;
    rom[5] = (uint8_t)chr;
    rom[6] = (uint8_t)(mapper << 4);
    rom[7] = mapper & 0xf0;
    for (unsigned i = 0; i < prg; i++)
        rom[16 + i * 16384 + 0x3ffd] = 0x80;
    return 16 + prg * 16384 + chr * 8192;
}

static void line(void *user, int y, const uint8_t *pixels)
{
    int *lines = user;
    CHECK_EQ((*lines)++, y);
    memcpy(seen[y], pixels, NES_WIDTH);
}

static void frame(void)
{
    int lines = 0;
    size_t count = nes_frame(&console, 0, line, &lines, NULL);
    CHECK(count == 183 || count == 184);
    CHECK_EQ(lines, NES_HEIGHT);
    CHECK(!console.jam);
}

static void headers(void)
{
    size_t size = image(0, 1, 0);
    CHECK_EQ(nes_init(&console, rom, 15), NES_BAD_FILE);
    CHECK_EQ(nes_init(&console, rom, size - 1), NES_BAD_FILE);
    CHECK_EQ(nes_init(&console, rom, size + 1), NES_BAD_FILE);
    rom[7] = 8;
    CHECK_EQ(nes_init(&console, rom, size), NES_UNSUPPORTED);
    rom[7] = 0;
    rom[6] = 4;
    rom[16] = 0x5a;
    CHECK_EQ(nes_init(&console, rom, size + 512), NES_OK);
    CHECK_EQ(console.sram[4096], 0x5a);
    rom[6] = 0x40;
    CHECK_EQ(nes_init(&console, rom, size), NES_UNSUPPORTED);
    rom[0] = 0;
    CHECK_EQ(nes_init(&console, rom, size), NES_BAD_FILE);
    size = image(0, 1, 0);
    rom[16] = 2; /* KIL */
    CHECK_EQ(nes_init(&console, rom, size), NES_OK);
    CHECK_EQ(nes_frame(&console, 0, NULL, NULL, NULL), 0);
    CHECK(console.jam);
}

static void nes2(void)
{
    size_t size = image(0, 2, 1);
    rom[7] = 8;
    rom[12] = 2; /* dual-region NROM */
    rom[15] = 1;
    CHECK_EQ(nes_init(&console, rom, size), NES_OK);
    rom[12] = 1;
    CHECK_EQ(nes_init(&console, rom, size), NES_UNSUPPORTED);
    rom[12] = 0;
    rom[8] = 1; /* mapper 256 must not alias NROM */
    CHECK_EQ(nes_init(&console, rom, size), NES_UNSUPPORTED);
    rom[8] = 0;
    rom[9] = 255;
    rom[4] = 15 << 2;
    rom[5] = 13 << 2;
    CHECK_EQ(nes_init(&console, rom, size), NES_OK);
    rom[4] = 255;
    CHECK_EQ(nes_init(&console, rom, size), NES_UNSUPPORTED);

    size = image(4, 16, 16);
    rom[7] = 10;
    rom[10] = rom[11] = 7;
    rom[13] = 2;
    CHECK_EQ(nes_init(&console, rom, size), NES_OK);
    CHECK(!console.battery);
    CHECK_EQ(nes_init(&console, rom, size - 1), NES_BAD_FILE);
    rom[8] = 16; /* MMC6 */
    CHECK_EQ(nes_init(&console, rom, size), NES_UNSUPPORTED);
    rom[8] = 0;
    rom[7] = 8;
    rom[6] |= 2;
    rom[10] = 0x70;
    CHECK_EQ(nes_init(&console, rom, size), NES_OK);
    CHECK(console.battery);
    rom[10] = 0x80;
    CHECK_EQ(nes_init(&console, rom, size), NES_UNSUPPORTED);
}

static void mapper4(void)
{
    size_t size = image(4, 4, 2);
    for (unsigned i = 0; i < 8; i++)
        rom[16 + i * NES_PAGE] = (uint8_t)i;
    for (unsigned i = 0; i < 16; i++)
        rom[16 + 8 * NES_PAGE + i * 1024] = (uint8_t)i;
    /* Execute in the fixed last bank while changing both mapping modes.
     * An IRQ acknowledges itself once and returns to the idle loop. */
    static const uint8_t program[] = {
        0xa9, 0x40, 0x8d, 0x17, 0x40, /* inhibit APU frame IRQ */
        0xa9, 6, 0x8d, 0, 0x80, 0xa9, 3, 0x8d, 1, 0x80,
        0xa9, 7, 0x8d, 0, 0x80, 0xa9, 5, 0x8d, 1, 0x80,
        0xa9, 0xc0, 0x8d, 0, 0x80, 0xa9, 11, 0x8d, 1, 0x80,
        0xa9, 0xc2, 0x8d, 0, 0x80, 0xa9, 13, 0x8d, 1, 0x80,
        0xa9, 0x80, 0x8d, 1, 0xa0, 0x8d, 0, 0x60,
        0xa9, 0xc0, 0x8d, 1, 0xa0, 0x8d, 0, 0x60,
        0xad, 0, 0x60, 0x85, 1,
        0xa9, 0, 0x8d, 1, 0xa0, 0xad, 0, 0x60, 0x85, 2,
        0xa9, 8, 0x8d, 0, 0x20, 0xa9, 24, 0x8d, 1, 0x20,
        0xa9, 40, 0x8d, 0, 0xc0, 0x8d, 1, 0xc0, 0x8d, 1, 0xe0,
        0x58, 0xd0, 0xfe, /* CLI, BNE */
    };
    uint8_t *fixed = rom + 16 + 7 * NES_PAGE;
    memcpy(fixed + 0x100, program, sizeof program);
    memcpy(fixed + 0x200, (uint8_t[]){0x8d, 0, 0xe0, 0xe6, 0, 0x40}, 6);
    fixed[0x1ffd] = 0xe1;
    fixed[0x1fff] = 0xe2;
    CHECK_EQ(nes_init(&console, rom, size), NES_OK);
    CHECK_EQ(console.pc, 0xe100);
    frame();
    CHECK_EQ(console.prg[0][0], 6);
    CHECK_EQ(console.prg[1][0], 5);
    CHECK_EQ(console.prg[2][0], 3);
    CHECK_EQ(console.prg[3][0], 7);
    CHECK_EQ(console.chr[0][0], 13);
    CHECK_EQ(console.chr[4][0], 10);
    CHECK_EQ(console.chr[5][0], 11);
    CHECK_EQ(console.ram[0], 1);
    CHECK_EQ(console.ram[1], 0x80);
    CHECK_EQ(console.ram[2], 0x60);
    CHECK(!console.mmc3.enabled && !console.mmc3.pending);
    frame();
    CHECK_EQ(console.ram[0], 1);
}

static void pattern_ram(void)
{
    size_t size = image(4, 2, 0);
    rom[7] = 8;
    rom[11] = 7;
    /* Map CHR RAM bank 6 at $1000, write through the PPU, then move the
     * bank to $0000. A write to $a000 changes only switchable mirroring. */
    static const uint8_t program[] = {
        0xa9, 2, 0x8d, 0, 0x80, 0xa9, 6, 0x8d, 1, 0x80,
        0xa9, 0x10, 0x8d, 6, 0x20, 0xa9, 0, 0x8d, 6, 0x20,
        0xa9, 0x5a, 0x8d, 7, 0x20, 0xa9, 0x82, 0x8d, 0, 0x80,
        0xa9, 0, 0x8d, 0, 0xa0, 0x4c, 35, 0x80,
    };
    memcpy(rom + 16, program, sizeof program);
    for (unsigned four = 0; four < 2; four++) {
        rom[6] = 0x40 | (four << 3);
        CHECK_EQ(nes_init(&console, rom, size), NES_OK);
        unsigned mirror = console.mirror;
        frame();
        CHECK_EQ(console.chr_ram[6 * NES_PATTERN], 0x5a);
        CHECK_EQ(console.chr[0][0], 0x5a);
        CHECK_EQ(console.chr[4][0], 0);
        CHECK_EQ(console.mirror == mirror, four);
    }
}

static void cpu(void)
{
    size_t size = image(0, 1, 0);
    static const uint8_t program[] = {
        0xf8, 0x18, 0xa9, 0x49, 0x69, 0x51, 0x85, 0, /* decimal ignored, 0x9a */
        0x08, 0x68, 0x85, 1,                           /* N, V and D set, C clear */
        0x38, 0xa9, 0, 0xe9, 1, 0x85, 2,              /* 0-1 -> 0xff */
        0xa9, 0x11, 0x8d, 0, 0x0a,                    /* mirror of $0200 */
        0xa9, 0x02, 0x8d, 0x14, 0x40,                 /* OAM DMA */
        0xa9, 0x80, 0x8d, 0, 0x03,                    /* high byte of $03ff pointer */
        0xa9, 0x40, 0x8d, 0xff, 0x03,
        0x6c, 0xff, 0x03,                              /* indirect JMP wraps -> $8040 */
    };
    static const uint8_t sub[] = {
        0x20, 0x48, 0x80, 0x00, 0xea, 0x4c, 0x45, 0x80, /* call, BRK, spin */
        0xe6, 3, 0x60, 0xe6, 4, 0x40,
    };
    memcpy(rom + 16, program, sizeof program);
    memcpy(rom + 16 + 64, sub, sizeof sub);
    rom[16 + 0x3ffe] = 0x4b;
    rom[16 + 0x3fff] = 0x80;
    CHECK_EQ(nes_init(&console, rom, size), NES_OK);
    frame();
    CHECK_EQ(console.ram[0], 0x9a);
    CHECK_EQ(console.ram[1] & 0xc9, 0xc8);
    CHECK_EQ(console.ram[2], 255);
    CHECK_EQ(console.ram[3], 1);
    CHECK_EQ(console.ram[4], 1);
    CHECK_EQ(console.sprites[0], 0x11);
    CHECK_EQ(console.sp, 0xfd);
    CHECK(console.cycles >= 29780 && console.cycles <= 29784);
}

static void banks(void)
{
    static const int mappers[] = {1, 2, 3, 7, 66};
    for (int i = 0; i < 5; i++) {
        int mapper = mappers[i];
        unsigned prg = mapper == 3 ? 2 : 4;
        unsigned chr = mapper == 7 || mapper == 2 ? 0 : 2;
        size_t size = image((unsigned)mapper, prg, chr);
        for (unsigned j = 0; j < prg; j++) {
            uint8_t *page = rom + 16 + j * 16384;
            page[123] = (uint8_t)j;
            for (int k = 0; k < (mapper == 1 ? 5 : 1); k++) {
                /* Switch the lower page or the CHR page, from identical code in all banks. */
                page[5 * k] = 0xa9;
                page[5 * k + 1] = mapper == 66 ? 17 : mapper == 1 ? k == 0 : 1;
                page[5 * k + 2] = 0x8d;
                page[5 * k + 3] = 0;
                page[5 * k + 4] = 0xe0;
            }
            int at = mapper == 1 ? 25 : 5;
            page[at] = 0x4c;
            page[at + 1] = (uint8_t)at;
            page[at + 2] = 0x80;
        }
        if (chr)
            rom[16 + prg * 16384 + 8192] = 0x56;
        CHECK_EQ(nes_init(&console, rom, size), NES_OK);
        frame();
        CHECK_EQ(console.prg[0][123], mapper == 3 ? 0 : mapper == 1 || mapper == 2 ? 1 : 2);
        CHECK_EQ(console.prg[2][123], prg - 1);
        CHECK_EQ(console.chr[0][0], mapper == 3 || mapper == 66 ? 0x56 : 0);
    }
}

static void video_and_sound(void)
{
    size_t size = image(0, 1, 0);
    static const uint8_t program[] = {
        0xa9, 0, 0x8d, 6, 0x20, 0x8d, 6, 0x20, 0xa9, 0xff, 0x8d, 7, 0x20, /* pattern 0 */
        0xa9, 0x3f, 0x8d, 6, 0x20, 0xa9, 0x10, 0x8d, 6, 0x20, /* $3f10 mirrors $3f00 */
        0xa9, 0x16, 0x8d, 7, 0x20, 0xa9, 0x2a, 0x8d, 7, 0x20, /* background, sprite */
        0xa9, 0x3f, 0x8d, 6, 0x20, 0xa9, 1, 0x8d, 6, 0x20, 0xa9, 0x20, 0x8d, 7, 0x20,
        0xa9, 7, 0x8d, 4, 0x20, 0xa9, 0, 0x8d, 4, 0x20, 0x8d, 4, 0x20, /* sprite at (8,8) */
        0xa9, 8, 0x8d, 4, 0x20,
        0xa9, 0, 0x8d, 0, 0x20, 0x8d, 5, 0x20, 0x8d, 5, 0x20,
        0xa9, 0x1e, 0x8d, 1, 0x20, /* enable background and sprites */
        0xa9, 1, 0x8d, 0x15, 0x40, 0xa9, 0xbf, 0x8d, 0, 0x40, /* constant pulse */
        0xa9, 0xf0, 0x8d, 2, 0x40, 0xa9, 8, 0x8d, 3, 0x40,
        0x2c, 2, 0x20, 0x50, 0xfb, 0xe6, 7, 0xd0, 0xfe, /* wait for sprite zero */
    };
    memcpy(rom + 16, program, sizeof program);
    CHECK_EQ(nes_init(&console, rom, size), NES_OK);
    frame();
    frame();
    CHECK_EQ(seen[0][0], 0x20);
    CHECK_EQ(seen[8][7], 0x20);
    CHECK_EQ(seen[8][8], 0x2a);
    CHECK_EQ(seen[9][8], 0x16);
    CHECK_EQ(console.ram[7], 1);
    size_t samples = 0;
    int16_t pcm[NES_FRAME_SAMPLES];
    int low = 0, high = 0;
    for (int i = 0; i < 60; i++) {
        size_t count = nes_frame(&console, 0, NULL, NULL, pcm);
        samples += count;
        for (size_t j = 0; j < count; j++) {
            if (pcm[j] < low)
                low = pcm[j];
            if (pcm[j] > high)
                high = pcm[j];
        }
    }
    CHECK(samples > 10990 && samples < 11030);
    CHECK(low < -1000 && high > 1000);

    /* Without a picture sprite 0, now further right, is hit at the same time. The program
     * waits for that and counts on from there. */
    static const uint8_t place[] = {0xa9, 8, 0x8d, 4, 0x20};
    for (size_t i = 0; i + sizeof place <= sizeof program; i++)
        if (!memcmp(program + i, place, sizeof place))
            rom[16 + i + 1] = 200;
    uint8_t *spin = rom + 16 + sizeof program - 4;
    unsigned at = 0x8000 + sizeof program - 4;
    memcpy(spin, (uint8_t[]){0xe6, 8, 0x4c, (uint8_t)at, (uint8_t)(at >> 8)}, 5);
    for (int drawn = 0; drawn < 2; drawn++) {
        CHECK_EQ(nes_init(&console, rom, size), NES_OK);
        for (int i = 0; i < 2; i++) {
            if (drawn)
                frame();
            else
                nes_frame(&console, 0, NULL, NULL, NULL);
        }
        CHECK_EQ(console.ram[8], 16);
    }
}

static uint32_t hash;

static void add_hash(const void *data, size_t size)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < size; i++)
        hash = (hash ^ p[i]) * 16777619u;
}

static void hash_line(void *user, int y, const uint8_t *pixels)
{
    (void)user;
    (void)y;
    add_hash(pixels, NES_WIDTH);
}

/* The built-in game, played with changing buttons. The hashes of its pictures and its sound
 * were taken before the core was made faster. A console that nobody watches goes the same way. */
static void unseen(void)
{
    static nes_t blind;
    static const uint8_t buttons[] = {0, NES_START, NES_RIGHT, NES_A, NES_LEFT | NES_A, NES_UP};
    CHECK_EQ(nes_init(&console, orbit_rom, sizeof orbit_rom), NES_OK);
    CHECK_EQ(nes_init(&blind, orbit_rom, sizeof orbit_rom), NES_OK);
    uint32_t sound = hash = 2166136261u;
    for (int i = 0; i < 1500; i++) {
        uint8_t b = buttons[i / 20 % 6];
        int16_t pcm[2][NES_FRAME_SAMPLES] = {{0}};
        size_t count = nes_frame(&console, b, hash_line, NULL, pcm[0]);
        CHECK_EQ(nes_frame(&blind, b, NULL, NULL, pcm[1]), count);
        CHECK(!memcmp(pcm[0], pcm[1], sizeof pcm[0]));
        uint32_t picture = hash;
        hash = sound;
        add_hash(pcm[0], sizeof pcm[0]);
        sound = hash;
        hash = picture;
        CHECK_EQ(blind.pc, console.pc);
        CHECK_EQ(blind.cycles, console.cycles);
        CHECK_EQ(blind.status, console.status);
        if (memcmp(blind.ram, console.ram, sizeof blind.ram)) {
            CHECK(!"RAM of the console without a picture");
            break;
        }
    }
    CHECK_EQ(hash, 0xe16f5b9d);
    CHECK_EQ(sound, 0x95e27d19);
}

/* Runs code at $8000 for a frame. An NMI counts at $30, an IRQ at $31. */
static void run(const uint8_t *code, size_t size, uint8_t control)
{
    size_t bytes = image(0, 1, 0);
    memcpy(rom + 16, code, size);
    memcpy(rom + 16 + 0x3f00, (uint8_t[]){0xe6, 0x30, 0x40, 0xe6, 0x31, 0x40}, 6);
    memcpy(rom + 16 + 0x3ffa, (uint8_t[]){0, 0xbf, 0, 0x80, 3, 0xbf}, 6);
    CHECK_EQ(nes_init(&console, rom, bytes), NES_OK);
    console.ctrl = control;
    frame();
}

/* A loop that waits is passed over, one that does something is not. */
static void waits(void)
{
    static const uint8_t counted[] = {0xe6, 0x10, 0xa5, 0x11, 0xf0, 0xfa};
    run(counted, sizeof counted, 0);
    CHECK_EQ(console.idle, 0);
    CHECK_EQ(console.ram[0x10], 147);
    static const uint8_t adding[] = {0xa9, 7, 0xc9, 8, 0x69, 1, 0x4c, 2, 0x80};
    run(adding, sizeof adding, 0);
    CHECK_EQ(console.idle, 0);
    CHECK_EQ(console.a, 64);
    /* LDA, CMP, BNE until the NMI has counted, then a jump to itself. */
    static const uint8_t nmi[] = {0xa5, 0x30, 0xc9, 1, 0xd0, 0xfa, 0xe6, 0x12, 0x4c, 8, 0x80};
    run(nmi, sizeof nmi, 0x80);
    CHECK_EQ(console.ram[0x30], 1);
    CHECK_EQ(console.ram[0x12], 1);
    CHECK_EQ(console.idle, 3);
    CHECK_EQ(console.pc, 0x8008);
    CHECK(console.cycles >= 29780 && console.cycles <= 29784);
    /* The flag of the picture comes between two passes. */
    static const uint8_t blank[] = {0x2c, 2, 0x20, 0x10, 0xfb, 0xe6, 0x13, 0x4c, 7, 0x80};
    run(blank, sizeof blank, 0);
    CHECK_EQ(console.ram[0x13], 1);
    CHECK_EQ(console.idle, 3);
    /* The wait ends with the NMI, and the count after it is not one. */
    static const uint8_t woken[] = {0xa5, 0x30, 0xf0, 0xfc, 0xe6, 0x13, 0x4c, 4, 0x80};
    run(woken, sizeof woken, 0x80);
    CHECK_EQ(console.idle, 0);
    CHECK_EQ(console.ram[0x30], 1);
    CHECK_EQ(console.ram[0x13], 40);
}

/* Code runs from RAM and from battery RAM, and an instruction may lie in two pages. */
static void places(void)
{
    static const uint8_t program[] = {
        0xa2, 4, 0xbd, 0x20, 0x80, 0x9d, 0xfd, 0x07, 0x9d, 0, 0x60, /* to $07fd and $6000 */
        0xca, 0x10, 0xf4, 0x4c, 0xfd, 0x07,
    };
    static const uint8_t copied[] = {0xe6, 0x40, 0x4c, 0xff, 0x9f};
    size_t bytes = image(0, 1, 0);
    memcpy(rom + 16, program, sizeof program);
    memcpy(rom + 16 + 0x20, copied, sizeof copied);
    memcpy(rom + 16 + 0x1fff, (uint8_t[]){0x4c, 0, 0x60}, 3);
    CHECK_EQ(nes_init(&console, rom, bytes), NES_OK);
    frame();
    /* 11 cycles a round, and the count has gone round ten times. */
    CHECK_EQ(console.ram[0x40], 138);
    CHECK_EQ(console.sram[0], 0xe6);

    /* The operand at $c000 is in the last bank, not in the one that follows in the file. */
    bytes = image(2, 4, 0);
    memcpy(rom + 16, (uint8_t[]){0x4c, 0xfd, 0xbf}, 3);
    memcpy(rom + 16 + 0x3ffd, (uint8_t[]){0xe6, 0x40, 0x4c}, 3);
    memcpy(rom + 16 + 0xc000, (uint8_t[]){0x02, 0xc0, 0xe6, 0x41, 0x4c, 0x04, 0xc0}, 7);
    CHECK_EQ(nes_init(&console, rom, bytes), NES_OK);
    frame();
    CHECK_EQ(console.ram[0x40], 1);
    CHECK_EQ(console.ram[0x41], 1);
}

/* A sunset over two headlands. Four palettes, one per band. */
static unsigned pixel(int x, int y)
{
    if (y < 80) {
        if ((x + 29 * y) % 73 == 5 && (x + 7 * y) % 17 < 3)
            return 3;
        return y < 28 ? 0 : y < 57 ? 1 : 2;
    }
    int ridge = 92 + (x < 128 ? x * 3 / 5 : (255 - x) * 4 / 5);
    int peak = ridge + (abs(x % 24 - 12) - 6) / 2;
    if (y < 144) {
        if (y >= peak)
            return 0;
        if ((x - 146) * (x - 146) + (y - 115) * (y - 115) < 33 * 33)
            return 3;
        return y < 110 ? 1 : 2;
    }
    if (x + (y - 144) * 2 < 78 || 255 - x + y - 144 < 44)
        return 0;
    int wave = (x + y * 13 + 3 * (y / 5)) % 40;
    if (abs(x - 146) < 29 - (y - 144) / 5 && wave < 28 && y % 4 < 2)
        return 3;
    return wave < 18 && y % 6 < 2 ? 2 : 1;
}

static size_t sunset(void)
{
    size_t size = image(0, 1, 1);
    rom[6] |= 2;
    uint8_t *prg = rom + 16, *chr = prg + 16384, *map = prg + 512;
    unsigned count = 0;
    for (int y = 0; y < 30; y++) {
        unsigned palette = y < 10 ? 0 : y < 18 ? 1 : y < 24 ? 2 : 3;
        for (int x = 0; x < 32; x++) {
            uint8_t tile[16] = {0};
            for (int i = 0; i < 8; i++) {
                for (int j = 0; j < 8; j++) {
                    unsigned p = pixel(x * 8 + j, y * 8 + i);
                    tile[i] |= (p & 1) << (7 - j);
                    tile[8 + i] |= (p >> 1) << (7 - j);
                }
            }
            unsigned k = 0;
            while (k < count && memcmp(chr + k * 16, tile, sizeof tile))
                k++;
            if (k == count) {
                memcpy(chr + k * 16, tile, sizeof tile);
                count++;
            }
            map[32 * y + x] = (uint8_t)k;
            map[960 + y / 4 * 8 + x / 4] |= palette << ((y & 2) * 2 + (x & 2));
        }
    }
    CHECK(count <= 256);
    static const uint8_t colours[] = {
        0x01, 0x12, 0x14, 0x30, 0x01, 0x24, 0x26, 0x38,
        0x01, 0x21, 0x22, 0x37, 0x01, 0x11, 0x12, 0x27,
    };
    memcpy(prg + 256, colours, sizeof colours);
    static const uint8_t program[] = {
        0xee, 0, 0x60,      /* launch count */
        0xa9, 0x3f, 0x8d, 6, 0x20, 0xa9, 0, 0x8d, 6, 0x20, /* palette */
        0xa2, 0, 0xbd, 0, 0x81, 0x8d, 7, 0x20, 0xe8, 0xe0, 16, 0xd0, 0xf5,
        0xa9, 0x20, 0x8d, 6, 0x20, 0xa9, 0, 0x8d, 6, 0x20, /* tile map */
        0xa2, 0, 0xbd, 0, 0x82, 0x8d, 7, 0x20, 0xe8, 0xd0, 0xf7,
        0xbd, 0, 0x83, 0x8d, 7, 0x20, 0xe8, 0xd0, 0xf7,
        0xbd, 0, 0x84, 0x8d, 7, 0x20, 0xe8, 0xd0, 0xf7,
        0xbd, 0, 0x85, 0x8d, 7, 0x20, 0xe8, 0xd0, 0xf7,
        0xa9, 0, 0x8d, 5, 0x20, 0x8d, 5, 0x20, /* scroll */
        0xa9, 0x80, 0x8d, 0, 0x20, 0xa9, 10, 0x8d, 1, 0x20,
        0x4c, 0x80, 0x80,
    };
    static const uint8_t poll[] = {
        0xa9, 1, 0x8d, 0x16, 0x40, 0xa9, 0, 0x8d, 0x16, 0x40, /* latch */
        0xa2, 8, 0xad, 0x16, 0x40, 0x4a, 0x66, 0x10, 0xca, 0xd0, 0xf7,
        0xa5, 0x10, 0x8d, 1, 0x60, 0x4c, 0x80, 0x80,
    };
    memcpy(prg, program, sizeof program);
    memcpy(prg + 128, poll, sizeof poll);
    memcpy(prg + 192, (uint8_t[]){0xe6, 0x20, 0x40}, 3); /* count NMIs */
    prg[0x3ffa] = 192;
    prg[0x3ffb] = 0x80;
    return size;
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
    stage_wait(400);
}

/* Before the first game is on the card, without one and with one. */
static void no_games(const char *language)
{
    stage_card_in(false);
    stage_language(language);
    stage_open(&app_nes);
    CHECK(pictured("no-card", language));
    stage_close();
    stage_card_in(true);
    stage_open(&app_nes);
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
        snprintf(path, sizeof path, "/nes/note-%d.txt", i);
        stage_file(path, "");
    }
    stage_open(&app_nes);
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
        snprintf(path, sizeof path, "/nes/note-%d.txt", i);
        CHECK(os_remove(path));
    }
}

static void library(void)
{
    stage_language("pl");
    stage_card_in(false);
    stage_open(&app_nes);
    CHECK(stage_picture("no-card"));
    start();
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK(stage_replayed() >= 5000);
    const nes_t *built_in = &((const console_t *)os_memory(NULL))->nes;
    CHECK(built_in->program && !built_in->jam);
    CHECK_EQ(built_in->programs, 1);
    CHECK(!built_in->battery);
    CHECK(stage_picture("orbit-title"));
    press(OS_KEY_ENTER);
    stage_wait(260);
    CHECK(stage_picture("orbit-play"));
    stage_key('x', 0, OS_PRESS);
    stage_wait(1250);
    CHECK(stage_picture("orbit-shield"));
    CHECK_EQ(built_in->names[2 * 32 + 11], '6'); /* One crystal and one rock. */
    stage_key('x', 0, OS_RELEASE);
    stage_wait(18000);
    CHECK(stage_picture("orbit-over"));
    press(OS_KEY_ENTER);
    stage_wait(260);
    CHECK_EQ(built_in->names[2 * 32 + 11], '0');
    CHECK(!built_in->jam);
    leave();
    CHECK(stage_picture("no-card"));
    stage_card_in(true);
    stage_file("/nes/.file.nes", "");
    stage_file("/nes/later/sub.nes", "");
    stage_file("/nes/other.txt", "");
    stage_wait(2200);
    CHECK(stage_picture("empty"));
    size_t bytes = sunset();
    stage_bytes("/nes/Cypel.NES", rom, bytes);
    stage_bytes("/nes/Rzeka.nes", rom, bytes);
    stage_bytes("/nes/Wschód.nes", rom, bytes);
    stage_bytes("/nes/Zatoka.nes", rom, bytes);
    press(OS_KEY_TAB);
    CHECK(stage_picture("list"));
    press(OS_KEY_DOWN);
    CHECK(stage_picture("selected"));
    press(OS_KEY_RIGHT);
    CHECK(stage_picture("last"));
    press(OS_KEY_LEFT);
    CHECK(stage_picture("selected"));
    start();
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK(stage_replayed() >= 5000 && stage_replayed() < 7500);
    CHECK(stage_picture("play"));
    const nes_t *n = &((const console_t *)os_memory(NULL))->nes;
    CHECK_EQ(n->sram[0], 1);
    CHECK(n->ram[0x20] > 25 && n->ram[0x20] < 40);
    unsigned keys[] = {'X', 'z', OS_KEY_TAB, OS_KEY_ENTER, OS_KEY_UP, OS_KEY_DOWN,
                       OS_KEY_LEFT, OS_KEY_RIGHT};
    for (int i = 0; i < 8; i++) {
        stage_key(keys[i], 0, OS_PRESS);
        stage_wait(35);
        CHECK_EQ(n->sram[1], 1 << i);
        stage_key(keys[i], 0, OS_RELEASE);
        stage_wait(35);
        CHECK_EQ(n->sram[1], 0);
    }
    press(OS_KEY_ESC);
    CHECK(stage_picture("pause"));
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    unsigned draws = stage_drawn();
    stage_wait(500);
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
    CHECK(stage_picture("selected"));
    size_t size;
    const uint8_t *save = stage_file_bytes("/nes/Cypel.sav", &size);
    CHECK(save && size == NES_SRAM && save[0] == 1);
    start();
    CHECK_EQ(n->sram[0], 2);
    stage_card_space(0);
    leave();
    CHECK(stage_picture("save-failed"));
    save = stage_file_bytes("/nes/Cypel.sav", &size);
    CHECK(save && size == NES_SRAM && save[0] == 1);
    stage_card_space(1024);
    press(OS_KEY_ENTER);
    stage_wait(200);
    CHECK(stage_picture("selected"));
    save = stage_file_bytes("/nes/Cypel.sav", &size);
    CHECK(save && size == NES_SRAM && save[0] == 2);
    start();
    stage_close();
    save = stage_file_bytes("/nes/Cypel.sav", &size);
    CHECK(save && size == NES_SRAM && save[0] == 3);

    stage_opened("/nes/Cypel.NES");
    stage_open(&app_nes);
    stage_wait(600);
    stage_close();
    save = stage_file_bytes("/nes/Cypel.sav", &size);
    CHECK(save && size == NES_SRAM && save[0] == 4);
    stage_file("/games/set/Cypel.sav", "keep");
    stage_bytes("/games/set/Cypel.NES", rom, bytes);
    stage_opened("/games/set/Cypel.NES");
    stage_open(&app_nes);
    stage_wait(600);
    leave();
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    save = stage_file_bytes("/games/set/Cypel.NES.sav", &size);
    CHECK(save && size == NES_SRAM && save[0] == 1);
    CHECK(!strcmp(stage_file_text("/games/set/Cypel.sav"), "keep"));
}

/* The card holds a save of another size. The app leaves it as it is. */
static void old_save(const char *language)
{
    stage_language(language);
    stage_file("/nes/Cypel.sav", "old");
    stage_open(&app_nes);
    start();
    CHECK(pictured("save", language));
    press(OS_KEY_ENTER);
    CHECK(!strcmp(stage_file_text("/nes/Cypel.sav"), "old"));
    stage_close();
    CHECK(os_remove("/nes/Cypel.sav"));
}

static void other_mapper(const char *language)
{
    stage_language(language);
    stage_open(&app_nes);
    start();
    CHECK(pictured("mapper", language));
    press(OS_KEY_ESC);
    CHECK(stage_is_open());
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
}

static void errors(void)
{
    for (int i = 0; i < LANGUAGES; i++)
        old_save(languages[i]);
    size_t size = image(4, 1, 0);
    stage_bytes("/nes/Cypel.NES", rom, size);
    for (int i = 0; i < LANGUAGES; i++)
        other_mapper(languages[i]);

    stage_language("en");
    stage_file("/nes/Cypel.NES", "too short");
    stage_open(&app_nes);
    start();
    CHECK(stage_picture("bad-rom"));
    stage_close();
    size = image(0, 1, 0);
    rom[16] = 2; /* KIL */
    stage_bytes("/nes/Cypel.NES", rom, size);
    stage_open(&app_nes);
    start();
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(stage_picture("stopped"));
    stage_close();
}

static void silent(void)
{
    size_t size = image(0, 1, 0);
    static const uint8_t program[] = {
        0xa9, 0x3f, 0x8d, 6, 0x20, 0xa9, 0, 0x8d, 6, 0x20, 0xa9, 0x16, 0x8d, 7, 0x20,
        0xa9, 8, 0x8d, 1, 0x20, 0x4c, 20, 0x80,
    };
    memcpy(rom + 16, program, sizeof program);
    stage_bytes("/nes/Cypel.NES", rom, size);
    stage_id("no-speaker");
    stage_open(&app_nes);
    start();
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    const uint16_t *pixels = stage_pixels();
    for (int y = 0; y < 135; y++) {
        for (int x = LCD_X; x < LCD_X + LCD_W; x++) {
            if (pixels[y * 240 + x] != 0xd986) {
                CHECK_EQ(pixels[y * 240 + x], 0xd986);
                break;
            }
        }
    }
    leave();
    stage_close();
    stage_id(NULL);
    os_entry_t entry;
    CHECK(!os_look("/nes/Cypel.sav", &entry));
}

static void cancelled_load(void)
{
    size_t size = image(2, 8, 0);
    rom[6] |= 2;
    stage_bytes("/nes/Cypel.NES", rom, size);
    stage_open(&app_nes);
    press(OS_KEY_ENTER);
    stage_wait(40);
    press(OS_KEY_ESC);
    stage_close();
    os_entry_t entry;
    CHECK(!os_look("/nes/Cypel.sav", &entry));
    stage_open(&app_nes);
    press(OS_KEY_ENTER);
    stage_wait(40);
    stage_card_in(false);
    stage_wait(100);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    stage_close();
    stage_card_in(true);
    CHECK(!os_look("/nes/Cypel.sav", &entry));
}

static void starting(void)
{
    /* The cartridge comes at once. A load this short gets no words. */
    stage_open(&app_nes);
    press(OS_KEY_DOWN);
    stage_key(OS_KEY_ENTER, 0, OS_PRESS);
    CHECK(stage_picture("loading"));
    stage_close();
    stage_open(&app_nes);
    press(OS_KEY_DOWN);
    stage_card_in(false);
    press(OS_KEY_ENTER);
    stage_wait(40);
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(stage_picture("unread"));
    stage_card_in(true);
    stage_close();
}

static void boundaries(void)
{
    /* A card cartridge named like the built-in one is a distinct selection. */
    size_t size = image(66, 8, 4);
    memcpy(rom + 16, (uint8_t[]){0x4c, 0, 0x80}, 3);
    stage_bytes("/nes/Orbit Rush.nes", rom, size);
    stage_open(&app_nes);
    press(OS_KEY_DOWN);
    press(OS_KEY_DOWN);
    start();
    const nes_t *n = &((const console_t *)os_memory(NULL))->nes;
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    CHECK_EQ(n->mapper, 66);
    CHECK_EQ(n->programs, 8);
    stage_close();
    stage_open(&app_nes);
    start();
    n = &((const console_t *)os_memory(NULL))->nes;
    CHECK_EQ(n->mapper, 66);
    stage_close();

    static const uint8_t oversized[IMAGE_MAX + 1];
    stage_bytes("/nes/Orbit Rush.nes", oversized, sizeof oversized);
    stage_open(&app_nes);
    start();
    CHECK_EQ(stage_voice(), OS_VOICE_OFF);
    CHECK(stage_picture("too-large"));
    stage_close();

    /* Starting the built-in game can interrupt a long directory scan. The
     * resumed list includes 512 card files plus the built-in one. */
    for (int i = 0; i < 520; i++) {
        char path[40];
        snprintf(path, sizeof path, "/nes/Title-%03d.nes", i);
        stage_file(path, "");
    }
    stage_open(&app_nes);
    start();
    CHECK_EQ(stage_voice(), OS_SPEAKER);
    n = &((const console_t *)os_memory(NULL))->nes;
    CHECK_EQ(n->mapper, 0);
    leave();
    CHECK(stage_picture("many"));
    stage_close();
}

static void paged(void)
{
    /* Largest MMC3 image, including a trainer. The fixed bank maps
     * independent program and graphics pages chosen by the test. */
    size_t size = image(4, 32, 32) + 512;
    rom[6] |= 4;
    rom[7] = 8;
    rom[16] = 0xa5;
    uint8_t *prg = rom + 528;
    for (unsigned i = 0; i < 64; i++)
        prg[i * NES_PAGE] = (uint8_t)i;
    for (unsigned i = 0; i < 256; i++)
        prg[64 * NES_PAGE + i * NES_PATTERN] = (uint8_t)i;
    static const uint8_t program[] = {
        0xa9, 6, 0x8d, 0, 0x80, 0xa5, 0, 0x8d, 1, 0x80,
        0xa9, 2, 0x8d, 0, 0x80, 0xa5, 0, 0x8d, 1, 0x80,
        0xad, 0, 0x80, 0x85, 1, 0x4c, 0, 0xe1,
    };
    uint8_t *fixed = prg + 63 * NES_PAGE;
    memcpy(fixed + 0x100, program, sizeof program);
    fixed[0x1ffc] = 0;
    fixed[0x1ffd] = 0xe1;
    stage_card_space(2048);
    stage_bytes("/nes/Banks.nes", rom, size);
    stage_open(&app_nes);
    machine_t m;
    CHECK(!nes_machine_open(&m, "Banks.nes"));
    CHECK_EQ(nes_machine_transfer(&m), IO_DONE);
    nes_t *n = &m.console->nes;
    CHECK_EQ(n->sram[4096], 0xa5);
    CHECK(n->page != NULL);
    static uint16_t screen[240 * 135];
    gfx_surface_t surface;
    gfx_surface_init(&surface, screen, 240, 135, GFX_RGB565);
    for (unsigned i = 0; i < 256; i++) {
        n->ram[0] = (uint8_t)i;
        CHECK(nes_machine_frame(&m, &surface, 0));
        CHECK_EQ(n->ram[1], i & 63);
        CHECK_EQ(n->chr[4][0], i);
        CHECK_EQ(n->chr[5][0], 5);
        CHECK_EQ(n->prg[1][0], 1);
        CHECK_EQ(n->prg[2][0], 62);
        CHECK(m.misses <= 2);
    }
    /* A frame that is passed over leaves the picture alone. */
    memset(screen, 0x5a, sizeof screen);
    CHECK(nes_machine_frame(&m, NULL, 0));
    CHECK_EQ(screen[67 * 240 + 120], 0x5a5a);
    CHECK(nes_machine_frame(&m, &surface, 0));
    CHECK(screen[67 * 240 + 120] != 0x5a5a);
    stage_card_in(false);
    n->ram[0] = 40;
    CHECK(!nes_machine_frame(&m, &surface, 0));
    CHECK(n->page_error && m.error);
    nes_machine_close(&m);
    stage_close();
    stage_card_in(true);
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_TOO_LARGE, OS_FONT_17_BOLD, 140, 2},
        {TEXT_STOPPED, OS_FONT_17_BOLD, 140, 2},
        {TEXT_LOADING, OS_FONT_17_BOLD, 140, 2},
        {TEXT_SAVING, OS_FONT_17_BOLD, 140, 2},
    };
    cartridge_fits();
    WORDS_FIT(places);
    both_fit(TEXT_SOUND, OS_FONT_15_BOLD, TEXT_UNAVAILABLE, OS_FONT_14, 204);
}

int main(void)
{
    headers();
    nes2();
    mapper4();
    pattern_ram();
    cpu();
    banks();
    video_and_sound();
    unseen();
    waits();
    places();
    for (int i = 0; i < LANGUAGES; i++)
        no_games(languages[i]);
    nothing();
    library();
    errors();
    silent();
    cancelled_load();
    stage_language("pl");
    size_t size = sunset();
    stage_bytes("/nes/Cypel.NES", rom, size);
    stage_open(&app_nes);
    CHECK(stage_picture("selected"));
    press(OS_KEY_UP);
    start();
    leave();
    CHECK(stage_picture("list"));
    stage_close();
    stage_open(&app_nes);
    CHECK(stage_picture("list"));
    stage_close();
    starting();
    boundaries();
    paged();
    words();
    TEST_END();
}
