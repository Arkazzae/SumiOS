/* The Game Boy core on programs of a few dozen bytes, written here by hand. Each runs from 0150 and
 * leaves its results in memory, on the screen or in the sound. */
#include "gb/gb.h"
#include "test.h"

#include <string.h>

enum { BANKS = 4, RATE = 11025 };

static uint8_t rom[BANKS * GB_BANK], cart_ram[0x8000];
static uint8_t *slots[2];
static int refuse = -1; /* A bank that cannot be read. */
static uint32_t last_bank[2];
static gb_t gb;
static uint8_t picture[GB_HEIGHT][GB_WIDTH];
static int lines, next_line, out_of_order;
static int16_t pcm[GB_FRAME_SAMPLES(RATE)];

/* Every bank comes in memory of its own, freed when its slot gets another. */
static const uint8_t *give_bank(void *user, int slot, uint32_t bank)
{
    CHECK(user == rom);
    CHECK(bank < BANKS);
    if ((int)bank == refuse)
        return NULL;
    free(slots[slot]);
    slots[slot] = malloc(GB_BANK);
    last_bank[slot] = bank;
    return memcpy(slots[slot], rom + bank * GB_BANK, GB_BANK);
}

static void take_line(void *user, int y, const uint8_t *shades)
{
    (void)user;
    if (y != next_line)
        out_of_order++;
    next_line = (y + 1) % GB_HEIGHT;
    memcpy(picture[y], shades, GB_WIDTH);
    lines++;
}

static const gb_host_t host = {.user = rom, .bank = give_bank, .line = take_line};

/* A cartridge of this type. Each bank starts with 0xb0 and its number. */
static void cartridge(uint8_t type, uint8_t ram)
{
    memset(rom, 0, sizeof rom);
    memset(cart_ram, 0, sizeof cart_ram);
    for (int i = 0; i < BANKS; i++)
        rom[i * GB_BANK] = (uint8_t)(0xb0 + i);
    memcpy(rom + 0x100, (uint8_t[]){0x00, 0xc3, 0x50, 0x01}, 4); /* nop; jp 0150 */
    rom[0x147] = type;
    rom[0x149] = ram;
}

static gb_error_t start(void)
{
    lines = next_line = out_of_order = 0;
    return gb_init(&gb, &host, sizeof rom, cart_ram, sizeof cart_ram, RATE);
}

static void run(int frames)
{
    while (frames--)
        gb_run_frame(&gb, 0, pcm, sizeof pcm / sizeof *pcm);
}

#define PROGRAM(at, ...) \
    memcpy(rom + (at), (const uint8_t[]){__VA_ARGS__}, sizeof(const uint8_t[]){__VA_ARGS__})

static void flags(void)
{
    enum { Z = 0x80, N = 0x40, H = 0x20, C = 0x10 };
    static const struct {
        uint8_t a, f, op[2], want_a, want_f;
    } cases[] = {
        {0x3a, 0, {0xc6, 0xc6}, 0x00, Z | H | C}, /* ADD */
        {0x0f, 0, {0xc6, 0x01}, 0x10, H},
        {0xe1, C, {0xce, 0x0f}, 0xf1, H},         /* ADC */
        {0xff, C, {0xce, 0x00}, 0x00, Z | H | C},
        {0x3e, 0, {0xd6, 0x3e}, 0x00, Z | N},     /* SUB */
        {0x3e, C, {0xd6, 0x0f}, 0x2f, N | H},
        {0x3b, C, {0xde, 0x4f}, 0xeb, N | H | C}, /* SBC */
        {0x3c, 0, {0xfe, 0x40}, 0x3c, N | C},     /* CP */
        {0x5a, C, {0xe6, 0x3f}, 0x1a, H},         /* AND */
        {0xff, C, {0xee, 0xff}, 0x00, Z},         /* XOR */
        {0x5a, C, {0xf6, 0x03}, 0x5b, 0},         /* OR */
        {0x7d, 0, {0x27}, 0x83, 0},               /* DAA: 45 + 38 */
        {0x4b, N | H, {0x27}, 0x45, N},           /* DAA: 83 - 38 */
        {0x9a, 0, {0x27}, 0x00, Z | C},
        {0xff, C, {0x3c}, 0x00, Z | H | C},       /* INC A keeps C */
        {0x00, 0, {0x3d}, 0xff, N | H},           /* DEC A */
        {0x85, Z, {0x07}, 0x0b, C},               /* RLCA */
        {0x81, 0, {0x1f}, 0x40, C},               /* RRA */
        {0x01, 0, {0x0f}, 0x80, C},               /* RRCA */
        {0x80, 0, {0x17}, 0x00, C},               /* RLA never sets Z */
        {0x35, Z | C, {0x2f}, 0xca, Z | N | H | C}, /* CPL */
        {0x11, Z | N | H, {0x37}, 0x11, Z | C},   /* SCF */
        {0x11, Z | N | H | C, {0x3f}, 0x11, Z},   /* CCF */
        {0x80, 0, {0xcb, 0x17}, 0x00, Z | C},     /* RL A */
        {0x01, C, {0xcb, 0x1f}, 0x80, C},         /* RR A */
        {0x8a, 0, {0xcb, 0x2f}, 0xc5, 0},         /* SRA A */
        {0x80, 0, {0xcb, 0x27}, 0x00, Z | C},     /* SLA A */
        {0x01, 0, {0xcb, 0x3f}, 0x00, Z | C},     /* SRL A */
        {0xf1, C, {0xcb, 0x37}, 0x1f, 0},         /* SWAP A */
        {0x80, C, {0xcb, 0x7f}, 0x80, H | C},     /* BIT 7,A */
        {0x7f, N, {0xcb, 0x7f}, 0x7f, Z | H},
        {0xff, 0, {0xcb, 0xa7}, 0xef, 0},         /* RES 4,A */
        {0x00, C, {0xcb, 0xe7}, 0x10, C},         /* SET 4,A */
    };
    enum { COUNT = sizeof cases / sizeof *cases };
    cartridge(0, 0);
    PROGRAM(0x150, 0x31, 0x00, 0xe0); /* ld sp,e000 */
    uint8_t *p = rom + 0x153;
    for (int i = 0; i < COUNT; i++) {
        /* ld bc,af of the case; push bc; pop af; the instruction; push af */
        const uint8_t code[8] = {0x01, cases[i].f, cases[i].a, 0xc5, 0xf1,
                                 cases[i].op[0], cases[i].op[1], 0xf5};
        memcpy(p, code, sizeof code);
        p += sizeof code;
    }
    /* ld hl,8a23; ld bc,0605; add hl,bc; push hl; push af; ld sp,fff8; ld hl,sp+8; push hl to c000;
     * jr -2 */
    memcpy(p,
           (uint8_t[]){0x21, 0x23, 0x8a, 0x01, 0x05, 0x06, 0x09, 0xe5, 0xf5, 0x31, 0xf8, 0xff, 0xf8,
                       0x08, 0xf5, 0xc1, 0x79, 0xea, 0x00, 0xc0, 0x7c, 0xea, 0x01, 0xc0, 0x18, 0xfe},
           26);
    CHECK_EQ(start(), GB_OK);
    run(2);
    for (int i = 0; i < COUNT; i++) {
        int a = gb_peek(&gb, (uint16_t)(0xdfff - 2 * i)), f = gb_peek(&gb, (uint16_t)(0xdffe - 2 * i));
        if (a != cases[i].want_a || f != cases[i].want_f) {
            printf("case %d, opcode %02x %02x: A %02x F %02x\n", i, cases[i].op[0], cases[i].op[1], a,
                   f);
            CHECK(!"the right result and flags");
        }
    }
    CHECK_EQ(gb_peek(&gb, 0xdfff - 2 * COUNT), 0x90); /* ADD HL */
    CHECK_EQ(gb_peek(&gb, 0xdffe - 2 * COUNT), 0x28);
    CHECK_EQ(gb_peek(&gb, 0xdffc - 2 * COUNT) & 0x70, H);
    CHECK_EQ(gb_peek(&gb, 0xc000), H | C); /* LD HL,SP+8 */
    CHECK_EQ(gb_peek(&gb, 0xc001), 0x00);
}

static void timer(void)
{
    cartridge(0, 0);
    /* The interrupt counts at ff80. */
    PROGRAM(0x50, 0xf5, 0xf0, 0x80, 0x3c, 0xe0, 0x80, 0xf1, 0xd9);
    PROGRAM(0x150, 0x3e, 0xf0, 0xe0, 0x06, 0xe0, 0x05, /* TMA and TIMA f0 */
            0x3e, 0x04, 0xe0, 0x07, 0xe0, 0xff,        /* 4096 Hz, interrupt on */
            0xfb, 0x76, 0x18, 0xfd);                   /* ei; halt; jr to halt */
    CHECK_EQ(start(), GB_OK);
    run(10);
    /* One in 16 x 256 cycles of 10 x 17556, and the first comes early by what DIV has counted. */
    CHECK_EQ(gb_peek(&gb, 0xff80), 42);

    /* TIMA goes from ff to 0, stays there for a cycle, and only then is TMA. */
    static const uint8_t want[4] = {0xff, 0xff, 0x00, 0x77};
    for (int i = 0; i < 4; i++) {
        cartridge(0, 0);
        PROGRAM(0x150, 0x3e, 0x05, 0xe0, 0x07,    /* 262144 Hz: a step in 4 cycles */
                0x3e, 0x77, 0xe0, 0x06,           /* TMA 77 */
                0x3e, 0xfe, 0xe0, 0x04, 0xe0, 0x05); /* DIV 0, and 3 cycles later TIMA fe */
        /* i nops, then ldh a,(05), which reads 6 + i cycles after DIV was cleared; ldh (80),a */
        memcpy(rom + 0x15e + i, (uint8_t[]){0xf0, 0x05, 0xe0, 0x80, 0x18, 0xfe}, 6);
        CHECK_EQ(start(), GB_OK);
        run(1);
        CHECK_EQ(gb_peek(&gb, 0xff80), want[i]);
    }
}

static void halt(void)
{
    cartridge(0, 0);
    /* With interrupts off and one pending, HALT reads the next byte twice. */
    PROGRAM(0x150, 0xf3, 0x3e, 0x01, 0xe0, 0xff, 0xe0, 0x0f, /* di; IE and IF 1 */
            0x76, 0x3c, 0xe0, 0x80,                          /* halt; inc a; ldh (80),a */
            /* EI and HALT with one pending: it is taken, and returns to the HALT at 015e. */
            0x3e, 0x01, 0xfb, 0x76, 0x00);
    PROGRAM(0x40, 0xe1, 0x7c, 0xe0, 0x81, 0x7d, 0xe0, 0x82, 0x18, 0xfe); /* pop hl; store it */
    CHECK_EQ(start(), GB_OK);
    run(2);
    CHECK_EQ(gb_peek(&gb, 0xff80), 3);
    CHECK_EQ(gb_peek(&gb, 0xff81), 0x01);
    CHECK_EQ(gb_peek(&gb, 0xff82), 0x5e);

    /* EI lets one more instruction run. */
    cartridge(0, 0);
    PROGRAM(0x150, 0x3e, 0x01, 0xe0, 0xff, 0xe0, 0x0f, 0xfb, 0x3c, 0x3c, 0x3c);
    PROGRAM(0x40, 0xe0, 0x80, 0x18, 0xfe);
    CHECK_EQ(start(), GB_OK);
    run(1);
    CHECK_EQ(gb_peek(&gb, 0xff80), 2);
}

static void mapper(void)
{
    cartridge(0x03, 3); /* MBC1 with 32 KB */
    PROGRAM(0x150, 0x3e, 0x0a, 0xea, 0x00, 0x00,       /* RAM on */
            0x3e, 0x02, 0xea, 0x00, 0x20,              /* bank 2 */
            0xfa, 0x00, 0x40, 0xea, 0x00, 0xc0,        /* its first byte to c000 */
            0x3e, 0x00, 0xea, 0x00, 0x20,              /* bank 0 is bank 1 here */
            0xfa, 0x00, 0x40, 0xea, 0x01, 0xc0,        /**/
            0x3e, 0x07, 0xea, 0x00, 0x20,              /* 7 is 3 in a ROM of 4 */
            0xfa, 0x00, 0x40, 0xea, 0x02, 0xc0,        /**/
            0x3e, 0x01, 0xea, 0x00, 0x60,              /* RAM banking, bank 2 */
            0x3e, 0x02, 0xea, 0x00, 0x40,              /**/
            0x3e, 0x77, 0xea, 0x05, 0xa0,              /* 77 to its byte 5 */
            0x3e, 0x00, 0xea, 0x00, 0x00,              /* RAM off */
            0x3e, 0x55, 0xea, 0x05, 0xa0,              /* lost */
            0xfa, 0x05, 0xa0, 0xea, 0x03, 0xc0, 0x18, 0xfe);
    CHECK_EQ(start(), GB_OK);
    run(1);
    CHECK_EQ(gb_peek(&gb, 0xc000), 0xb2);
    CHECK_EQ(gb_peek(&gb, 0xc001), 0xb1);
    CHECK_EQ(gb_peek(&gb, 0xc002), 0xb3);
    CHECK_EQ(gb_peek(&gb, 0xc003), 0xff);
    CHECK_EQ(cart_ram[0x4005], 0x77);
    CHECK_EQ(last_bank[0], 0);
    CHECK_EQ(last_bank[1], 3);

    cartridge(0x06, 0); /* MBC2: half bytes, repeated every 512 */
    PROGRAM(0x150, 0x3e, 0x0a, 0xea, 0x00, 0x00, 0x3e, 0x02, 0xea, 0x00, 0x21, /* on; bank 2 */
            0x3e, 0x5c, 0xea, 0x03, 0xa2, 0xfa, 0x03, 0xa0, 0xea, 0x00, 0xc0,
            0xfa, 0x00, 0x40, 0xea, 0x01, 0xc0, 0x18, 0xfe);
    CHECK_EQ(start(), GB_OK);
    run(1);
    CHECK_EQ(cart_ram[3], 0x0c);
    CHECK_EQ(gb_peek(&gb, 0xc000), 0xfc);
    CHECK_EQ(gb_peek(&gb, 0xc001), 0xb2);

    cartridge(0x1b, 3); /* MBC5: bank 0 is bank 0, and the ninth bit is 0 in a ROM of 4 */
    PROGRAM(0x150, 0x3e, 0x00, 0xea, 0x00, 0x20, 0xfa, 0x00, 0x40, 0xea, 0x00, 0xc0, /**/
            0x3e, 0x01, 0xea, 0x00, 0x30, 0x3e, 0x02, 0xea, 0x00, 0x20,              /**/
            0xfa, 0x00, 0x40, 0xea, 0x01, 0xc0, 0x18, 0xfe);
    CHECK_EQ(start(), GB_OK);
    run(1);
    CHECK_EQ(gb_peek(&gb, 0xc000), 0xb0);
    CHECK_EQ(gb_peek(&gb, 0xc001), 0xb2);

    /* A bank that cannot be read ends the emulation. */
    cartridge(0x01, 0);
    PROGRAM(0x150, 0x3e, 0x02, 0xea, 0x00, 0x20, 0x18, 0xfe);
    CHECK_EQ(start(), GB_OK);
    refuse = 2;
    run(1);
    CHECK_EQ(gb.error, GB_NO_BANK);
    CHECK_EQ(gb_run_frame(&gb, 0, pcm, 100), 0);
    refuse = 0;
    CHECK_EQ(start(), GB_NO_BANK);
    refuse = -1;
}

static void real_time_clock(void)
{
    cartridge(0x10, 2); /* MBC3 with its clock */
    PROGRAM(0x150, 0x3e, 0x0a, 0xea, 0x00, 0x00, 0x3e, 0x08, 0xea, 0x00, 0x40, /* on; seconds */
            0xaf, 0xea, 0x00, 0x60, 0x3c, 0xea, 0x00, 0x60,                    /* latch */
            0xfa, 0x00, 0xa0, 0xea, 0x00, 0xc0, 0x18, 0xf0);
    CHECK_EQ(start(), GB_OK);
    run(130); /* 2.18 s */
    CHECK_EQ(gb_peek(&gb, 0xc000), 2);

    uint8_t save[GB_CLOCK_SAVE] = {0};
    save[0] = 58, save[4] = 59, save[8] = 23, save[12] = 0xff, save[16] = 0x01;
    save[40] = 100; /* Saved at 100, a second and a half before day 512, and loaded at 105. */
    CHECK(gb_clock_load(&gb, save, sizeof save, 105));
    gb_clock_save(&gb, 0x123456789, save);
    CHECK_EQ(save[0], 3);
    CHECK_EQ(save[4], 0);
    CHECK_EQ(save[8], 0);
    CHECK_EQ(save[12], 0);
    CHECK_EQ(save[16], 0x80); /* The days have run over. */
    CHECK_EQ(save[40], 0x89);
    CHECK_EQ(save[44], 0x01);
    CHECK(gb_clock_load(&gb, save, sizeof save - 4, 0));
    CHECK(!gb_clock_load(&gb, save, 20, 0));
}

/* The first shades of a line as digits. */
static void check_line(int y, int x, const char *want)
{
    char got[GB_WIDTH + 1] = {0};
    for (size_t i = 0; i < strlen(want); i++)
        got[i] = (char)('0' + picture[y][x + (int)i]);
    if (strcmp(got, want)) {
        printf("line %d from %d is %s, want %s\n", y, x, got, want);
        CHECK(!"the right line");
    }
}

static void screen(void)
{
    cartridge(0, 0);
    /* Row 0 of tile 1 has colours 00221133, and of tile 2 31312020. */
    rom[0x1010] = 0x0f, rom[0x1011] = 0x33;
    rom[0x1020] = 0xf0, rom[0x1021] = 0xaa;
    /* Three sprites on line 0, by y, x, tile and attributes: the second is under the first where
     * they meet, for its x is higher. The first and the third are behind the background, and the
     * first is flipped. */
    PROGRAM(0x1100, 16, 12, 2, 0x00, 16, 8, 2, 0xa0, 16, 22, 2, 0x80);
    PROGRAM(0x150, 0xaf, 0xe0, 0x40,                   /* screen off */
            0x21, 0x00, 0x80, 0x11, 0x00, 0x10, 0x01, 0x30, 0x00, 0xcd, 0x00, 0x02, /* tiles */
            0x21, 0x00, 0xfe, 0x11, 0x00, 0x11, 0x01, 0xa0, 0x00, 0xcd, 0x00, 0x02, /* sprites */
            0x3e, 0x01, 0xea, 0x00, 0x98, 0xea, 0x01, 0x98, 0xea, 0x00, 0x9c, /* tile 1 in maps */
            0xe0, 0x4a, 0x3e, 0x03, 0xe0, 0x43,        /* WY 1, SCX 3 */
            0x3e, 0x6b, 0xe0, 0x4b,                    /* WX 107: from pixel 100 */
            0x3e, 0xe4, 0xe0, 0x47, 0x3e, 0x1b, 0xe0, 0x48, /* palettes: as is, and reversed */
            0x3e, 0xf3, 0xe0, 0x40, 0x18, 0xfe);       /* all on */
    PROGRAM(0x200, 0x1a, 0x22, 0x13, 0x0b, 0x78, 0xb1, 0x20, 0xf8, 0xc9); /* copy bc from de to hl */
    CHECK_EQ(start(), GB_OK);
    run(1);
    CHECK(lines >= GB_HEIGHT);
    CHECK_EQ(memcmp(picture, (uint8_t[GB_HEIGHT][GB_WIDTH]){{0}}, sizeof picture), 0);
    run(2);
    lines = out_of_order = 0;
    run(1);
    CHECK_EQ(lines, GB_HEIGHT);
    CHECK_EQ(out_of_order, 0);
    check_line(0, 0, "21133022111330020210100000000000");
    check_line(0, 96, "000000000000000");
    check_line(1, 0, "0000000000000000");
    check_line(1, 96, "0000002211330000");
    check_line(2, 96, "0000000000000000");
}

static uint32_t hash;

/* Runs, and hashes the sound. Returns how often it crosses from below 0 in the last 10 frames. */
static int listen(int frames, int *peak)
{
    int crossings = 0, last = 1;
    *peak = 0;
    hash = 0x811c9dc5;
    for (int f = 0; f < frames; f++) {
        uint32_t n = gb_run_frame(&gb, 0, pcm, sizeof pcm / sizeof *pcm);
        for (uint32_t i = 0; i < n; i++) {
            hash = (hash ^ (uint16_t)pcm[i]) * 0x01000193;
            if (f < frames - 10)
                continue;
            crossings += last < 0 && pcm[i] >= 0;
            last = pcm[i];
            if (abs(pcm[i]) > *peak)
                *peak = abs(pcm[i]);
        }
    }
    return crossings;
}

static void sound(void)
{
    int peak;
    cartridge(0, 0);
    /* Second pulse channel, half duty, full volume, both sides: 1024 Hz. */
    PROGRAM(0x150, 0x3e, 0x77, 0xe0, 0x24, 0x3e, 0x22, 0xe0, 0x25, 0x3e, 0x80, 0xe0, 0x16, /**/
            0x3e, 0xf0, 0xe0, 0x17, 0x3e, 0x80, 0xe0, 0x18, 0x3e, 0x87, 0xe0, 0x19,        /**/
            0xf0, 0x26, 0xe0, 0x80, 0x18, 0xfa); /* NR52 to ff80 for ever */
    CHECK_EQ(start(), GB_OK);
    int crossings = listen(60, &peak);
    CHECK(crossings >= 170 && crossings <= 172); /* 10 frames are 0.1674 s */
    /* 15 steps by a gain of 16 are 7680 each way. The capacitor lets it sag a little. */
    CHECK(peak > 7600 && peak < 8600);
    CHECK_EQ(hash, 0x9708ec0a);
    CHECK_EQ(gb_peek(&gb, 0xff80), 0xf3); /* The first channel is still on from the start. */

    /* The same, with a length of 1/256 s: it falls silent. */
    rom[0x159] = 0xbf, rom[0x165] = 0xc7;
    CHECK_EQ(start(), GB_OK);
    listen(60, &peak);
    CHECK_EQ(peak, 0);
    CHECK_EQ(gb_peek(&gb, 0xff80), 0xf1);

    /* The wave channel on the left at half volume, playing a ramp, and noise on the right. */
    cartridge(0, 0);
    PROGRAM(0x150, 0x21, 0x30, 0xff, 0x3e, 0x01, 0x22, 0xc6, 0x11, 0xcb, 0x6d, 0x20, 0xf9, /**/
            0x3e, 0x73, 0xe0, 0x24, 0x3e, 0x48, 0xe0, 0x25,                                /**/
            0x3e, 0x80, 0xe0, 0x1a, 0x3e, 0x40, 0xe0, 0x1c, 0x3e, 0x00, 0xe0, 0x1d,        /**/
            0x3e, 0x87, 0xe0, 0x1e, 0x3e, 0xa7, 0xe0, 0x21, 0x3e, 0x34, 0xe0, 0x22,        /**/
            0x3e, 0x80, 0xe0, 0x23, 0x18, 0xfe);
    CHECK_EQ(start(), GB_OK);
    listen(60, &peak);
    CHECK_EQ(hash, 0xc080ba5e);
    CHECK(peak > 500);
}

static void headers(void)
{
    gb_cart_t cart;
    cartridge(0x1b, 4);
    CHECK_EQ(gb_cart(rom, sizeof rom, &cart), GB_OK);
    CHECK_EQ(cart.ram, 128 * 1024);
    CHECK_EQ(cart.mbc, 5);
    CHECK(cart.battery);
    CHECK_EQ(start(), GB_BAD_RAM);
    CHECK_EQ(gb_cart(rom, sizeof rom - 1, &cart), GB_NOT_ROM);
    CHECK_EQ(gb_cart(rom, GB_BANK, &cart), GB_NOT_ROM);
    rom[0x147] = 0xfc;
    CHECK_EQ(start(), GB_BAD_MAPPER);
    cartridge(0, 0);
    rom[0x143] = 0xc0;
    CHECK_EQ(start(), GB_COLOR_ONLY);
    rom[0x143] = 0x80;
    CHECK_EQ(gb_init(&gb, &host, sizeof rom, NULL, 0, RATE), GB_OK);
    CHECK_EQ(gb_init(&gb, &host, sizeof rom, NULL, 0, 0), GB_BAD_RATE);
    CHECK_EQ(gb_init(&gb, &host, 0, NULL, 0, RATE), GB_NOT_ROM);
    CHECK_EQ(gb_run_frame(&gb, 0, pcm, 10), 0);
}

static gb_color_t color;

static gb_error_t start_color(void)
{
    gb_host_t h = host;
    h.color = &color;
    lines = next_line = out_of_order = 0;
    return gb_init(&gb, &h, sizeof rom, cart_ram, sizeof cart_ram, RATE);
}

static void color_banks(void)
{
    cartridge(0, 0);
    CHECK_EQ(start_color(), GB_OK);
    CHECK(!gb.link.host.color);
    rom[0x143] = 0x80;
    CHECK_EQ(start(), GB_OK);
    CHECK_EQ(gb.r[7], 1); /* Dual-mode game on a DMG. */
    PROGRAM(0x150,
            0xaf, 0xe0, 0x40,                      /* LCD off */
            0x3e, 0x13, 0xea, 0x00, 0xd0,          /* bank 1 */
            0x3e, 7, 0xe0, 0x70,                   /* SVBK=7 */
            0x3e, 0x72, 0xea, 0x00, 0xf0,          /* write through the echo */
            0xfa, 0x00, 0xd0, 0xea, 0x00, 0xc0,    /* read the ordinary address */
            0xaf, 0xe0, 0x70,                      /* SVBK=0 selects 1 */
            0x3e, 0x12, 0xea, 0x01, 0x80,          /* video bank 0 */
            0x3e, 1, 0xe0, 0x4f,
            0x3e, 0x34, 0xea, 0x01, 0x80,          /* video bank 1 */
            0x3e, 0xbf, 0xe0, 0x68,                /* BG index 63, increment */
            0x3e, 0x56, 0xe0, 0x69, 0x3c, 0xe0, 0x69,
            0x3e, 0x80, 0xe0, 0x6a,                /* OBJ index 0, increment */
            0x3e, 0x78, 0xe0, 0x6b, 0x76);
    CHECK_EQ(start_color(), GB_OK);
    CHECK_EQ(gb.r[7], 0x11);
    run(1);
    CHECK_EQ(gb_peek(&gb, 0xc000), 0x72);
    CHECK_EQ(gb_peek(&gb, 0xf000), 0x13);
    CHECK_EQ(gb.vram[1], 0x12);
    CHECK_EQ(color.vram[1], 0x34);
    CHECK_EQ(color.palette[63], 0x56);
    CHECK_EQ(color.palette[0], 0x57);
    CHECK_EQ(color.palette[64], 0x78);
    CHECK_EQ(gb.palette_index[0], 0x81);
    CHECK_EQ(gb.palette_index[1], 0x81);
    CHECK_EQ(picture[0][0], 64); /* White with the display disabled. */

    /* A palette write in mode 3 is ignored but still advances BGPI. */
    PROGRAM(0x150, 0x3e, 0x80, 0xe0, 0x68, 0x06, 3, 0x05, 0x20, 0xfd,
            0xaf, 0xe0, 0x69, 0xf0, 0x69, 0xea, 0x00, 0xc0, 0x76);
    CHECK_EQ(start_color(), GB_OK);
    run(1);
    CHECK_EQ(gb.palette_index[0], 0x81);
    CHECK_EQ(color.palette[0], 0xff);
    CHECK_EQ(gb_peek(&gb, 0xc000), 0xff);
}

static void color_dma(void)
{
    cartridge(0, 0);
    rom[0x143] = 0xc0;
    for (int i = 0; i < 80; i++)
        rom[0x200 + i] = 1 + i;
    PROGRAM(0x150, 0x3e, 1, 0xe0, 0x4f,                  /* video bank 1 */
            0x3e, 2, 0xe0, 0x51, 0x3e, 9, 0xe0, 0x52,   /* 0209 rounds to 0200 */
            0x3e, 0xef, 0xe0, 0x54,                      /* destination 80e0 */
            0x3e, 1, 0xe0, 0x55,                         /* two blocks immediately */
            0xf0, 0x55, 0xea, 0x00, 0xc0,                /* completed before next read */
            0x3e, 0x82, 0xe0, 0x55,                      /* three more in HBlank */
            0x18, 0xfe);
    CHECK_EQ(start_color(), GB_OK);
    run(1);
    CHECK_EQ(gb_peek(&gb, 0xc000), 0xff);
    CHECK_EQ(gb.hdma, 0xff);
    CHECK_EQ(gb.vram[0xe0], 0);
    CHECK(!memcmp(color.vram + 0xe0, rom + 0x200, 80));

    /* Arm then cancel before the first HBlank. */
    PROGRAM(0x150, 0x3e, 2, 0xe0, 0x51, 0x3e, 0x82, 0xe0, 0x55,
            0xaf, 0xe0, 0x55, 0x18, 0xfe);
    CHECK_EQ(start_color(), GB_OK);
    run(1);
    CHECK_EQ(gb.hdma, 0x80);
    CHECK_EQ(gb.vram[0], 0);

    /* With LCD off, a new HBlank transfer copies just its first block. */
    PROGRAM(0x150, 0xaf, 0xe0, 0x40, 0x3e, 2, 0xe0, 0x51,
            0x3e, 0x81, 0xe0, 0x55, 0x18, 0xfe);
    CHECK_EQ(start_color(), GB_OK);
    run(1);
    CHECK_EQ(gb.hdma, 0);
    CHECK_EQ(gb.vram[0], 1);
    CHECK_EQ(gb.vram[16], 0);

    /* A two-block general transfer wraps within the selected video bank. */
    PROGRAM(0x150, 0xaf, 0xe0, 0x40, 0x3e, 2, 0xe0, 0x51, 0x3e, 0xff,
            0xe0, 0x53, 0xe0, 0x54, 0x3e, 1, 0xe0, 0x55, 0x76);
    CHECK_EQ(start_color(), GB_OK);
    run(1);
    CHECK_EQ(gb.hdma, 0xff);
    CHECK_EQ(gb.vram[0x1ff0], 1);
    CHECK_EQ(gb.vram[0], 17);
}

static void color_pixels(void)
{
    cartridge(0, 0);
    rom[0x143] = 0xc0;
    PROGRAM(0x150, 0x76);
    CHECK_EQ(start_color(), GB_OK);
    gb.ppu.lcdc |= 2;
    color.vram[0x1800] = 0xeb; /* BG priority, both flips, bank 1, palette 3. */
    color.vram[14] = 1;
    color.vram[17] = 0xff;
    memcpy(gb.oam, (uint8_t[]){16, 8, 1, 0x0d}, 4); /* bank 1, palette 5, colour 2 */
    run(1);
    CHECK_EQ(picture[0][0], 13); /* BG colour 1 covers OBJ. */
    CHECK_EQ(picture[0][1], 54); /* BG colour 0 leaves OBJ visible. */
    gb.ppu.lcdc &= ~1;
    run(1);
    CHECK_EQ(picture[0][0], 54); /* Master priority off. */
    memcpy(gb.oam, (uint8_t[]){16, 9, 1, 0x09, 16, 8, 1, 0x0d}, 8);
    run(1);
    CHECK_EQ(picture[0][1], 38); /* Earlier entry has priority. */
    gb.opri = 1;
    run(1);
    CHECK_EQ(picture[0][1], 54); /* Leftmost sprite has priority. */
}

static void color_audio(void)
{
    cartridge(0, 0);
    rom[0x143] = 0xc0;
    PROGRAM(0x150, 0xaf, 0xe0, 0x26,             /* power off */
            0x3e, 0x3f, 0xe0, 0x16,              /* cannot change length */
            0x3e, 0x47, 0xe0, 0x30,              /* wave RAM remains writable */
            0x3e, 0x80, 0xe0, 0x26, 0xe0, 0x1a, 0xe0, 0x1e, /* start wave */
            0xf0, 0x3f, 0xea, 0, 0xc0,           /* read current byte at any address */
            0x3e, 0x67, 0xe0, 0x3a,              /* write current byte */
            0xaf, 0xe0, 0x1a, 0xf0, 0x77, 0xea, 1, 0xc0, 0x76);
    CHECK_EQ(start_color(), GB_OK);
    run(1);
    CHECK_EQ(gb.apu.pulse[1].length.count, 0);
    CHECK_EQ(gb_peek(&gb, 0xc000), 0x47);
    CHECK_EQ(gb.apu.wave_ram[0], 0x67);
    CHECK_EQ(gb_peek(&gb, 0xc001), 0); /* PCM34, both channels silent. */
}

static void color_speed(void)
{
    cartridge(0x10, 3);
    rom[0x143] = 0x80;
    PROGRAM(0x150, 0x3e, 1, 0xe0, 0x4d, 0x10, 0, /* KEY1 and STOP */
            0xf0, 0x4d, 0xea, 0x00, 0xc0,
            0x3e, 0x83, 0xe0, 2,                  /* fast internal serial */
            0x06, 10, 0x05, 0x20, 0xfd,
            0xf0, 1, 0xea, 0x01, 0xc0, 0x18, 0xfe);
    CHECK_EQ(start_color(), GB_OK);
    run(1);
    CHECK_EQ(gb_peek(&gb, 0xc000), 0xfe);
    CHECK_EQ(gb_peek(&gb, 0xc001), 0xff);
    CHECK_EQ(gb.cycle, 1);
    CHECK_EQ(gb.requested & 8, 8);
    for (int i = 0; i < 59; i++) {
        uint32_t samples = gb_run_frame(&gb, 0, pcm, sizeof pcm / sizeof *pcm);
        CHECK(samples == 184 || samples == 185);
    }
    CHECK_EQ(lines, 60 * GB_HEIGHT);
    CHECK_EQ(out_of_order, 0);
    uint8_t clock[GB_CLOCK_SAVE];
    gb_clock_save(&gb, 0, clock);
    CHECK_EQ(clock[0], 1); /* Neither audio nor the MBC3 clock doubles. */
    PROGRAM(0x156, 0x3e, 1, 0xe0, 0x4d, 0x10, 0, 0xf0, 0x4d, 0xea, 0x00, 0xc0, 0x76);
    CHECK_EQ(start_color(), GB_OK);
    run(1);
    CHECK_EQ(gb.cycle, 2);
    CHECK_EQ(gb_peek(&gb, 0xc000), 0x7e);
}

/* Random bytes as a game. The sanitizers watch. */
static void junk(void)
{
    static const uint8_t types[] = {0x00, 0x03, 0x06, 0x10, 0x1b, 0x1e};
    uint32_t x = 1;
    for (int i = 0; i < 120; i++) {
        for (size_t k = 0; k < sizeof rom; k++) {
            x ^= x << 13, x ^= x >> 17, x ^= x << 5;
            rom[k] = (uint8_t)(x >> 24);
        }
        rom[0x143] = i < 60 ? 0 : 0xc0;
        rom[0x147] = types[i % 6];
        rom[0x149] = 3;
        CHECK_EQ(i < 60 ? start() : start_color(), GB_OK);
        for (int f = 0; f < 20; f++) {
            uint32_t room = f & 1 ? 100 : sizeof pcm / sizeof *pcm;
            CHECK(gb_run_frame(&gb, (uint8_t)(x >> f), pcm, room) <= room);
            gb.pc = (uint16_t)(x >> (f & 15)); /* Random code soon hangs or sleeps. */
            gb.locked = gb.halted = false;
        }
    }
}

int main(void)
{
    flags();
    timer();
    halt();
    mapper();
    real_time_clock();
    screen();
    sound();
    headers();
    color_banks();
    color_dma();
    color_pixels();
    color_audio();
    color_speed();
    junk();
    free(slots[0]);
    free(slots[1]);
    TEST_END();
}
