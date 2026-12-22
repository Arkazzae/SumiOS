/* The card as a USB drive, against a computer and a card in memory. Commands
 * and answers are written out here from the standards named in ../usb/README.md. */
#include "msc_host.h"
#include "../usb/otg.h"
#include "test.h"
#include <string.h>

static uint8_t data[80 * MSC_BLOCK], other[80 * MSC_BLOCK];
static const unsigned buffers[] = {1, 2, 3, 8};

/* The command, the length of its data, and what should come of it. */
#define IN(length, ...) \
    host_command((const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}), true, \
                 length, data)
#define DO(...) IN(0, __VA_ARGS__)
#define CHECK_ANSWER(answer, status_, residue_)                      \
    do {                                                             \
        answer_t answer_ = (answer);                                 \
        CHECK_EQ(answer_.end, HOST_ENDED);                           \
        CHECK_EQ(answer_.status, status_);                           \
        CHECK_EQ(answer_.residue, residue_);                         \
    } while (0)
#define CHECK_SENSE(key, code, qualifier)                            \
    do {                                                             \
        CHECK_ANSWER(IN(18, 3, 0, 0, 0, 18, 0), 0, 0);               \
        CHECK_EQ(data[2] << 16 | data[12] << 8 | data[13],           \
                 (key) << 16 | (code) << 8 | (qualifier));           \
    } while (0)

static void pattern(uint8_t *bytes, unsigned size, unsigned seed)
{
    for (unsigned i = 0; i < size; ++i)
        bytes[i] = (i * 7 + i / MSC_BLOCK + seed) ^ seed >> 8;
}

/* The next command after whatever happened: write, read back, and good. */
static void works(void)
{
    static unsigned seed;
    pattern(other, 2 * MSC_BLOCK, ++seed);
    CHECK_ANSWER(host_blocks(true, disk.base + 90, 2, other), 0, 0);
    CHECK_ANSWER(host_blocks(false, disk.base + 90, 2, data), 0, 0);
    CHECK(!memcmp(data, other, 2 * MSC_BLOCK));
    CHECK(!memcmp(disk.bytes[90], other, 2 * MSC_BLOCK));
}

static void idle(unsigned passes)
{
    while (passes--)
        host_pass();
}

static void wedge(void)
{
    uint8_t good[31] = {'U', 'S', 'B', 'C', 1, 2, 3, 4, 0, 0, 0, 0, 0, 0, 6}, two[2];
    static const struct {
        uint8_t size, at, value;
    } bad[] = {{31, 0, 'V'}, {30, 0, 'U'}, {32, 0, 'U'}, {0, 0, 'U'}, {64, 0, 'U'}, {13, 3, 'S'},
               {31, 12, 0x40}, {31, 12, 1}, {31, 13, 16}, {31, 14, 0}, {31, 14, 17}};
    disk_fill(200, 0, 1);
    host_open(2);
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        uint8_t cbw[64] = {0};
        memcpy(cbw, good, sizeof good);
        cbw[bad[i].at] = bad[i].value;
        CHECK_EQ(host_out(cbw, bad[i].size), USB_WIRE_TAKEN);
        idle(2);
        uint32_t commands = msc_view().commands;
        for (unsigned again = 0; again < 3; ++again) {
            uint8_t packet[64];
            CHECK_EQ(usb_model_wire_out(&host.wire, good, 31), USB_WIRE_STALL);
            CHECK_EQ(usb_model_wire_in(&host.wire, packet), USB_WIRE_STALL);
            CHECK(host_control(0x82, 0, 0, 0x82, 2, two) == 2 && two[0] == 1 && !two[1]);
            CHECK(host_control(0x82, 0, 0, 2, 2, two) == 2 && two[0] == 1 && !two[1]);
            /* Clearing alone does not help. */
            host_clear(again & 1);
            host_clear(!(again & 1));
        }
        /* After the reset each end clears by itself, says the standard. */
        CHECK_EQ(host_control(0x21, 0xff, 0, 0, 0, NULL), 0);
        CHECK_EQ(usb_model_wire_out(&host.wire, good, 31), USB_WIRE_STALL);
        host_recover();
        CHECK(host_control(0x82, 0, 0, 0x82, 2, two) == 2 && !two[0]);
        CHECK(host_control(0x82, 0, 0, 2, 2, two) == 2 && !two[0]);
        CHECK_EQ(msc_view().commands, commands);
        works();
        CHECK_EQ(msc_view().commands, commands + 2);
    }
    host_close();
}

static void descriptors(void)
{
    uint8_t b[128];
    disk_fill(200, 0, 0);
    host_open(1);
    CHECK_EQ(host_control(128, 6, 0x100, 0, 64, b), 18);
    CHECK(b[8] == 0x3a && b[9] == 0x30 && b[10] == 2 && b[11] == 0x40 && b[16] == 3);
    CHECK_EQ(host_control(128, 6, 0x200, 0, 255, b), 32);
    CHECK(b[2] == 32 && b[4] == 1 && b[13] == 2 && b[14] == 8 && b[15] == 6 && b[16] == 0x50);
    CHECK(b[20] == 2 && b[21] == 2 && b[22] == 64 && b[27] == 0x82 && b[28] == 2 && b[29] == 64);
    CHECK_EQ(host_control(128, 6, 0x300, 0, 255, b), 4);
    CHECK_EQ(host_control(128, 6, 0x303, 0x409, 255, b), 34);
    for (unsigned i = 0; i < 16; ++i)
        CHECK(b[2 + 2 * i] == "0123456789ABCDEF"[i] && !b[3 + 2 * i]);
    CHECK_EQ(host_control(128, 6, 0x304, 0x409, 255, b), -2);
    CHECK_EQ(host_control(128, 6, 0x600, 0, 10, b), -2); /* no high speed */
    CHECK(host_control(0xa1, 0xfe, 0, 0, 1, b) == 1 && !b[0]);
    CHECK_EQ(host_control(0xa1, 0xfe, 0, 1, 1, b), -2);
    CHECK_EQ(host_control(0x21, 0xff, 0, 1, 0, b), -2);
    CHECK_EQ(host_control(0x21, 0xff, 1, 0, 0, b), -2);
    CHECK(host_control(128, 8, 0, 0, 1, b) == 1 && b[0] == 1);
    CHECK(host_control(129, 10, 0, 0, 1, b) == 1 && !b[0]);
    CHECK_EQ(host_control(1, 11, 1, 0, 0, b), -2);
    /* The computer may halt an endpoint itself. */
    CHECK_EQ(host_control(2, 3, 0, 0x82, 0, b), 0);
    CHECK(host_control(130, 0, 0, 0x82, 2, b) == 2 && b[0] == 1);
    CHECK(host_control(130, 0, 0, 2, 2, b) == 2 && b[0] == 0);
    host_clear(true);
    CHECK_EQ(host_control(2, 3, 0, 0x81, 0, b), -2);
    works();
    /* A configuration set again ends both halts. */
    CHECK_EQ(host_control(2, 3, 0, 0x82, 0, b), 0);
    CHECK_EQ(host_control(2, 3, 0, 2, 0, b), 0);
    CHECK_EQ(host_control(0, 9, 1, 0, 0, b), 0);
    CHECK(host_control(130, 0, 0, 0x82, 2, b) == 2 && b[0] == 0);
    CHECK(host_control(130, 0, 0, 2, 2, b) == 2 && b[0] == 0);
    host.wire = (usb_wire_t){0};
    works();
    CHECK_EQ(host_control(1, 11, 0, 0, 0, b), 0);
    host.wire = (usb_wire_t){0};
    works();
    CHECK(msc_view().configured);
    CHECK_EQ(host_control(0, 9, 0, 0, 0, b), 0);
    CHECK(!msc_view().configured && !usb_model_bulk(NULL, 0));
    CHECK_EQ(host_control(0xa1, 0xfe, 0, 0, 1, b), -2);
    CHECK_EQ(host_control(0x21, 0xff, 0, 0, 0, b), -2);
    CHECK_EQ(host_control(0, 9, 1, 0, 0, b), 0);
    host.wire = (usb_wire_t){0};
    works();
    host_close();
}

/* A reset without the two clears that should follow: what the computer has
 * not collected yet must not answer its next command. */
static void stale(void)
{
    uint8_t read[31] = {'U', 'S', 'B', 'C', 1, 0, 0, 0, 0, 2, 0, 0, 0x80, 0, 10,
                        0x28, 0, 0, 0, 0, 5, 0, 0, 1};
    uint8_t packet[64];
    for (unsigned taken = 0; taken < 9; ++taken) {
        disk_fill(200, 0, 0);
        host_open(2);
        CHECK_EQ(host_out(read, 31), USB_WIRE_TAKEN);
        for (unsigned i = 0; i < taken; ++i)
            CHECK_EQ(host_in(packet), 64);
        idle(3);
        CHECK_EQ(host_control(0x21, 0xff, 0, 0, 0, NULL), 0);
        CHECK_EQ(usb_model_wire_in(&host.wire, packet), USB_WIRE_STALL);
        host_clear(true);
        CHECK_EQ(usb_model_wire_in(&host.wire, packet), USB_WIRE_NAK);
        works();
        host_close();
    }
}

static void refusals(void)
{
    static msc_t memory;
    static uint8_t buffer[MSC_BLOCK];
    disk_fill(200, 0, 0);
    host_open(1); /* only for its two functions */
    host_close();
    msc_disk_t bad = {.sectors = 200, .serial = "0123456789AB", .buffer = buffer, .blocks = 1};
    CHECK(!msc_open(&memory, &bad));
    CHECK(!msc_step(0) && !msc_close() && !msc_rested() && !msc_view().configured);
    msc_finish();
}

/* Bulk-Only Transport 1.0, 6.7: n nothing, i in, o out, Host and Device. */
static void thirteen(void)
{
    for (unsigned k = 0; k < sizeof buffers / sizeof *buffers; ++k) {
        disk_fill(200, 0, k);
        host_open(buffers[k]);
        pattern(other, sizeof other, 5);
        answer_t a;
#define RW(op, count) (const uint8_t[]){op, 0, 0, 0, 0, 20, 0, 0, count, 0}, 10
        uint8_t before[8 * MSC_BLOCK];
        memcpy(before, disk.bytes[20], sizeof before);
        unsigned begun;
#define UNTOUCHED CHECK(disk.begun == begun && !memcmp(before, disk.bytes[20], sizeof before))
        CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 0, 0);                              /* 1 Hn = Dn */
        begun = disk.begun;
        CHECK_ANSWER(host_command(RW(0x28, 1), true, 0, data), 2, 0);          /* 2 Hn < Di */
        CHECK_ANSWER(DO(0x12, 0, 0, 0, 36, 0), 2, 0);
        CHECK_ANSWER(host_command(RW(0x2a, 1), false, 0, other), 2, 0);        /* 3 Hn < Do */
        a = IN(100, 0, 0, 0, 0, 0, 0);                                         /* 4 Hi > Dn */
        CHECK(a.stalled && !a.moved);
        CHECK_ANSWER(a, 0, 100);
        UNTOUCHED;
        a = host_command(RW(0x28, 2), true, 5 * 512, data);                    /* 5 Hi > Di */
        CHECK(a.stalled && a.moved == 1024 && !memcmp(data, before, 1024));
        CHECK_ANSWER(a, 0, 3 * 512);
        a = IN(200, 0x12, 0, 0, 0, 200, 0);
        CHECK(a.stalled && a.moved == 36);
        CHECK_ANSWER(a, 0, 164);
        a = IN(128, 0x12, 0, 0, 0, 36, 0);
        CHECK(a.stalled && a.moved == 36);
        a = host_command(RW(0x28, 2), true, 1024, data);                       /* 6 Hi = Di */
        CHECK(!a.stalled && a.moved == 1024 && !memcmp(data, before, 1024));
        CHECK_ANSWER(a, 0, 0);
        begun = disk.begun;
        a = host_command(RW(0x28, 3), true, 1024, data);                       /* 7 Hi < Di */
        CHECK_EQ(a.status, 2);
        CHECK_EQ(IN(20, 0x12, 0, 0, 0, 36, 0).status, 2);
        a = host_command(RW(0x2a, 2), true, 1024, data);                       /* 8 Hi <> Do */
        CHECK_EQ(a.status, 2);
        CHECK_ANSWER(host_command((uint8_t[6]){0}, 6, false, 700, other), 0, 700); /* 9 Ho > Dn */
        a = host_command(RW(0x28, 2), false, 1024, other);                     /* 10 Ho <> Di */
        CHECK_EQ(a.status, 2);
        a = host_command(RW(0x2a, 3), false, 1024, other);                     /* 13 Ho < Do */
        CHECK_EQ(a.status, 2);
        CHECK_EQ(host_command(RW(0x2a, 2), false, 1000, other).status, 2);
        UNTOUCHED;
        a = host_command(RW(0x2a, 2), false, 5 * 512 + 9, other);              /* 11 Ho > Do */
        CHECK_ANSWER(a, 0, 3 * 512 + 9);
        CHECK(!memcmp(disk.bytes[20], other, 1024));
        CHECK(!memcmp(disk.bytes[22], before + 1024, 1024));
        a = host_command(RW(0x2a, 3), false, 3 * 512, other + 512);            /* 12 Ho = Do */
        CHECK_ANSWER(a, 0, 0);
        CHECK(!memcmp(disk.bytes[20], other + 512, 3 * 512));
        /* No blocks is no error, with and without data. */
        CHECK_ANSWER(host_command(RW(0x28, 0), true, 0, data), 0, 0);
        CHECK_ANSWER(host_command(RW(0x2a, 0), false, 0, data), 0, 0);
        CHECK_ANSWER(host_command(RW(0x28, 0), true, 512, data), 0, 512);
        CHECK_ANSWER(host_command(RW(0x2a, 0), false, 512, other), 0, 512);
        works();
        host_close();
    }
}

static void commands(void)
{
    disk_fill(200, 0, 0);
    host_open(2);
    CHECK_ANSWER(IN(36, 0x12, 0, 0, 0, 36, 0), 0, 0);
    CHECK(!memcmp(data, "\x00\x80\x04\x02\x1f\0\0\0SumiOS  SD card         1.0 ", 36));
    CHECK_ANSWER(IN(255, 0x12, 1, 0, 0, 255, 0), 0, 248);
    CHECK(!memcmp(data, "\0\0\0\3\x00\x80\x83", 7));
    CHECK_ANSWER(IN(255, 0x12, 1, 0x80, 0, 255, 0), 0, 235);
    CHECK(!memcmp(data, "\0\x80\0\x10" "0123456789ABCDEF", 20));
    CHECK_ANSWER(IN(255, 0x12, 1, 0x83, 0, 255, 0), 0, 223);
    CHECK(!memcmp(data, "\0\x83\0\x1c\2\1\0\x18SumiOS  0123456789ABCDEF", 32));
    CHECK_ANSWER(IN(4, 0x12, 1, 0x83, 0, 4, 0), 0, 0);
    CHECK_ANSWER(IN(255, 0x12, 1, 0xb0, 0, 255, 0), 1, 255);
    CHECK_SENSE(5, 0x24, 0);
    CHECK_ANSWER(IN(36, 0x12, 0, 0x80, 0, 36, 0), 1, 36);
    CHECK_SENSE(5, 0x24, 0);
    CHECK_SENSE(0, 0, 0); /* told once */
    CHECK(data[0] == 0x70 && data[7] == 10);

    CHECK_ANSWER(IN(8, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0), 0, 0);
    CHECK(!memcmp(data, "\0\0\0\xc7\0\0\2\0", 8));
    CHECK_ANSWER(IN(8, 0x25, 0, 0, 0, 0, 1, 0, 0, 0, 0), 1, 8);
    CHECK_SENSE(5, 0x24, 0);
    CHECK_ANSWER(IN(32, 0x9e, 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 32, 0, 0), 0, 0);
    CHECK(!memcmp(data, "\0\0\0\0\0\0\0\xc7\0\0\2\0\0\0\0\0", 16));
    CHECK_ANSWER(IN(32, 0x9e, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 32, 0, 0), 1, 32);
    CHECK_SENSE(5, 0x24, 0);
    CHECK_ANSWER(IN(252, 0x23, 0, 0, 0, 0, 0, 0, 0, 252, 0), 0, 240);
    CHECK(!memcmp(data, "\0\0\0\x08\0\0\0\xc8\2\0\2\0", 12));

    CHECK_ANSWER(IN(192, 0x1a, 0, 0x3f, 0, 192, 0), 0, 168);
    CHECK(!memcmp(data, "\x17\0\0\0\x08\x12\0\0", 8));
    CHECK_ANSWER(IN(192, 0x1a, 0, 8, 0, 192, 0), 0, 168);
    CHECK_ANSWER(IN(4, 0x1a, 0, 0x3f, 0, 4, 0), 0, 0);
    CHECK_EQ(data[0], 0x17);
    CHECK_ANSWER(IN(192, 0x1a, 0, 0, 0, 192, 0), 0, 188);
    CHECK(!memcmp(data, "\3\0\0", 4));
    CHECK_ANSWER(IN(192, 0x1a, 0, 0x1c, 0, 192, 0), 1, 192);
    CHECK_SENSE(5, 0x24, 0);
    CHECK_ANSWER(IN(192, 0x1a, 0, 0xc8, 0, 192, 0), 1, 192);
    CHECK_SENSE(5, 0x39, 0);
    CHECK_ANSWER(IN(192, 0x5a, 0, 0x3f, 0, 0, 0, 0, 0, 192, 0), 0, 164);
    CHECK(!memcmp(data, "\0\x1a\0\0\0\0\0\0\x08\x12\0\0", 12));

    CHECK_ANSWER(IN(16, 0xa0, 0, 0, 0, 0, 0, 0, 0, 0, 16, 0, 0), 0, 0);
    CHECK(!memcmp(data, "\0\0\0\x08\0\0\0\0\0\0\0\0\0\0\0", 16));

    unsigned read = disk.steps;
    CHECK_ANSWER(DO(0x2f, 0, 0, 0, 0, 190, 0, 0, 10, 0), 0, 0);
    CHECK_EQ(disk.steps, read + 10); /* VERIFY really reads. */
    CHECK_ANSWER(DO(0x2f, 2, 0, 0, 0, 190, 0, 0, 1, 0), 1, 0);
    CHECK_SENSE(5, 0x24, 0);
    CHECK_ANSWER(DO(0x35, 0, 0, 0, 0, 0, 0, 0, 0, 0), 0, 0);
    CHECK_ANSWER(DO(0x1b, 0, 0, 0, 1, 0), 0, 0);
    CHECK_ANSWER(DO(0x1b, 0, 0, 0, 0, 0), 0, 0);
    CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 0, 0); /* A stop is not an eject. */
    CHECK_ANSWER(DO(0x1b, 0, 0, 0, 0x20, 0), 1, 0);
    CHECK_SENSE(5, 0x24, 0);

    /* Not known, a wrong length, another unit, too short a command. */
    static const uint8_t unknown[] = {0x04, 0x15, 0x3b, 0x55, 0x7f, 0x85,
                                      0x88, 0x8a, 0xa1, 0xa8, 0xff};
    for (unsigned i = 0; i < sizeof unknown; ++i) {
        CHECK_ANSWER(DO(unknown[i], 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0), 1, 0);
        CHECK_SENSE(5, 0x20, 0);
    }
    CHECK_ANSWER(host_command((uint8_t[10]){0x04}, 6, false, 100, other), 1, 100);
    CHECK_SENSE(5, 0x20, 0);
    CHECK_ANSWER(IN(512, 0x28, 0, 0, 0, 0, 0), 1, 512);
    CHECK_SENSE(5, 0x24, 0);
    uint8_t cbw[31] = {'U', 'S', 'B', 'C', 9, 0, 0, 0, 0, 0, 0, 0, 0, 3, 6}, csw[64];
    CHECK_EQ(host_out(cbw, 31), USB_WIRE_TAKEN);
    CHECK(host_in(csw) == 13 && csw[4] == 9 && csw[12] == 1);
    CHECK_SENSE(5, 0x25, 0);
    /* REQUEST SENSE the way Windows sends it: 12 bytes of command. */
    CHECK_ANSWER(IN(18, 3, 0, 0, 0, 18, 0, 0, 0, 0, 0, 0, 0), 0, 0);
    CHECK_ANSWER(IN(18, 3, 1, 0, 0, 18, 0), 1, 18);
    CHECK_SENSE(5, 0x24, 0);
    /* Any other command ends what was to be told. */
    DO(0x55, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    DO(0, 0, 0, 0, 0, 0);
    CHECK_SENSE(0, 0, 0);
    host_close();
}

static void limits(void)
{
    static const struct {
        uint64_t sectors;
        uint32_t lba;
        uint16_t count;
        bool fits;
    } cases[] = {
        {200, 199, 1, true},   {200, 198, 2, true},   {200, 200, 0, true},
        {200, 200, 1, false},  {200, 199, 2, false},  {200, 201, 0, false},
        {200, 0, 201, false},  {200, 0, 65535, false}, {200, 0xffffffff, 1, false},
        {200, 0xffffffff, 65535, false}, {200, 0x01000000, 1, false},
        {1ULL << 32, 0xffffffff, 1, true}, {1ULL << 32, 0xffffffff, 2, false},
        {1ULL << 32, 0xffffff80, 128, true}, {1ULL << 32, 0xffffff80, 129, false},
        {(1ULL << 32) - 1, 0xffffffff, 1, false}, {(1ULL << 32) - 1, 0xfffffffe, 1, true},
        {1, 0, 1, true}, {1, 1, 1, false}, {1, 0, 2, false},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        uint32_t lba = cases[i].lba;
        unsigned count = cases[i].count;
        uint64_t sectors = cases[i].sectors;
        disk_fill(sectors, sectors > 200 ? sectors - DISK_BLOCKS : 0, 0);
        host_open(2);
        /* The wrapper asks for one block at most, so that a slip shows. */
        unsigned size = cases[i].fits ? count * MSC_BLOCK : MSC_BLOCK;
        if (size > sizeof data)
            size = MSC_BLOCK;
        unsigned status = cases[i].fits ? size < count * MSC_BLOCK ? 2 : 0 : 1;
        for (unsigned op = 0; op < 4; ++op) {
            static const uint8_t ops[] = {0x28, 0x2a, 0x2f, 0x35};
            uint8_t cdb[10] = {ops[op], 0, lba >> 24, lba >> 16, lba >> 8, lba, 0,
                               count >> 8, count};
            unsigned begun = disk.begun, want = op < 2 ? status : !cases[i].fits;
            answer_t a = host_command(cdb, 10, op != 1, op < 2 ? size : 0, op == 1 ? other : data);
            CHECK_EQ(a.status, want);
            if (want)
                CHECK_EQ(disk.begun, begun);
            if (want == 1)
                CHECK_SENSE(5, 0x21, 0);
        }
        CHECK_ANSWER(IN(8, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0), 0, 0);
        uint32_t last = cases[i].sectors - 1;
        CHECK(data[0] == last >> 24 && data[1] == (uint8_t)(last >> 16) &&
              data[2] == (uint8_t)(last >> 8) && data[3] == (uint8_t)last);
        host_close();
    }
}

/* What the drivers send, in this order. The parts come from the sources of
 * Linux and macOS and from Microsoft's sample drivers, see ../usb/README.md. */
static void mount_and_use(void)
{
    CHECK_ANSWER(host_blocks(false, 0, 1, data), 0, 0);
    CHECK_ANSWER(host_blocks(false, 0, 8, data), 0, 0);
    CHECK_ANSWER(host_blocks(false, 199, 1, data), 0, 0);
    pattern(other, sizeof other, 77);
    CHECK_ANSWER(host_blocks(true, 40, 64, other), 0, 0);
    CHECK_ANSWER(host_blocks(false, 40, 64, data), 0, 0);
    CHECK(!memcmp(data, other, 64 * MSC_BLOCK));
    CHECK_ANSWER(host_blocks(true, 1, 1, other), 0, 0);
}

static void ejected(bool polls)
{
    idle(1);
    CHECK(msc_view().ejected && !msc_view().prevented);
    for (unsigned i = 0; polls && i < 3; ++i) {
        CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 1, 0);
        CHECK_SENSE(2, 0x3a, 0);
        CHECK_SENSE(2, 0x3a, 0);
    }
    unsigned begun = disk.begun;
    CHECK_ANSWER(host_blocks(false, 0, 1, data), 1, 512);
    CHECK_ANSWER(host_blocks(true, 0, 1, other), 1, 512);
    CHECK_ANSWER(IN(8, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0), 1, 8);
    CHECK_ANSWER(DO(0x1b, 0, 0, 0, 3, 0), 1, 0);
    CHECK_ANSWER(DO(0x1e, 0, 0, 0, 1, 0), 1, 0);
    CHECK_ANSWER(DO(0x1b, 0, 0, 0, 2, 0), 0, 0);
    CHECK_ANSWER(IN(36, 0x12, 0, 0, 0, 36, 0), 0, 0);
    CHECK_EQ(disk.begun, begun);
    host_configure(); /* The disk does not come back with a bus reset. */
    CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 1, 0);
}

static void linux_kernel(void)
{
    uint8_t lun;
    CHECK(host_control(0xa1, 0xfe, 0, 0, 1, &lun) == 1 && !lun);
    CHECK_ANSWER(IN(36, 0x12, 0, 0, 0, 36, 0), 0, 0);
    CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 0, 0);
    CHECK_ANSWER(IN(8, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0), 0, 0);
    CHECK_ANSWER(IN(192, 0x1a, 0, 0x3f, 0, 192, 0), 0, 168);
    CHECK_ANSWER(IN(192, 0x1a, 0, 0x3f, 0, 192, 0), 0, 168);
    CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 0, 0);
    CHECK_ANSWER(DO(0x1e, 0, 0, 0, 1, 0), 0, 0);
    CHECK(msc_view().prevented);
    mount_and_use();
    CHECK_ANSWER(DO(0x1b, 0, 0, 0, 2, 0), 1, 0); /* mounted */
    CHECK_SENSE(5, 0x53, 2);
    CHECK_ANSWER(DO(0x1e, 0, 0, 0, 0, 0), 0, 0);
    CHECK_ANSWER(DO(0x1b, 0, 0, 0, 2, 0), 0, 0);
}

static void macos(void)
{
    uint8_t lun;
    CHECK(host_control(0xa1, 0xfe, 0, 0, 1, &lun) == 1 && !lun);
    CHECK_ANSWER(IN(36, 0x12, 0, 0, 0, 36, 0), 0, 0);
    CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 0, 0);
    CHECK_SENSE(0, 0, 0);
    CHECK_ANSWER(DO(0x1e, 0, 0, 0, 1, 0), 0, 0);
    CHECK_ANSWER(IN(8, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0), 0, 0);
    CHECK_SENSE(0, 0, 0);
    CHECK_ANSWER(IN(8, 0x1a, 0, 0x3f, 0, 8, 0), 0, 0);
    CHECK(!(data[2] & 0x80));
    mount_and_use();
    CHECK_ANSWER(DO(0x35, 0, 0, 0, 0, 0, 0, 0, 0, 0), 0, 0);
    CHECK_ANSWER(DO(0x1e, 0, 0, 0, 0, 0), 0, 0);
    CHECK_ANSWER(DO(0x1b, 0, 0, 0, 2, 0), 0, 0);
}

static void windows(void)
{
    uint8_t lun;
    CHECK(host_control(0xa1, 0xfe, 0, 0, 1, &lun) == 1 && !lun);
    CHECK_ANSWER(IN(36, 0x12, 0, 0, 0, 36, 0), 0, 0);
    CHECK_ANSWER(IN(255, 0x12, 1, 0, 0, 255, 0), 0, 248);
    CHECK_ANSWER(IN(255, 0x12, 1, 0x80, 0, 255, 0), 0, 235);
    CHECK_ANSWER(IN(252, 0x23, 0, 0, 0, 0, 0, 0, 0, 252, 0), 0, 240);
    CHECK_ANSWER(IN(8, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0), 0, 0);
    CHECK_ANSWER(IN(192, 0x1a, 0, 0x1c, 0, 192, 0), 1, 192);
    CHECK_ANSWER(IN(18, 3, 0, 0, 0, 18, 0, 0, 0, 0, 0, 0, 0), 0, 0);
    CHECK_EQ(data[2] << 8 | data[12], 0x524);
    CHECK_ANSWER(IN(192, 0x1a, 0, 0x3f, 0, 192, 0), 0, 168);
    CHECK_ANSWER(IN(192, 0x1a, 0, 8, 0, 192, 0), 0, 168);
    CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 0, 0);
    mount_and_use();
    CHECK_ANSWER(DO(0x2f, 0, 0, 0, 0, 40, 0, 0, 64, 0), 0, 0);
    CHECK_ANSWER(DO(0x1e, 0, 0, 0, 1, 0), 0, 0);
    CHECK_ANSWER(DO(0x1e, 0, 0, 0, 0, 0), 0, 0);
    CHECK_ANSWER(DO(0x1b, 0, 0, 0, 2, 0), 0, 0);
}

static void systems(void)
{
    static void (*const system[])(void) = {linux_kernel, macos, windows};
    for (unsigned i = 0; i < 3 * sizeof buffers / sizeof *buffers; ++i) {
        disk_fill(200, 0, i % 5);
        host_open(buffers[i / 3]);
        CHECK(!msc_view().commands && !msc_view().read && !msc_view().ejected);
        system[i % 3]();
        CHECK(msc_view().read == 74 && msc_view().written == 65);
        CHECK(disk.written == 65 && !msc_view().reading && !msc_view().writing);
        ejected(i % 2);
        host_close();
    }
}

/* What the caller sees, and that an eject counts only once it is answered. */
static void view(void)
{
    uint8_t packet[64];
    uint8_t cbw[31] = {'U', 'S', 'B', 'C', 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6, 0x1b, 0, 0, 0, 2};
    disk_fill(200, 0, 3);
    host_open(1);
    CHECK_EQ(host_out(cbw, 31), USB_WIRE_TAKEN);
    idle(5);
    CHECK(!msc_view().ejected);
    CHECK_EQ(host_in(packet), 13);
    CHECK(!msc_view().ejected);
    idle(1);
    CHECK(msc_view().ejected);
    host_close();

    host_open(1);
    CHECK_EQ(host_out(cbw, 31), USB_WIRE_TAKEN);
    idle(5);
    host_configure(); /* never answered, so never ejected */
    CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 0, 0);
    CHECK(!msc_view().ejected);

    CHECK_ANSWER(DO(0x1e, 0, 0, 0, 1, 0), 0, 0);
    host_configure();
    CHECK(!msc_view().prevented);

    uint32_t now = host.now;
    usb_model_event(1u << 11);
    host_pass();
    usb_model_event(1u << 11);
    idle(3);
    CHECK(msc_view().suspended && msc_view().since == now);
    usb_model_event(1u << 31);
    host_pass();
    CHECK(!msc_view().suspended);

    uint8_t write[31] = {'U', 'S', 'B', 'C', 1, 0, 0, 0, 0, 4, 0, 0, 0, 0, 10,
                         0x2a, 0, 0, 0, 0, 5, 0, 0, 2};
    pattern(other, 1024, 3);
    CHECK_EQ(host_out(write, 31), USB_WIRE_TAKEN);
    host.first = 5;
    host.count = 2;
    host.data = other;
    for (unsigned i = 0; i < 8; ++i) {
        CHECK_EQ(host_out(other + 64 * i, 64), USB_WIRE_TAKEN);
        host.sent += 64;
        CHECK(!i || msc_view().writing);
    }
    CHECK_EQ(msc_view().written, 0);
    idle(5);
    CHECK_EQ(msc_view().written, 1);
    CHECK(msc_view().writing);
    host_close();
}

static bool cut_reset(void)
{
    usb_model_event(1u << 12);
    return true;
}

static bool cut_giving_up(void)
{
    return true;
}

static bool cut_finish(void)
{
    msc_finish();
    return true;
}

static bool cut_sleep(void)
{
    unsigned begun = disk.begun, written = disk.written;
    usb_model_event(1u << 11);
    for (unsigned i = 0; i < 40; ++i)
        CHECK(msc_step(host.now++));
    CHECK(msc_view().suspended);
    /* What was sent whole may still go to the card. */
    CHECK(disk.begun - begun < 9 && disk.written - written < 9);
    usb_model_event(1u << 31);
    return false;
}

static bool cut_clear_in(void)
{
    host_clear(true);
    return false;
}

static bool cut_clear_out(void)
{
    host_clear(false);
    return false;
}

static bool cut_halt_in(void)
{
    CHECK_EQ(host_control(2, 3, 0, 0x82, 0, NULL), 0);
    return false;
}

static answer_t scenario(unsigned which)
{
    switch (which) {
    case 0: return host_blocks(true, disk.base + 30, 3, other);
    case 1: return host_blocks(false, disk.base + 30, 3, data);
    case 2:
        return host_command((uint8_t[]){0x2a, 0, 0, 0, 0, 30, 0, 0, 2, 0}, 10, false, 1700, other);
    case 3: return IN(1600, 0x28, 0, 0, 0, 0, 30, 0, 0, 2, 0);
    case 4: return DO(0x2f, 0, 0, 0, 0, 30, 0, 0, 3, 0);
    case 5: return IN(200, 0x12, 0, 0, 0, 200, 0);
    case 6: return host_blocks(true, disk.base + 199, 2, other);
    default: return DO(0x1b, 0, 0, 0, 2, 0);
    }
}

/* Each block is still what it was or is what was sent, from the first on. */
static unsigned whole(const uint8_t *before)
{
    unsigned fresh = 0;
    bool old = false;
    for (unsigned i = 0; i < 4; ++i) {
        const uint8_t *now = disk.bytes[30 + i];
        bool is_new = i < 3 && !memcmp(now, other + i * MSC_BLOCK, MSC_BLOCK);
        CHECK(is_new || !memcmp(now, before + i * MSC_BLOCK, MSC_BLOCK));
        CHECK(!(is_new && old));
        old |= !is_new;
        fresh += is_new;
    }
    return fresh;
}

static unsigned cuts(void)
{
    static bool (*const kinds[])(void) = {cut_reset, cut_giving_up, cut_finish, cut_sleep,
                                          cut_clear_in, cut_clear_out, cut_halt_in};
    enum { KINDS = sizeof kinds / sizeof *kinds, SCENARIOS = 8 };
    static uint8_t before[4 * MSC_BLOCK];
    unsigned total = 0;
    for (unsigned n = 0; n < 3; ++n)
        for (unsigned delay = 0; delay < 5; delay += 2)
            for (unsigned which = 0; which < SCENARIOS; ++which)
                for (unsigned kind = 0; kind < KINDS; ++kind)
                    for (unsigned at = 1;; ++at) {
                        /* Who clears the stall after short data unseen, takes
                         * the CSW for data. No system does. */
                        if (kind == 4 && (which == 3 || which == 5))
                            break;
                        disk_fill(200, 0, delay);
                        memcpy(before, disk.bytes[30], sizeof before);
                        host_open(buffers[n]);
                        pattern(other, 4 * MSC_BLOCK, at);
                        host.cut = kinds[kind];
                        host.cut_at = at;
                        answer_t a = scenario(which);
                        bool over = host.cut_at != 0;
                        host.cut_at = 0;
                        ++total;
                        unsigned fresh = whole(before);
                        if (which == 0 && a.end == HOST_ENDED && !a.status)
                            CHECK_EQ(fresh, 3);
                        if (which == 2 && a.end == HOST_ENDED && !a.status)
                            CHECK_EQ(fresh, 2);
                        if (which != 0 && which != 2)
                            CHECK_EQ(fresh, 0);
                        if (kind == 3 || kind == 5) { /* Nothing gets lost here. */
                            CHECK_EQ(a.end, HOST_ENDED);
                            CHECK_EQ(a.status, which == 6);
                        }
                        if (kind == 2 && !over) {
                            /* The block in hand and not one more. */
                            unsigned begun = disk.begun;
                            for (unsigned i = 0; i < delay + 2; ++i) {
                                CHECK_EQ(msc_rested(), !disk.busy);
                                idle(1);
                            }
                            CHECK(msc_rested() && !disk.busy && disk.begun == begun);
                            unsigned steps = disk.steps;
                            idle(delay + 2);
                            CHECK_EQ(disk.steps, steps);
                            CHECK_EQ(usb_model_wire_out(&host.wire, other, 31) == USB_WIRE_TAKEN &&
                                     (idle(3), msc_view().commands > 1), 0);
                            host_configure(); /* also with a bus reset meanwhile */
                            idle(2);
                            CHECK(msc_rested() && disk.steps == steps);
                            host_close();
                            host_open(buffers[n]);
                        } else if (kind == 0 && !over) {
                            host_configure();
                        } else if (a.end != HOST_ENDED) {
                            host_recover();
                        }
                        whole(before);
                        idle(1);
                        if (msc_view().ejected) {
                            CHECK_EQ(which, 7);
                            CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 1, 0);
                        } else {
                            works();
                            CHECK(which != 7 || a.end != HOST_ENDED);
                        }
                        host_close();
                        if (over)
                            break;
                    }
    return total;
}

/* The card refuses or disappears, at each step it takes. */
static unsigned card_fails(void)
{
    static uint8_t before[4 * MSC_BLOCK];
    unsigned total = 0;
    for (unsigned n = 0; n < 4; ++n)
        for (unsigned delay = 0; delay < 4; delay += 3)
            for (unsigned which = 0; which < 5; ++which)
                for (unsigned gone = 0; gone < 2; ++gone)
                    for (unsigned at = 1;; ++at) {
                        disk_fill(200, 0, delay);
                        memcpy(before, disk.bytes[30], sizeof before);
                        host_open(buffers[n]);
                        pattern(other, 4 * MSC_BLOCK, at);
                        *(gone ? &disk.gone_at : &disk.error_at) = at;
                        answer_t a = scenario(which);
                        ++total;
                        CHECK_EQ(a.end, HOST_ENDED);
                        bool hit = disk.steps >= at;
                        unsigned block = (at - 1) / (delay + 1);
                        CHECK_EQ(a.status, hit);
                        if (hit && (which == 0 || which == 2)) {
                            CHECK_EQ(whole(before), block);
                            CHECK_EQ(a.residue, (which ? 1700 : 1536) - block * 512);
                        } else if (hit && (which == 1 || which == 3)) {
                            CHECK(a.moved == block * 512 && a.stalled);
                        }
                        CHECK_EQ(msc_view().gone, hit && gone);
                        disk.error_at = disk.gone_at = 0;
                        if (hit && gone) {
                            CHECK_SENSE(2, 0x3a, 0);
                            CHECK_ANSWER(host_blocks(true, 1, 1, other), 1, 512);
                            CHECK_SENSE(2, 0x3a, 0);
                            CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 1, 0);
                        } else {
                            if (hit) {
                                CHECK_SENSE(3, which == 0 || which == 2 ? 0x0c : 0x11, 0);
                                CHECK(data[0] == 0xf0 && !data[3] && !data[4] && !data[5]);
                                CHECK_EQ(data[6], 30 + block);
                            }
                            works();
                        }
                        host_close();
                        if (!hit)
                            break;
                    }
    /* Gone while a block of a dropped command was in hand. */
    disk_fill(200, 0, 40);
    host_open(2);
    host.cut = cut_reset;
    host.cut_at = 26;
    CHECK_EQ(host_blocks(true, 30, 3, other).end, HOST_CUT);
    CHECK(disk.busy);
    disk.gone_at = disk.steps + 25;
    host_configure();
    CHECK(disk.busy);
    CHECK_ANSWER(host_blocks(true, 40, 2, other), 1, 1024);
    CHECK_SENSE(2, 0x3a, 0);
    host_close();
    return total;
}

/* A block of a dropped command is still in the buffer when the next WRITE,
 * READ or SYNCHRONIZE CACHE comes. */
static void overtaken(void)
{
    for (unsigned n = 0; n < 3; ++n)
        for (unsigned second = 0; second < 3; ++second) {
            disk_fill(200, 0, 40);
            host_open(buffers[n]);
            pattern(other, 1024, 9);
            host.cut = cut_giving_up;
            host.cut_at = 26;
            CHECK_EQ(host_blocks(true, 30, 2, other).end, HOST_CUT);
            CHECK(disk.busy);
            host_recover();
            CHECK(disk.busy);
            pattern(other + 4096, 1024, 10);
            if (second == 2) {
                CHECK_ANSWER(DO(0x35, 0, 0, 0, 0, 0, 0, 0, 0, 0), 0, 0);
                CHECK(!disk.busy && !memcmp(disk.bytes[30], other, 512));
            } else {
                CHECK_ANSWER(host_blocks(!second, 30, 2, second ? data : other + 4096), 0, 0);
                CHECK(!second || !memcmp(data, other, 512));
            }
            works();
            host_close();
        }
}

/* After msc_finish() no command is taken and nothing is answered, and the
 * drive cannot close before the card is at rest. Nothing goes out to a
 * computer that sleeps either. */
static void silence(void)
{
    uint8_t read[31] = {'U', 'S', 'B', 'C', 1, 0, 0, 0, 0, 4, 0, 0, 0x80, 0, 10,
                        0x28, 0, 0, 0, 0, 5, 0, 0, 2};
    uint8_t packet[64];
    disk_fill(200, 0, 3);
    host_open(2);
    idle(1);
    msc_finish();
    CHECK_EQ(usb_model_wire_out(&host.wire, read, 31), USB_WIRE_TAKEN);
    idle(20);
    CHECK(!msc_view().commands && !disk.begun);
    CHECK_EQ(usb_model_wire_in(&host.wire, packet), USB_WIRE_NAK);
    host_close();

    for (unsigned asleep = 0; asleep < 2; ++asleep) {
        host_open(2);
        CHECK_EQ(host_out(read, 31), USB_WIRE_TAKEN);
        idle(2);
        CHECK(disk.busy);
        if (asleep) {
            usb_model_event(1u << 11);
        } else {
            msc_finish();
            CHECK(!msc_rested() && !msc_close());
        }
        idle(20);
        CHECK(!disk.busy);
        CHECK_EQ(usb_model_wire_in(&host.wire, packet), USB_WIRE_NAK);
        if (asleep) {
            usb_model_event(1u << 31);
            CHECK_EQ(host_in(packet), 64);
            CHECK(!memcmp(packet, disk.bytes[5], 64));
        }
        host_close();
    }
}

/* Packets of the wrong size in the middle of a WRITE. */
static void torn_packets(void)
{
    static const uint8_t sizes[] = {0, 1, 63};
    uint8_t cbw[31] = {'U', 'S', 'B', 'C', 1, 0, 0, 0, 0, 6, 0, 0, 0, 0, 10,
                       0x2a, 0, 0, 0, 0, 30, 0, 0, 3};
    static uint8_t before[4 * MSC_BLOCK];
    uint8_t csw[64];
    for (unsigned at = 0; at < 24; ++at)
        for (unsigned i = 0; i < 3; ++i) {
            disk_fill(200, 0, i);
            memcpy(before, disk.bytes[30], sizeof before);
            host_open(1 + i);
            pattern(other, 4 * MSC_BLOCK, 4);
            CHECK_EQ(host_out(cbw, 31), USB_WIRE_TAKEN);
            host.first = 30;
            host.count = 3;
            host.data = other;
            for (unsigned k = 0; k < at; ++k) {
                CHECK_EQ(host_out(other + 64 * k, 64), USB_WIRE_TAKEN);
                host.sent += 64;
            }
            CHECK_EQ(host_out(other + 64 * at, sizes[i]), USB_WIRE_TAKEN);
            CHECK_EQ(host_in(csw), 13);
            CHECK_EQ(csw[12], 2);
            CHECK(whole(before) <= at / 8);
            CHECK_EQ((csw[8] | csw[9] << 8), 1536 - 512 * whole(before));
            host_recover();
            works();
            host_close();
        }
}

static uint32_t seed = 20260101;
static uint32_t any(uint32_t below)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed % below;
}

/* What should come of a command, told without looking at msc.c. */
typedef struct {
    bool error, out;
    uint32_t size;
    unsigned sense;
} plan_t;

static plan_t plan(const uint8_t *cdb)
{
    plan_t p = {0};
    uint32_t lba = (uint32_t)cdb[2] << 24 | cdb[3] << 16 | cdb[4] << 8 | cdb[5];
    unsigned count = cdb[7] << 8 | cdb[8];
    bool past = (uint64_t)lba + count > disk.sectors;
    switch (cdb[0]) {
    case 0x00: break;
    case 0x03: p.size = cdb[4] < 18 ? cdb[4] : 18; break;
    case 0x12: p.size = cdb[4] < 36 ? cdb[4] : 36; break;
    case 0x25: p.size = 8; break;
    case 0x1a: p.size = cdb[4] < 24 ? cdb[4] : 24; break;
    case 0x28: case 0x2a: p.size = count * MSC_BLOCK; p.out = cdb[0] == 0x2a;
        /* fall through */
    case 0x2f: case 0x35:
        if (past) {
            p.error = true;
            p.size = 0;
            p.sense = 0x52100;
        }
        break;
    default: p.error = true; p.sense = 0x52000;
    }
    return p;
}

static unsigned at_random(unsigned count)
{
    static uint8_t shadow[DISK_BLOCKS][MSC_BLOCK];
    static const uint8_t ops[] = {0x28, 0x2a, 0x28, 0x2a, 0x28, 0x2a, 0x00, 0x03, 0x12, 0x25,
                                  0x1a, 0x2f, 0x35, 0x42, 0xe7};
    unsigned good = 0, sense = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (i % 500 == 0) {
            if (i)
                host_close();
            disk_fill(200, 0, any(4));
            host_open(1 + any(HOST_SLOTS));
            memcpy(shadow, disk.bytes, sizeof shadow);
            sense = 0;
        }
        uint8_t cdb[16];
        for (unsigned k = 0; k < sizeof cdb; ++k)
            cdb[k] = any(256);
        cdb[0] = ops[any(sizeof ops)];
        cdb[1] = 0;
        if (cdb[0] >> 5 == 1) {
            uint32_t lba = any(40) ? any(204) : any(UINT32_MAX);
            unsigned blocks = any(30) ? any(9) : any(65536);
            for (unsigned k = 0; k < 4; ++k)
                cdb[2 + k] = lba >> (24 - 8 * k);
            cdb[7] = blocks >> 8;
            cdb[8] = blocks;
            if (cdb[0] == 0x25)
                memset(cdb + 2, 0, 7);
        } else if (cdb[0] == 0x12 || cdb[0] == 0x1a) {
            cdb[2] = cdb[0] == 0x12 ? 0 : 0x3f;
            cdb[3] = 0;
        }
        plan_t p = plan(cdb);
        bool in = any(12) ? !p.out : p.out;
        uint32_t length = p.size;
        switch (any(8)) {
        case 0: length += any(200); break;
        case 1: length -= any(200) < length ? any(200) % (length + 1) : 0; break;
        case 2: length = any(9) * 512; break;
        case 3: length = any(3000); break;
        }
        if (length > 12 * MSC_BLOCK)
            length = any(12 * MSC_BLOCK);
        for (unsigned k = 0; k < length; ++k)
            other[k] = any(256);
        unsigned steps = disk.steps;
        bool fault = !any(25), leave = !any(40);
        disk.error_at = fault ? steps + 1 + any(12) : 0;
        host.cut = any(2) ? cut_reset : cut_giving_up;
        host.cut_at = leave ? 1 + any(200) : 0;
        bool reset_cut = host.cut == cut_reset;
        answer_t a = host_command(cdb, cdb[0] >> 5 == 1 ? 10 : cdb[0] < 32 ? 6 : 16, in, length,
                                  in ? data : other);
        host.cut_at = 0;
        bool hit = fault && disk.steps >= disk.error_at;
        disk.error_at = 0;
        if (a.end == HOST_CUT) {
            if (reset_cut)
                host_configure();
            else
                host_recover();
            CHECK_ANSWER(DO(0, 0, 0, 0, 0, 0), 0, 0);
            sense = 0;
            idle(8);
        } else {
            CHECK_EQ(a.end, HOST_ENDED);
            unsigned status = p.error || hit ? 1 : 0;
            if (p.size && (p.size > length || in == p.out))
                status = 2;
            CHECK_EQ(a.status, status);
            if (!status) {
                CHECK_EQ(length - a.residue, p.size);
                ++good;
            }
            if (status == 1 && p.error)
                CHECK_EQ(a.residue, length);
            if (cdb[0] == 0x03 && !status && a.moved >= 14)
                CHECK_EQ(data[2] << 16 | data[12] << 8 | data[13], sense);
            sense = p.sense;
            if (hit)
                sense = cdb[0] == 0x2a ? 0x30c00 : 0x31100;
            if (status == 2)
                sense = 0;
        }
        /* Only blocks of this WRITE may differ, and only with what was sent. */
        uint32_t lba = (uint32_t)cdb[2] << 24 | cdb[3] << 16 | cdb[4] << 8 | cdb[5];
        for (unsigned k = 0; k < 200; ++k)
            if (memcmp(shadow[k], disk.bytes[k], MSC_BLOCK)) {
                CHECK(cdb[0] == 0x2a && !in && k >= lba &&
                      !memcmp(disk.bytes[k], other + (k - lba) * MSC_BLOCK, MSC_BLOCK));
                memcpy(shadow[k], disk.bytes[k], MSC_BLOCK);
            }
        if (test_failures) {
            printf("command %u: op %02x in %d length %u\n", i, cdb[0], in, (unsigned)length);
            break;
        }
    }
    host_close();
    return good;
}

/* Passes for 64 KB with a computer that never waits. One packet a pass is the
 * most the controller driver does. */
static void speed(void)
{
    static uint8_t big[128 * MSC_BLOCK];
    for (unsigned write = 0; write < 2; ++write)
        for (unsigned delay = 0; delay < 2; ++delay)
            for (unsigned n = 1; n < 4; ++n) {
                disk_fill(200, 0, delay * 3);
                host_open(n);
                host.passes = host.packets = 0;
                CHECK_ANSWER(host_blocks(write, 0, 128, big), 0, 0);
                CHECK_EQ(host.packets, 1024 + 2);
                CHECK(host.passes >= 1024);
                /* From two blocks on the card works while the packets move. */
                if (n > 1)
                    CHECK(host.passes < 1024 + 16);
                printf("%s 64 KB, %u blocks of buffer, card answers after %u passes: %u passes\n",
                       write ? "write" : "read ", n, delay * 3, host.passes);
                host_close();
            }
}

int main(void)
{
    wedge();
    descriptors();
    stale();
    refusals();
    thirteen();
    commands();
    limits();
    systems();
    view();
    overtaken();
    silence();
    torn_packets();
    if (test_failures)
        TEST_END();
    unsigned cut = cuts(), failed = card_fails(), good = at_random(25000);
    CHECK(good > 8000);
    printf("%u cuts, %u card failures, 25000 random commands (%u good)\n", cut, failed, good);
    speed();
    TEST_END();
}
