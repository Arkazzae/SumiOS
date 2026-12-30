/* send.c with display.c, panel.c and show.c on the model board of
 * display_model.h, and two CPUs that take turns at any register, any read of the
 * clock, any word that they share and any row that they copy (send_model.h). */
#include "test.h"
#include "../display.h"
#include "../panel.h"
#include "../show.h"
#include "../send.h"
#include "../g0.h"
#include "../core1.h"
#include "ram_plan.h"

#define DISPLAY_MODEL
#define model_register board_register
#define model_cycles board_cycles
#include "display_model.h"
#undef model_register
#undef model_cycles
volatile uint32_t *model_register(uint32_t address);
#define SEND_MODEL
#include "send_model.h"

unsigned s3_ticks_us = 40;
void s3_display_reboot(void);

enum { W = GFX_W, H = GFX_H, OURS = 10 }; /* the strips that CPU0 sends */

/* The memory that the plan places, each piece between two guards. */
#define GUARDED(name, size, align) \
    _Alignas(align) unsigned char name[size]; \
    unsigned char name##_guard[64]
GUARDED(ram_send_high, RAM_SEND_HIGH_SIZE, 16);
GUARDED(ram_send_low, RAM_SEND_LOW_SIZE, 16);
GUARDED(ram_core1, RAM_CORE1_SIZE, 64);
_Alignas(16) uint16_t pixels[W * PIXEL_ROWS];

/* --- What the test decides ------------------------------------------------- */

static struct {
    bool plain, taken, deaf; /* the badge; the radio has CPU1; it never runs */
    unsigned hold; /* keep CPU0 for a bounded run of shared reads */
    unsigned chance;       /* one step in so many loses the turn, 0 for none but where a CPU waits */
    unsigned die;          /* CPU1 stops at this step of its own, 1 based */
    bool fault;            /* and says so, as idle.S does */
} plan;
enum { BEHIND = 0x30000000 }; /* each CPU counts its own cycles */
static unsigned stays, steps1, wrong_cpu, shared_writes, mixed, whole, shut;
static uint32_t last1;
static uint16_t handed[H][W]; /* the frame of the last s3_send */

static uint32_t *word(void) { return (uint32_t *)(void *)ram_core1; }
static bool lent(void) { return cpus.started && word()[ASKED] && (word()[DONE] & ~(1u << 31)) != word()[ASKED]; }

static unsigned differences(void)
{
    unsigned n = 0;
    model_commit();
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x)
            n += model_visible(x, y) != handed[y][x];
    return n;
}

void model_step(void)
{
    if (cpu && ++steps1 == plan.die) {
        if (plan.fault) {
            word()[PC] = 0x40374123;
            word()[CAUSE] = 28;
            word()[FAULT] = 1;
        }
        for (;;) {
            model_run(20);
            cpus_switch();
        }
    }
    if (cpu && stays) { /* CPU0 only waits: spare it some of its looks. */
        --stays;
        return;
    }
    if (plan.chance && !((unsigned)rand() % plan.chance))
        cpus_switch();
}

void model_row(unsigned y) { (void)y; model_step(); }

/* The panel, its pins, SPI2 and the DMA's channel have one owner at a time.
 * And CPU1 leaves the registers alone that other drivers read, change and write. */
volatile uint32_t *model_register(uint32_t a)
{
    model_step();
    if (!cpu && lent())
        ++wrong_cpu;
    if (cpu) {
        if (!lent())
            ++wrong_cpu;
        if (a == 0x600c0018u || a == 0x600c0020u || (last1 == 0x600c0024u && a == 0x6003f120u))
            ++shared_writes;
        last1 = a;
    }
    return board_register(a);
}

uint32_t model_cycles(void)
{
    model_step();
    return board_cycles() + (cpu ? BEHIND : 0);
}

uint32_t model_get(const uint32_t *p)
{
    model_step();
    uint32_t v = *p;
    if (!cpu && plan.hold) {
        --plan.hold;
        return v;
    }
    /* Somebody waits for the other one here. */
    if (!cpu && p == word() + DONE && lent())
        stays = (unsigned)rand() % 1000;
    if (cpu ? word()[DONE] == v : true)
        cpus_switch();
    return v;
}

void model_put(uint32_t *p, uint32_t v)
{
    model_step();
    *p = v;
    if (cpu && p == word() + DONE && v && !(v >> 31)) { /* CPU1 says that this picture has arrived. */
        ++whole;
        mixed += differences() != 0;
    }
    model_step();
}

void model_shut(uint32_t a) { shut |= a == 0x600c4004u ? 1 : a == 0x600c4064u ? 2 : 4; }

unsigned s3_idle_until(unsigned deadline)
{
    CHECK_EQ(cpu, 1);
    while ((int32_t)(board_cycles() + BEHIND - deadline) < 0)
        cpus_switch();
    return 0;
}

/* --- The rest of the system ------------------------------------------------ */

static unsigned user;
uint8_t s3_core1_pictures;

bool s3_core1_free(void) { return !plan.taken && !user; }

bool s3_core1_start(unsigned who, void (*entry)(void))
{
    CHECK_EQ(who, S3_CORE1_PICTURES);
    CHECK_EQ(shut, 3);
    if (plan.taken)
        return false;
    user = who;
    cpus_start(entry);
    /* The ROM's stack for CPU1, until our own code runs. */
    memset(ram_send_high + (0x3FCEB710 - 0x3FCE9C00), 0xEE, 0x2000);
    cpus.held = plan.deaf;
    return true;
}

void s3_core1_stop(unsigned who)
{
    CHECK_EQ(who, S3_CORE1_PICTURES);
    cpus_stop();
    user = 0;
}

void s3_send_entry(void);
void s3_send_core1(void);
void s3_send_entry(void)
{
    /* Its stack was the ROM's until here. */
    memset(ram_send_high + (0x3FCEB710 - 0x3FCE9C00), 0xEE, 0x2000);
    s3_send_core1();
}

bool s3_plain(const desktop_t *d) { (void)d; return plan.plain; }
unsigned s3_strip_piece(void) { return 16; }
uint32_t s3_picture_crc(const desktop_t *d, uint16_t *strip) { (void)d; (void)strip; return 0; }
void s3_strip(const desktop_t *d, unsigned x, unsigned columns, uint16_t *out)
{
    (void)d;
    for (unsigned i = 0; i < columns; ++i)
        for (unsigned y = 0; y < GFX_ROWS; ++y)
            out[i * GFX_ROWS + y] = pixels[y * W + x + i];
}

/* --- Helpers --------------------------------------------------------------- */

static void draw(void)
{
    for (unsigned y = 0; y < PIXEL_ROWS; ++y) {
        if (!(y % 4))
            model_step(); /* The next frame, while the last one leaves. */
        for (unsigned x = 0; x < W; ++x)
            pixels[y * W + x] = (uint16_t)rand();
    }
}

static void boot(void)
{
    s3_send_close();
    memset(&plan, 0, sizeof plan);
    plan.plain = true;
    plan.chance = 40;
    model_reset();
    model.budget = 60000000ull * s3_ticks_us;
    s3_display_reboot();
    CHECK(s3_panel_init());
    CHECK(s3_show_start());
    stays = steps1 = wrong_cpu = shared_writes = mixed = whole = shut = 0;
    memset(ram_send_high_guard, 0xA5, 64);
    memset(ram_send_low_guard, 0xA5, 64);
    memset(ram_core1_guard, 0xA5, 64);
}

/* One turn of runtime.c's show(). True when CPU1 has it. The picture before
 * has arrived: it is held against `handed` too. */
static bool show(bool good)
{
    memcpy(handed, pixels, sizeof handed);
    if (s3_send(NULL))
        return true;
    CHECK(!cpus.started || !lent());
    CHECK_EQ(s3_show(NULL), good);
    if (good)
        CHECK_EQ(differences(), 0);
    return false;
}

/* Until the picture has arrived. */
static void left(void)
{
    while (lent()) {
        stays = (unsigned)rand() % 1000;
        cpus_switch();
    }
}

/* As show(), but the picture before is awaited first, for `handed`. */
static bool frame(void)
{
    s3_send_pause();
    draw();
    return show(true);
}

static void healthy(void)
{
    model_commit();
    if (model.errors)
        printf("model: %s\n", model.why);
    CHECK_EQ(model.errors, 0);
    CHECK_EQ(model.torn, 0);
    CHECK_EQ(model.dma_pulses, 0);
    CHECK_EQ(wrong_cpu, 0);
    CHECK_EQ(shared_writes, 0);
    CHECK_EQ(mixed, 0);
    for (unsigned i = 0; i < 64; ++i)
        if (ram_send_high_guard[i] != 0xA5 || ram_send_low_guard[i] != 0xA5 || ram_core1_guard[i] != 0xA5) {
            CHECK(!"a write behind the copy");
            break;
        }
}

static void why(unsigned reason, unsigned pc, unsigned cause)
{
    uint32_t news[3] = {99, 99, 99};
    CHECK(s3_send_news(news));
    CHECK_EQ(news[0], reason);
    CHECK_EQ(news[1], pc);
    CHECK_EQ(news[2], cause);
    CHECK(!s3_send_news(news));
}

/* --- The cases ------------------------------------------------------------- */

/* The app draws its next frame and hands it over while the last one leaves. */
static void pictures(unsigned seed, unsigned chance, unsigned count)
{
    boot();
    srand(seed);
    plan.chance = chance;
    s3_send_open(false);
    draw();
    unsigned before = 0;
    for (unsigned i = 0; i < count; ++i) {
        memset(model.written, 0, sizeof model.written);
        /* s3_send waits for the one before, which is held against `handed`:
         * wait for it here, as s3_send does. */
        left();
        CHECK_EQ(whole, i);
        CHECK(!s3_send_lost());
        memcpy(handed, pixels, sizeof handed);
        before = (unsigned)model.dma_transfers;
        CHECK(s3_send(NULL));
        /* CPU0 has not waited for more than it sends itself: the last one is queued. */
        if (chance > 1000)
            CHECK_EQ(model.dma_transfers, before + OURS - 1);
        draw();
        if (seed % 3 == 1)
            CHECK(!s3_send_lost());
    }
    why(S3_SEND_FINE, 0, 0);
    s3_send_close();
    CHECK_EQ(whole, count);
    CHECK_EQ(cpus.held, true);
    CHECK_EQ(cpus.starts, cpus.stops);
    healthy();
}

/* And in one breath: s3_send itself waits, and mixes nothing. */
static void back_to_back(unsigned seed)
{
    boot();
    srand(seed);
    s3_send_open(false);
    draw();
    memcpy(handed, pixels, sizeof handed);
    /* The same frame again and again, else `handed` would be ahead. */
    for (unsigned i = 0; i < 4; ++i)
        CHECK(s3_send(NULL));
    CHECK(whole >= 3);
    s3_send_pause();
    CHECK_EQ(whole, 4);
    CHECK_EQ(differences(), 0);
    CHECK(cpus.held);
    s3_send_close();
    healthy();
}

/* With both at full speed the refresh never reads a half written picture. */
static void without_tearing(void)
{
    boot();
    plan.chance = 1;
    s3_send_open(false);
    for (unsigned i = 0; i < 12; ++i) {
        draw();
        memset(model.written, 0, sizeof model.written);
        memcpy(handed, pixels, sizeof handed);
        model_run(700 * i); /* another place of the refresh */
        CHECK(s3_send(NULL));
        left();
        CHECK_EQ(model_tears(0, W), 0);
        CHECK(!s3_send_lost());
    }
    s3_send_close();
    healthy();
}

/* A notice, the layout's badge or another view: CPU0 shows it, then CPU1 goes on. */
static void other_pictures(void)
{
    boot();
    s3_send_open(false);
    CHECK(frame());
    left();
    plan.plain = false;
    draw();
    CHECK(!show(true));
    plan.plain = true;
    CHECK(frame());
    /* The dark: the last picture has left, and CPU1 rests in its reset. */
    s3_send_pause();
    CHECK(cpus.held && !lent());
    CHECK_EQ(whole, 2);
    CHECK_EQ(differences(), 0);
    CHECK(!s3_send_lost());
    s3_send_pause();
    CHECK(frame());
    s3_send_close();
    s3_send_close();
    CHECK_EQ(whole, 3);
    /* No app any more. */
    unsigned starts = cpus.starts;
    draw();
    CHECK(!show(true));
    CHECK_EQ(cpus.starts, starts);
    healthy();
}

/* Everything as before where CPU1 is not there. */
static void old_way(void)
{
    boot();
    /* An owner at open, or one that appeared while the screen was dark.
     * Even the error report must leave its state alone. */
    for (unsigned dark = 0; dark < 2; ++dark) {
        if (dark) {
            s3_send_open(false);
            CHECK(frame());
            s3_send_pause();
            shut = 0;
        }
        unsigned starts = cpus.starts;
        plan.taken = true;
        unsigned char other[RAM_CORE1_SIZE];
        memset(other, 0xa5, sizeof other);
        memcpy(ram_core1, other, sizeof other);
        if (!dark)
            s3_send_open(false);
        draw();
        CHECK(!show(true));
        why(S3_SEND_TAKEN, 0, 0);
        CHECK(!show(true));
        s3_send_close();
        CHECK_EQ(cpus.starts, starts);
        CHECK_EQ(shut, 0);
        CHECK(!memcmp(ram_core1, other, sizeof other));
        plan.taken = false;
    }
    s3_send_open(false);
    CHECK(frame());
    s3_send_close();
    healthy();

    boot();
    model.refused = true;
    CHECK(s3_panel_init());
    s3_display_stop();
    CHECK(s3_show_start());
    CHECK(s3_display_by_cpu());
    unsigned starts = cpus.starts;
    s3_send_open(false);
    draw();
    CHECK(!show(true));
    s3_send_close();
    CHECK_EQ(cpus.starts, starts);
    CHECK_EQ(model.dma_transfers, 0);
}

/* A picture that the display does not take. CPU0 has it back, says so once, and
 * shows the next one itself: by the DMA, and by the FIFO if that fails too. */
static void display_fails(unsigned how, unsigned seed, bool late)
{
    boot();
    srand(seed);
    s3_send_open(false);
    CHECK(frame());
    left();
    CHECK(!s3_send_lost());
    draw();
    memcpy(handed, pixels, sizeof handed);
    /* In CPU0's part, or only after it has handed the picture over. */
    if (late)
        CHECK(s3_send(NULL));
    unsigned at = model.dma_transfers + 1 + seed % (late ? 15 - OURS + 1 : OURS - 2);
    if (how == 0)
        model.dscr_error = at;
    else if (how == 1)
        model.stall = true;
    else if (how == 2)
        model.no_data = true;
    else
        model.no_eof = true;
    if (!late)
        CHECK(!s3_send(NULL));
    else
        while (!s3_send_lost())
            CHECK(model.errors == 0);
    CHECK(!s3_send_lost());
    CHECK(cpus.held);
    CHECK(s3_display_failed());
    unsigned error = s3_display_error();
    CHECK(error);
    CHECK(!show(true));
    /* The display has started again by then and knows nothing of it. */
    uint32_t news[3];
    CHECK(s3_send_news(news));
    CHECK_EQ(news[0], S3_SEND_DISPLAY);
    CHECK_EQ(news[2], error);
    CHECK_EQ(s3_display_by_cpu(), how != 0);
    model.stall = model.no_data = model.no_eof = false;
    draw();
    CHECK(!show(true));
    /* The next app has CPU1 again, unless the DMA is gone for good. */
    s3_send_close();
    s3_send_open(false);
    draw();
    CHECK_EQ(show(true), how == 0);
    s3_send_close();
    CHECK_EQ(model.errors, 0);
    CHECK_EQ(wrong_cpu + shared_writes + mixed, 0);
}

/* CPU1 stops in the middle, with a word or without one, or never starts. The
 * display comes back whole, and CPU1 has had its chance until the next start. */
static void cpu1_stops(unsigned step, bool fault, bool waits)
{
    boot();
    srand(step);
    s3_send_open(false);
    if (!step)
        plan.deaf = true;
    else
        CHECK(frame());
    left();
    plan.die = steps1 + step;
    plan.fault = fault;
    draw();
    memcpy(handed, pixels, sizeof handed);
    CHECK_EQ(s3_send(NULL), step != 0);
    uint64_t from = model.now;
    if (step && waits) {
        CHECK(!s3_send(NULL)); /* The app is faster than the limit. */
    } else if (step) {
        while (!s3_send_lost()) {}
    }
    CHECK(model.now - from < 22000ull * s3_ticks_us);
    CHECK(cpus.held);
    why(fault ? S3_SEND_FAULT : S3_SEND_DEAF, fault ? 0x40374123 : 0, fault ? 1 << 8 | 28 : step ? S3_DISPLAY_TIMEOUT : 0);
    CHECK(!show(true));
    CHECK(!s3_display_by_cpu());
    s3_send_close();
    unsigned starts = cpus.starts;
    s3_send_open(false);
    draw();
    CHECK(!show(true));
    s3_send_close();
    CHECK_EQ(cpus.starts, starts);
    CHECK_EQ(model.errors, 0);
    CHECK_EQ(wrong_cpu + shared_writes + mixed, 0);
}

static bool low;
static unsigned polls, resets;

bool model_g0(void)
{
    CHECK_EQ(cpu, 1);
    ++polls;
    return low;
}

void model_restart(void)
{
    CHECK_EQ(cpu, 1);
    ++resets;
    for (;;)
        cpus_switch();
}

/* CPU0 does no work here. Move CPU1's clock and let it observe the pin. */
static void sample(bool level, unsigned ms)
{
    low = level;
    model_advance(ms * 1000u * s3_ticks_us);
    unsigned before = polls;
    for (unsigned i = 0; i < 12 && polls == before && !resets; ++i) {
        cpus_switch();
        model_run(60);
    }
    CHECK(polls != before || resets);
}

static void monitor(void)
{
    boot();
    plan.chance = 0;
    low = true; /* already down at launch */
    s3_send_open(true);
    s3_g0_enter();
    CHECK(cpus.started);
    sample(true, 1);
    sample(true, 3000);
    sample(false, 1);
    sample(false, 30);
    CHECK(!resets && !s3_g0_home());

    /* A bounce, then an entire press between two input passes. */
    sample(true, 1);
    sample(false, 10);
    sample(false, 40);
    CHECK(!s3_g0_home());
    sample(true, 1);
    sample(true, 30);
    sample(false, 10);
    sample(false, 30);
    CHECK(s3_g0_leave());
    CHECK(s3_g0_home() && !s3_g0_home() && !resets);

    /* A sector transfer can take long. Neither that time nor a completed
     * call may count against the next call. */
    s3_g0_enter();
    sample(true, 1);
    sample(true, 30);
    sample(true, 2050);
    CHECK(s3_g0_leave());
    CHECK(!s3_g0_leave());
    sample(true, 3000);
    s3_g0_enter();
    sample(false, 1);
    sample(false, 30);
    CHECK(!resets && s3_g0_home());
    sample(true, 1);
    sample(true, 30);
    sample(true, 2100);
    sample(false, 1);
    CHECK(s3_g0_leave());
    s3_g0_enter();
    sample(false, 30);
    CHECK(!resets && s3_g0_home());

    /* Across a CCOUNT wrap. Only a stable release permits the reset. */
    model.budget = 0;
    /* Advance without skipping more than half of the 32-bit clock in
     * one step, as the CPU's 50 us timer uses a signed difference. */
    while (model.now + 1000000000u < UINT32_MAX - BEHIND - 100000u * s3_ticks_us)
        sample(false, 1000);
    model.now = UINT32_MAX - BEHIND - 100000u * s3_ticks_us;
    sample(true, 1);
    sample(true, 30);
    sample(true, 2010);
    sample(false, 1);
    sample(true, 10);
    sample(false, 1);
    CHECK(!resets);
    sample(false, 30);
    CHECK_EQ(resets, 1);
    s3_send_close();
    CHECK(!s3_g0_home() && !s3_g0_leave());
    low = false;
}

/* A cooperating app keeps the pixels untouched across the hand-over.
 * The next acquisition must finish every row before returning. */
static void direct(void)
{
    boot();
    plan.chance = 100000;
    s3_send_open(true);
    s3_g0_enter();
    for (unsigned i = 0; i < 10; i++) {
        s3_send_acquire();
        CHECK_EQ(whole, i);
        CHECK(!lent());
        draw();
        unsigned before = model.dma_transfers;
        CHECK(show(true));
        CHECK_EQ(model.dma_transfers, before + 1);
        unsigned asked = word()[ASKED];
        CHECK(s3_send(NULL));
        CHECK_EQ(word()[ASKED], asked);
    }
    s3_send_acquire();
    CHECK_EQ(whole, 10);
    CHECK_EQ(differences(), 0);
    CHECK(s3_g0_leave());
    s3_send_close();
    healthy();
}

/* Independent per-channel reference for the two 5-bit interpolations.
 * Start the next conversion while CPU1 still owns the preceding picture. */
static unsigned lerp(unsigned a, unsigned b, unsigned w)
{
    return (a * (32 - w) + b * w) >> 5;
}

static unsigned component(unsigned c, unsigned k)
{
    unsigned v = (c >> (k * 5)) & 31;
    return k == 1 ? 2 * v + v / 16 : v;
}

static void scaled(void)
{
    static uint16_t src[160][W];
    boot();
    plan.chance = 4;
    s3_send_open(true);
    s3_g0_enter();
    CHECK(!s3_send_line(0, src[0]));
    s3_send_acquire();
    CHECK(!s3_send_line(160, src[0]));
    CHECK(!s3_send_line(0, NULL));
    draw();
    for (unsigned frame = 0; frame < 4; ++frame) {
        for (unsigned y = 0; y < 160; ++y) {
            /* Stall the consumer for more than a ring, then let it
             * catch up. Compare both handovers with the scalar filter. */
            if (frame < 2 && y == 23) {
                s3_send_acquire();
                plan.chance = 0;
                plan.hold = 256;
            }
            if (frame < 2 && y == 98) {
                CHECK(plan.hold);
                plan.hold = 0;
                plan.chance = 4;
            }
            _Alignas(4) uint16_t buffer[W + 1];
            uint16_t *line = buffer + (y & 1);
            for (unsigned x = 0; x < W; ++x) {
                unsigned c = rand() & 32767;
                src[y][x] = line[x] = y && frame && y % 7 ? src[y - 1][x] : c;
            }
            CHECK(s3_send_line(y, line));
            memset(buffer, 0, sizeof buffer);
        }
        if (frame == 3) {
            /* The previous frame is still frozen. All 160 lines of
             * this one fit as 23 runs, even across a ring wrap. */
            CHECK(plan.hold && !s3_send_ready());
            plan.hold = 0;
            plan.chance = 4;
        }
        s3_send_acquire();
        CHECK_EQ(whole, frame);
        for (unsigned y = 0; y < H; ++y) {
            unsigned v = (32 * y + 16) * 160 / H - 16;
            for (unsigned x = 0; x < 202; ++x) {
                unsigned u = (32 * x + 16) * W / 202 - 16;
                unsigned expected = 0;
                for (unsigned k = 0; k < 3; ++k) {
                    unsigned h[2];
                    for (unsigned j = 0; j < 2; ++j) {
                        const uint16_t *q = &src[(v >> 5) + j][u >> 5];
                        h[j] = lerp(component(q[0], k), component(q[1], k), u & 31);
                    }
                    expected |= lerp(h[0], h[1], v & 31) << (k == 0 ? 11 : k == 1 ? 5 : 0);
                }
                CHECK_EQ(pixels[y * W + x + 19], expected);
            }
        }
        if (frame == 2)
            plan.chance = 0;
        CHECK(show(true));
        if (frame == 2)
            plan.hold = 512;
    }
    CHECK(s3_g0_leave());
    s3_send_close();
    CHECK_EQ(whole, 4);
    healthy();
}

/* Let presentation drain the last rows. Only the central strips are
 * needed until someone touches the surface or an overlay is shown. */
static void centre(void)
{
    boot();
    CHECK(s3_send_ready());
    s3_send_open(true);
    s3_g0_enter();
    s3_send_acquire();
    draw();
    memcpy(handed, pixels, sizeof handed);
    for (unsigned frame = 0; frame < 8; ++frame) {
        if (frame == 3) {
            s3_send_acquire();
            draw();
            memcpy(handed, pixels, sizeof handed);
        }
        if (frame == 5) {
            plan.plain = false;
            CHECK(!show(true));
            plan.plain = true;
        }
        unsigned before = model.dma_transfers;
        uint16_t line[W];
        for (unsigned x = 0; x < W; ++x)
            line[x] = frame;
        for (unsigned y = 0; y < 160; ++y)
            CHECK(s3_send_line(y, line));
        for (unsigned y = 0; y < H; ++y)
            for (unsigned x = 19; x < W - 19; ++x)
                handed[y][x] = (uint16_t)(frame << 11);
        CHECK(s3_send(NULL));
        CHECK(!s3_send_ready());
        left();
        CHECK(s3_send_ready());
        CHECK_EQ(differences(), 0);
        CHECK_EQ(model.dma_transfers - before, frame == 0 || frame == 3 || frame == 5 ? 15 : 13);
        CHECK(!s3_send_lost());
    }
    CHECK(s3_g0_leave());
    s3_send_close();
    CHECK(s3_send_ready());
    healthy();
}

/* CPU0 can enqueue the start of picture two while the last lines of
 * picture one still await scaling. The consumer must stop at the exact
 * hand-over, including when those two batches wrap around the ring. */
static void handover(void)
{
    boot();
    s3_send_open(true);
    s3_g0_enter();
    s3_send_acquire();
    draw();
    memcpy(handed, pixels, sizeof handed);
    uint16_t line[W];
    for (unsigned frame = 0; frame < 5; frame++) {
        unsigned colour = frame + 1;
        for (unsigned x = 0; x < W; x++)
            line[x] = colour;
        for (unsigned y = frame ? 10 : 0; y < 150; y++)
            CHECK(s3_send_line(y, line));
        s3_send_acquire();
        plan.chance = 0;
        plan.hold = 60;
        for (unsigned y = 150; y < 160; y++)
            CHECK(s3_send_line(y, line));
        for (unsigned y = 0; y < H; y++)
            for (unsigned x = 19; x < W - 19; x++)
                handed[y][x] = colour << 11;
        unsigned before = model.dma_transfers;
        CHECK(s3_send(NULL));
        CHECK_EQ(model.dma_transfers, before);
        if (frame < 4) {
            for (unsigned x = 0; x < W; x++)
                line[x] = colour + 1;
            for (unsigned y = 0; y < 10; y++)
                CHECK(s3_send_line(y, line));
        }
        CHECK(plan.hold);
        plan.hold = 0;
        plan.chance = 11;
        left();
        CHECK_EQ(whole, frame + 1);
        CHECK_EQ(differences(), 0);
    }
    CHECK(s3_g0_leave());
    s3_send_close();
    healthy();
}

/* Picture numbers restart at one after a pause. The prior release of
 * picture one must not allow CPU0 to write over the new one. */
static void restart_stream(void)
{
    boot();
    s3_send_open(true);
    uint16_t line[W] = {0};
    for (unsigned i = 0; i < 2; i++) {
        s3_g0_enter();
        s3_send_acquire();
        draw();
        plan.chance = 0;
        plan.hold = 60;
        CHECK(show(true));
        CHECK(s3_send_line(0, line));
        CHECK(!s3_send_ready());
        CHECK(plan.hold);
        plan.hold = 0;
        plan.chance = 11;
        left();
        CHECK(s3_send_ready());
        CHECK(s3_g0_leave());
        s3_send_pause();
    }
    s3_send_close();
    CHECK_EQ(whole, 2);
    healthy();
}

int main(void)
{
    restart_stream();
    centre();
    handover();
    monitor();
    scaled();
    direct();
    for (unsigned seed = 1; seed <= 24; ++seed)
        pictures(seed, (unsigned[]){10, 40, 300, 5000}[seed % 4], 4);
    for (unsigned seed = 1; seed <= 6; ++seed)
        back_to_back(seed);
    without_tearing();
    other_pictures();
    old_way();
    for (unsigned how = 0; how < 4; ++how)
        for (unsigned seed = 0; seed < 5; ++seed)
            for (unsigned late = 0; late < 2; ++late)
                display_fails(how, seed * 4 + how, late);
    for (unsigned step = 0; step < 24; ++step) {
        cpu1_stops(step * step * 13, false, step % 2);
        s3_core1_pictures = 0;
        if (step) {
            cpu1_stops(step * step * 13, true, step % 2);
            s3_core1_pictures = 0;
        }
    }
    TEST_END();
}
