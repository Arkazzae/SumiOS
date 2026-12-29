/* The switch to a faster flash against a model of the two flash controllers,
 * the pads, the cache and the chip. The model fails the test on every step
 * that would be wrong on the board at that moment, so the order counts and
 * not only the end. flash.c runs on the same model, for a write and an erase
 * after each outcome. */
#include "test.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define S3_SPEED_MODEL
static unsigned wanted;
#define S3_FLASH_SPEED wanted
static uint32_t rd(uint32_t address);
static void wr(uint32_t address, uint32_t value);
static uint32_t fetch(const uint32_t *at);
static uint32_t count(void);
static void barrier(void) {}
#define MOVED
static unsigned moves, no_room;      /* the one that finds no room in RAM, from 1 */
enum { IMAGE = 0x260000 };      /* the most that a slot holds */
static uint32_t mapped_start[IMAGE / 4];
static const uint32_t *mapped_end;
#include "../flash_speed.c"
#include "../flash.c"

enum { SPI0 = 0x60003000, SPI1 = 0x60002000, FUNCTION_GPIO = 1 << 12, PULL = 1 << 8 };
enum { GOOD_ID = 0xC84017, QE = 2, CHIP = 0x3FCEF000, DATA = 0x3fc92000 };
enum { MISS_SLOW = 973, MISS_DIO = 486, MISS_QIO = 280, HIT = 6 };
enum way { GARBAGE, DIO_40, DIO_80, QIO_80 };

typedef struct {
    uint32_t at, value;
} reg_t;

static struct {
    reg_t reg[32];
    unsigned regs;
    uint32_t stuck;             /* a register that keeps its value */
    bool busy;                  /* the controller never ends */
    bool icache, dcache, kept;  /* on, on, and switching it off does not empty it */
    const uint32_t *line[64];   /* what the data cache holds */
    uint32_t held[64][8];
    unsigned lines;
    uint32_t now;
    unsigned writes, switches;
    unsigned misses, fast;      /* lines from the chip, and those at 80 MHz */
    int bad_miss;               /* the one that arrives with a wrong bit, or -1 */
    unsigned bad_word, bad_bit;
    bool slow_chip, bad_slow;   /* good for 40 MHz only, not even for that */
    bool bad_quad;              /* good for 80 MHz, but not with four lines */
    uint32_t stays;             /* a register that takes one write only */
    reg_t at_first[32];         /* the registers at the first use of the switch */
    uint32_t status;
    unsigned status_reads, programs, erases, reads;
    uint32_t store[8];          /* a line of the settings, at their offset 0x1000 */
} m;

static s3_flash_speed_t said;
static unsigned quad;                       /* why four lines were given up, for run() */

static uint32_t *reg(uint32_t at)
{
    for (unsigned i = 0; i < m.regs; ++i)
        if (m.reg[i].at == at)
            return &m.reg[i].value;
    printf("register %08x\n", (unsigned)at);
    CHECK(!"a register that the switch has no business with");
    static uint32_t nothing;
    return &nothing;
}

/* How a read of the caches goes over the wire now. */
static enum way wire(void)
{
    uint32_t ctrl = *reg(CTRL), clock = *reg(CLOCK);
    bool fast = clock == 1u << 31;
    if (!fast && clock != 0x10001)
        return GARBAGE;
    if ((ctrl & 0x2c0008) != 0x2c0008)      /* else a read might go on after a reset */
        return GARBAGE;
    unsigned dummy = *reg(USER1) & 63, command = *reg(USER2) & 0xffff;
    if (*reg(USER1) >> 26 != 23 || *reg(USER2) >> 28 != 7)
        return GARBAGE;
    if ((ctrl & 0x1906000) == 0x802000 && command == 0xBB && dummy == 3)
        return fast ? DIO_80 : DIO_40;
    bool pins = !(*reg(HD_IN) & 128) && !(*reg(WP_IN) & 128) &&
                (*reg(PAD_HD) & 0x7200) == 0x200 && (*reg(PAD_HD + 4) & 0x7200) == 0x200;
    if ((ctrl & 0x1906000) == 0x1002000 && command == 0xEB && dummy == 5 && pins && m.status & QE)
        return fast ? QIO_80 : GARBAGE;     /* QIO at 40 MHz is nothing we want */
    return GARBAGE;
}

static uint32_t rd(uint32_t address)
{
    if (address == FSM)
        return m.busy ? 4 : 0;
    return *reg(address);
}

static uint32_t before(uint32_t address)
{
    for (unsigned i = 0; i < m.regs; ++i)
        if (m.at_first[i].at == address)
            return m.at_first[i].value;
    return 0;
}

static void wr(uint32_t address, uint32_t value)
{
    CHECK(!m.icache && !m.dcache);          /* nobody reads flash meanwhile */
    CHECK((address >= SPI0 && address < SPI0 + 0x1000) || address == HD_IN || address == WP_IN ||
          (address >= PAD_HD && address < PAD_HD + 24));
    ++m.writes;
    if (address != m.stuck && !(address == m.stays && *reg(address) != before(address)))
        *reg(address) = value;
    /* The clock goes up when all else is ready and down before all else. */
    if (address != CLOCK && *reg(CLOCK) == 1u << 31)
        CHECK(!"changed at 80 MHz");
}

uint32_t disable_i(void)
{
    m.icache = false;
    ++m.switches;
    return 0;
}

uint32_t disable_d(void)
{
    m.dcache = false;
    if (!m.kept)
        m.lines = 0;
    return 0;
}

void enable_i(uint32_t autoload)
{
    CHECK_EQ(autoload, 0);
    /* The system's code comes from there next. */
    CHECK(wire() != GARBAGE);
    m.icache = true;
}

void enable_d(uint32_t autoload)
{
    CHECK_EQ(autoload, 0);
    m.dcache = true;
}

static uint32_t fetch(const uint32_t *at)
{
    CHECK(m.dcache);
    CHECK(!m.icache);
    const uint32_t *line = at;              /* whole lines are read in order */
    for (unsigned i = 0; i < m.lines; ++i)
        if (at >= m.line[i] && at < m.line[i] + 8) {
            m.now += HIT;
            return m.held[i][at - m.line[i]];
        }
    enum way way = wire();
    m.now += way == QIO_80 ? MISS_QIO : way == DIO_80 ? MISS_DIO : MISS_SLOW;
    unsigned n = m.lines++;
    if (n >= 64)
        exit(1);
    m.line[n] = line;
    memcpy(m.held[n], line, 32);
    ++m.misses;
    if (way == GARBAGE || (way != DIO_40 && m.slow_chip) || (way == QIO_80 && m.bad_quad))
        for (unsigned i = 0; i < 8; ++i)
            m.held[n][i] = m.held[n][i] >> 1 ^ 0x80000000u;
    if (way != DIO_40 && (int)m.fast++ == m.bad_miss)
        m.held[n][m.bad_word] ^= 1u << m.bad_bit;
    if (way == DIO_40 && m.bad_slow && m.misses > 40)
        m.held[n][7] ^= 1;
    return m.held[n][at - line];
}

static uint32_t count(void) { return ++m.now; }

/* SPI1: one line for all but the read, at 40 MHz, as the ROM set it up. */
static void by_call(void)
{
    CHECK(!m.icache && !m.dcache);
    CHECK_EQ(*reg(SPI1 + 8), 0xAC2008 | 0x8000);
    CHECK_EQ(*reg(SPI1 + 0x14), 0x10001);
}

void rom_flash_status(uint32_t *status, uint8_t command)
{
    by_call();
    CHECK_EQ(command, 0x35);                /* a read */
    ++m.status_reads;
    *status = m.status;
}

static uint32_t next;                       /* what the caller means to write */
int rom_read(uint32_t address, uint32_t *data, int32_t size);
int rom_write(uint32_t address, const uint32_t *data, int32_t size);
int rom_erase_sector(uint32_t sector);
int rom_read(uint32_t address, uint32_t *data, int32_t size)
{
    (void)data;
    by_call();
    CHECK_EQ(address, 0x11000);
    CHECK_EQ(size, 32);
    ++m.reads;
    return 0;
}

int rom_write(uint32_t address, const uint32_t *data, int32_t size)
{
    (void)data;
    by_call();
    CHECK_EQ(address, 0x11000);
    CHECK_EQ(size, 32);
    ++m.programs;
    for (unsigned i = 0; i < 8; ++i)
        m.store[i] &= next + i;
    return 0;
}

int rom_erase_sector(uint32_t sector)
{
    by_call();
    CHECK_EQ(sector, 0x11);
    ++m.erases;
    memset(m.store, 0xff, sizeof m.store);
    return 0;
}

/* The board runs a copy. That it may is ramcheck.py's to say. */
static bool switch_moved(trial_t *t)
{
    if (++moves == no_room)
        return false;
    /* Each try starts from what the start found. */
    if (moves == 1)
        memcpy(m.at_first, m.reg, sizeof m.reg);
    CHECK(!memcmp(m.at_first, m.reg, sizeof m.reg));
    s3_flash_speed_switch(t);
    return true;
}

static void begin(unsigned want)
{
    memset(&m, 0, sizeof m);
    memset(&said, 0, sizeof said);
    wanted = want;
    static const reg_t reset[] = {
        {CTRL, 0xAC2008}, {CLOCK, 0x10001}, {USER1, 23u << 26 | 3}, {USER2, 7u << 28 | 0xBB},
        {CORE_CLOCK, 0}, {FUSE_TYPE, 0}, {FUSE_PADS, 0x1234}, {FUSE_PADS + 4, 0}, {ROM_CHIP, CHIP}, {CHIP, GOOD_ID},
        {HD_IN, 128 | 0x3c}, {WP_IN, 128 | 0x3c},
        {PAD_HD, 2 << 10 | FUNCTION_GPIO | PULL}, {PAD_HD + 4, 2 << 10 | FUNCTION_GPIO | PULL},
        {PAD_HD + 8, 2 << 10}, {PAD_HD + 12, 2 << 10}, {PAD_HD + 16, 2 << 10 | 1 << 9}, {PAD_HD + 20, 2 << 10 | 1 << 9},
        {SPI1 + 8, 0xAC2008 | 0x8000}, {SPI1 + 0x14, 0x10001},
    };
    memcpy(m.reg, reset, sizeof reset);
    m.regs = sizeof reset / sizeof reset[0];
    m.icache = m.dcache = true;
    m.bad_miss = -1;
    m.status = QE;
    moves = no_room = quad = 0;
}

/* Runs it and holds what must be so after every outcome. */
static void run(unsigned mhz, unsigned setting, unsigned why)
{
    reg_t before[32];
    memcpy(before, m.reg, sizeof before);
    s3_flash_speed_start(&said, mhz);
    CHECK_EQ(said.setting, setting);
    CHECK_EQ(said.why, why);
    CHECK_EQ(said.quad, quad);
    CHECK_EQ(said.wanted, wanted);
    uint32_t mode[3], chip[3];
    s3_flash_speed_report(&said, mode, chip);
    CHECK_EQ(mode[0], wanted << 24 | (uint32_t)said.status << 16 | quad << 12 | why << 8 | setting);
    CHECK(m.icache && m.dcache);
    CHECK_EQ(m.lines, 0);                   /* nothing of the trial stays behind */
    if (why != S3_SPEED_KEPT)
        CHECK_EQ(setting, S3_FLASH_AS_FOUND);
    if (setting == S3_FLASH_AS_FOUND)
        CHECK(!memcmp(before, m.reg, sizeof before));
    else
        CHECK_EQ(wire(), setting == S3_FLASH_QIO_80 ? QIO_80 : DIO_80);
    unsigned misses = m.misses;
    /* The way of the settings, the store, the updates: by calls. */
    void *data = (void *)(uintptr_t)DATA;
    memset(m.store, 0, sizeof m.store);
    CHECK(s3_flash_erase(S3_SECTOR));
    next = 0x12345670;
    CHECK(s3_flash_program(S3_SECTOR, data, 32));
    CHECK(s3_flash_read(S3_SECTOR, data, 32));
    CHECK_EQ(m.erases * 100 + m.programs * 10 + m.reads, 111);
    /* And the caches see it, at whatever setting there is now. */
    m.bad_miss = -1;
    m.bad_slow = false;
    if (!m.slow_chip || setting == S3_FLASH_AS_FOUND) {
        disable_i();
        m.dcache = true;
        for (unsigned i = 0; i < 8; ++i)
            CHECK_EQ(fetch(m.store + i), 0x12345670 + i);
        enable_i(0);
    }
    m.misses = misses;
}

static unsigned lines(void)
{
    trial_t t;
    choose(&t, mapped_start, (unsigned)((uintptr_t)mapped_end - (uintptr_t)mapped_start));
    return t.lines;
}

static void test_settings(void)
{
    static const unsigned cost[] = {MISS_SLOW, MISS_DIO, MISS_QIO};
    for (unsigned want = 0; want < 3; ++want) {
        begin(want);
        run(240, want, S3_SPEED_KEPT);
        CHECK_EQ(m.misses, lines() * (want ? 2 + ROUNDS : 2));
        CHECK_EQ(m.fast, (want ? lines() * ROUNDS + 1 : 0));    /* one is the read behind it */
        CHECK_EQ(said.slow, MISS_SLOW + 7 * HIT);
        CHECK_EQ(said.fast, cost[want] + 7 * HIT);
        CHECK_EQ(said.id, GOOD_ID);
        CHECK_EQ(said.status, QE);
        CHECK(said.cycles > m.misses * cost[want]);
        CHECK_EQ(m.status_reads, 1);
        uint32_t mode[3], chip[3];
        s3_flash_speed_report(&said, mode, chip);
        CHECK_EQ(mode[0], want << 24 | QE << 16 | want);
        CHECK_EQ(mode[1], want == 2 ? 0x012C2008 : 0x00AC2008);
        CHECK_EQ(mode[2], want ? 1u << 31 : 0x10001);
        CHECK_EQ(chip[0], GOOD_ID);
        CHECK_EQ(chip[1], (MISS_SLOW + 7 * HIT) << 16 | (cost[want] + 7 * HIT));
        CHECK_EQ(chip[2], said.cycles);
    }
    /* The drive of the reference, and the pulls as they were. */
    begin(2);
    run(80, S3_FLASH_QIO_80, S3_SPEED_KEPT);
    CHECK_EQ(*reg(PAD_HD), 1 << 10 | 1 << 9 | PULL);
    CHECK_EQ(*reg(PAD_HD + 4), 1 << 10 | 1 << 9 | PULL);
    CHECK_EQ(*reg(PAD_CS), 1 << 10);
    CHECK_EQ(*reg(PAD_HD + 20), 1 << 10 | 1 << 9);
    CHECK_EQ(*reg(HD_IN), 0x3c);
    begin(1);
    run(160, S3_FLASH_DIO_80, S3_SPEED_KEPT);
    CHECK_EQ(*reg(PAD_HD), 2 << 10 | FUNCTION_GPIO | PULL);
    CHECK_EQ(*reg(HD_IN), 128 | 0x3c);
    CHECK_EQ(*reg(PAD_HD + 12), 1 << 10);
}

/* One wrong bit anywhere takes all of it back. */
static void test_check(void)
{
    unsigned n = lines(), last = n * ROUNDS - 1;
    const unsigned at[] = {0, 1, n - 1, n, last / 2, last - 1, last};
    for (unsigned want = 1; want < 3; ++want)
        for (unsigned i = 0; i < sizeof at / sizeof at[0]; ++i)
            for (unsigned word = 0; word < 8; ++word) {
                begin(want);
                m.bad_miss = (int)at[i];
                m.bad_word = word;
                m.bad_bit = (at[i] * 7 + word * 5) % 32;
                /* It ends with the round that saw it. */
                unsigned misses = n * (2 + at[i] / n + 1);
                if (want == S3_FLASH_QIO_80) {      /* and two lines get their turn, all of it */
                    quad = S3_SPEED_DIFFERS;
                    run(240, S3_FLASH_DIO_80, S3_SPEED_KEPT);
                    CHECK_EQ(m.misses, misses + n * (2 + ROUNDS));
                } else {
                    run(240, S3_FLASH_AS_FOUND, S3_SPEED_DIFFERS);
                    CHECK_EQ(m.misses, misses);
                }
            }
    begin(2);
    m.bad_quad = true;
    quad = S3_SPEED_DIFFERS;
    run(240, S3_FLASH_DIO_80, S3_SPEED_KEPT);
    CHECK_EQ(moves, 3);                     /* the status, four lines, two */
    CHECK_EQ(said.fast, MISS_DIO + 7 * HIT);
    /* Both fail. */
    begin(2);
    m.slow_chip = true;
    quad = S3_SPEED_DIFFERS;
    run(240, S3_FLASH_AS_FOUND, S3_SPEED_DIFFERS);
    CHECK_EQ(moves, 3);
    CHECK_EQ(m.misses, n * 6);
    begin(1);
    m.slow_chip = true;
    run(240, S3_FLASH_AS_FOUND, S3_SPEED_DIFFERS);
    CHECK_EQ(moves, 2);
    /* Unsure already before: nothing is tried. */
    begin(2);
    m.bad_slow = true;
    run(240, S3_FLASH_AS_FOUND, S3_SPEED_UNSURE);
    CHECK_EQ(m.writes, 0);
    CHECK_EQ(moves, 2);
    /* A cache that answers by itself proves nothing. */
    begin(2);
    m.kept = true;
    wanted = 2;
    s3_flash_speed_start(&said, 240);
    CHECK_EQ(said.why, S3_SPEED_NOT_READ);
    CHECK_EQ(said.quad, S3_SPEED_NOT_READ);
    CHECK_EQ(said.setting, S3_FLASH_AS_FOUND);
    CHECK_EQ(wire(), DIO_40);
}

/* Four lines only where the chip has them on, two at 80 MHz all the same. */
static void test_chips(void)
{
    static const struct { uint32_t id, status; unsigned setting; } chips[] = {
        {0xC84017, 0x02, 2}, {0xC84017, 0x42, 2}, {0xC86017, 0x02, 2}, {0xEF4017, 0x02, 2}, {0x204017, 0x02, 2},
        {0x684017, 0x02, 2}, {0xCD6017, 0x02, 2},
        {0xC84017, 0x00, 1}, {0xC84017, 0xfd, 1}, {0xC84017, 0xff, 1},      /* not on, or no answer */
        {0xC22017, 0x02, 1}, {0x9D4017, 0x02, 1}, {0xA14017, 0x02, 1},      /* elsewhere, or no EBh */
        {0x203817, 0x02, 1}, {0x204117, 0x02, 1}, {0x000000, 0x02, 1}, {0xFFFFFF, 0x02, 1}, {0x124017, 0x02, 1},
    };
    for (unsigned i = 0; i < sizeof chips / sizeof chips[0]; ++i) {
        begin(2);
        *reg(CHIP) = chips[i].id;
        m.status = chips[i].status;
        run(240, chips[i].setting, S3_SPEED_KEPT);
        CHECK_EQ(said.id, chips[i].id);
        CHECK_EQ(said.status, chips[i].status);
    }
    /* The ROM's note of the chip is not where it should be. */
    static const uint32_t nowhere[] = {0, 0x3FCF0000, 0x3FCDFFFC, 0x3FCEF001, 0xFFFFFFFF};
    for (unsigned i = 0; i < sizeof nowhere / sizeof nowhere[0]; ++i) {
        begin(2);
        *reg(ROM_CHIP) = nowhere[i];
        run(240, S3_FLASH_DIO_80, S3_SPEED_KEPT);
        CHECK_EQ(said.id, 0);
    }
}

static void test_left_alone(void)
{
    static const struct { uint32_t at, value; unsigned mhz, why; } cases[] = {
        {CORE_CLOCK, 0, 40, S3_SPEED_CLOCK}, {CORE_CLOCK, 0, 0, S3_SPEED_CLOCK},
        {CORE_CLOCK, 1, 240, S3_SPEED_CLOCK}, {CORE_CLOCK, 2, 240, S3_SPEED_CLOCK},
        {FUSE_TYPE, 1 << 9, 240, S3_SPEED_PADS}, {FUSE_PADS, 1 << 16, 240, S3_SPEED_PADS},
        {FUSE_PADS + 4, 1 << 19, 240, S3_SPEED_PADS}, {FUSE_PADS + 4, 1, 240, S3_SPEED_PADS},
        {CTRL, 0x012C2008, 240, S3_SPEED_FOUND}, {CTRL, 0x00AC2000, 240, S3_SPEED_FOUND},
        {CTRL, 0x002C2008, 240, S3_SPEED_FOUND}, {CTRL, 0x00A42008, 240, S3_SPEED_FOUND},
        {CLOCK, 0x80000000, 240, S3_SPEED_FOUND}, {CLOCK, 0x00030003, 240, S3_SPEED_FOUND},
        {USER1, 23u << 26 | 7, 240, S3_SPEED_FOUND}, {USER2, 7u << 28 | 0x3B, 240, S3_SPEED_FOUND},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        begin(2);
        *reg(cases[i].at) = cases[i].value;
        s3_flash_speed_start(&said, cases[i].mhz);
        CHECK_EQ(said.why, cases[i].why);
        CHECK_EQ(said.setting, S3_FLASH_AS_FOUND);
        CHECK_EQ(m.writes + m.switches + m.misses, 0);
    }
    /* No room for the copy, for the first use of it or the second. */
    for (unsigned i = 1; i <= 2; ++i) {
        begin(2);
        no_room = i;
        run(240, S3_FLASH_AS_FOUND, S3_SPEED_NOT_MOVED);
        CHECK_EQ(m.writes + m.misses, 0);
        CHECK_EQ(m.status_reads, i - 1);
    }
    begin(2);                               /* nor for the second try */
    m.bad_quad = true;
    no_room = 3;
    quad = S3_SPEED_DIFFERS;
    run(240, S3_FLASH_AS_FOUND, S3_SPEED_NOT_MOVED);
    /* The other bits of the fuse words are not ours to judge. */
    begin(2);
    *reg(FUSE_PADS) = 0xffff;
    *reg(FUSE_PADS + 4) = 0xfff00000;
    *reg(FUSE_TYPE) = ~(1u << 9);
    run(240, S3_FLASH_QIO_80, S3_SPEED_KEPT);
}

static void test_registers_that_do_not_hold(void)
{
    static const uint32_t at[] = {CTRL, CLOCK, USER1, USER2, HD_IN, WP_IN, PAD_HD, PAD_HD + 4, PAD_CS,
                                  PAD_HD + 12, PAD_HD + 16, PAD_HD + 20};
    for (unsigned i = 0; i < sizeof at / sizeof at[0]; ++i) {
        bool both = at[i] == CLOCK || (at[i] >= PAD_CS && at[i] < PAD_HD + 24);
        begin(2);
        m.stuck = at[i];
        quad = S3_SPEED_HELD;
        if (!both) {                        /* two lines do not need it */
            run(240, S3_FLASH_DIO_80, S3_SPEED_KEPT);
            continue;
        }
        run(240, S3_FLASH_AS_FOUND, S3_SPEED_HELD);
        CHECK_EQ(m.fast, 0);
        begin(1);
        m.stuck = at[i];
        run(240, S3_FLASH_AS_FOUND, S3_SPEED_HELD);
        CHECK_EQ(m.fast, 0);
    }
    begin(2);
    m.busy = true;
    quad = S3_SPEED_HELD;
    run(240, S3_FLASH_AS_FOUND, S3_SPEED_HELD);
    CHECK_EQ(m.fast, 0);
    /* One that does not go back: no second try on top of that. */
    begin(2);
    m.bad_quad = true;
    m.stays = PAD_CS;
    s3_flash_speed_start(&said, 240);
    CHECK_EQ(said.quad, S3_SPEED_DIFFERS);
    CHECK_EQ(said.why, S3_SPEED_HELD);
    CHECK_EQ(said.setting, S3_FLASH_AS_FOUND);
    CHECK_EQ(moves, 2);
    CHECK_EQ(wire(), DIO_40);
}

/* The bits of a line's data at a clock, for two and for four lines. */
static unsigned bits(const uint8_t *data, unsigned wide, unsigned clock)
{
    return data[clock * wide / 8] >> (8 - wide - clock * wide % 8) & ((1 << wide) - 1);
}

static void test_lines(void)
{
    trial_t t;
    /* Each line goes up and down while each other one does the same, the
     * opposite and nothing. */
    for (unsigned wide = 2; wide <= 4; wide += 2) {
        unsigned seen[4][4] = {0};
        for (unsigned p = 0; p < sizeof pattern / 32; ++p)
            for (unsigned c = 1; c < 256 / wide; ++c) {
                unsigned was = bits(pattern[p], wide, c - 1), now = bits(pattern[p], wide, c);
                for (unsigned a = 0; a < wide; ++a)
                    for (unsigned b = 0; b < wide; ++b) {
                        int da = (int)(now >> a & 1) - (int)(was >> a & 1), db = (int)(now >> b & 1) - (int)(was >> b & 1);
                        if (da)
                            seen[a][b] |= 1u << ((da > 0) * 3 + db + 1);
                    }
            }
        for (unsigned a = 0; a < wide; ++a)
            for (unsigned b = 0; b < wide; ++b)
                CHECK_EQ(seen[a][b], a == b ? 1 << 0 | 1 << 5 : 63);
    }
    /* Every address bit of the image is seen at both levels, and nothing is
     * read outside it. */
    for (unsigned bytes = 64; bytes <= IMAGE; bytes = bytes * 3 / 2 & ~31u) {
        choose(&t, mapped_start, bytes);
        CHECK(t.lines <= LINES);
        uint32_t ones = 0, zeros = 0, end = 0;
        for (unsigned i = sizeof pattern / 32; i < t.lines; ++i) {
            uint32_t at = (uint32_t)(t.line[i] - mapped_start) * 4;
            CHECK(at % 32 == 0 && at + 32 <= bytes);
            ones |= at;
            zeros |= ~at;
            end |= at == bytes - 32;
        }
        CHECK(end);
        for (unsigned bit = 32; bit + 32 <= bytes; bit *= 2)
            CHECK(ones & bit && zeros & bit);
    }
    choose(&t, mapped_start, IMAGE);
    CHECK(t.lines > 36);
}

/* The start does it once, after the CPU clock and before anything else that
 * could use the flash, and only in a system that runs from it. */
static void test_place(void)
{
    static char text[200000];
    FILE *f = fopen("targets/s3/runtime.c", "r");
    CHECK(f);
    if (!f)
        return;
    text[fread(text, 1, sizeof text - 1, f)] = 0;
    fclose(f);
    const char *clock = strstr(text, "mhz = s3_clock_start();"), *here = strstr(text, "s3_flash_speed_start(&flash, mhz);");
    CHECK(clock && here && clock < here);
    if (!here)
        return;
    CHECK(!strstr(here + 1, "s3_flash_speed_start("));
    CHECK(!strncmp(here - 21, "#ifdef S3_MAPPED\n    ", 21));
    static const char *const later[] = {"    s3_guard_boot();", "s3_store_mount(s3_app", "s3_library_start("};
    for (unsigned i = 0; i < 3; ++i) {
        const char *first = strstr(text, later[i]);
        CHECK(first && here < first);
    }
}

int main(void)
{
    uint32_t seed = 1;
    for (unsigned i = 0; i < IMAGE / 4; ++i)
        mapped_start[i] = seed = seed * 1664525 + 1013904223;
    mapped_end = mapped_start + 0x143210 / 4;
    test_settings();
    test_check();
    test_chips();
    test_left_alone();
    test_registers_that_do_not_hold();
    test_lines();
    test_place();
    TEST_END();
}
