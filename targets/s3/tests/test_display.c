/* display.c, panel.c and show.c against the model board in display_model.h. */
#include "test.h"
#include "gfx/stream.h"
#include "ui/boot.h"
#include "../boot/loader/image.h"
#include "../boot/loader/menu.h"
#include "common/picture.h"
#include "../display.h"
#include "../panel.h"
#define pixels desktop_pixels /* The test has a frame of its own. */
#include "../show.h"
#undef pixels
#include "../../../components/board/src/sweep.h"

#define DISPLAY_MODEL
#include "display_model.h"
#include <assert.h>

unsigned s3_ticks_us = 40;
void s3_display_reboot(void); /* display.c's, as if the system had started again */

static bool refuse; /* the board's DMA takes no setup: everything goes by the CPU */

enum { W = GFX_W, H = GFX_H, STRIP = S3_DISPLAY_STRIP };

static _Alignas(16) uint8_t arena[S3_DISPLAY_STRIPS * STRIP];
static _Alignas(16) uint16_t app_pixels[W * GFX_ROWS];
static _Alignas(16) uint8_t white[W / 2 * GFX_ROWS];
static uint16_t picture_pixels[96 * 96], pixels[W * H], reference[H][W];

/* --- Scenes, composed as home composes them ------------------------------- */

static const gfx_backdrop_t backdrop = {{
    {{200, 40, 40}, {40, 200, 40}, {40, 40, 200}, {200, 200, 40}, {40, 200, 200}},
    {{10, 90, 160}, {160, 10, 90}, {90, 160, 10}, {250, 128, 0}, {0, 128, 250}},
    {{255, 255, 255}, {0, 0, 0}, {128, 128, 128}, {64, 64, 200}, {200, 64, 64}},
}};
static const gfx_app_layer_t app = {.rgb565 = app_pixels};
static const gfx_round_t sheet = {GFX_FX(20), GFX_FX(30), GFX_FX(200), GFX_FX(90), GFX_FX(18)};
static const gfx_picture_t covers[] = {
    {{.w = 96, .h = 96, .stride = 96, .pixels = picture_pixels}, 12, 20, GFX_FX(14), 0},
    {{.w = 96, .h = 96, .stride = 96, .pixels = picture_pixels}, 190, 30, GFX_FX(10), 24},
};
static const gfx_scene_t scenes[] = {
    {.backdrop = &backdrop, .pictures = covers, .picture_count = 2, .white = white},
    {.backdrop = &backdrop, .pictures = covers, .picture_count = 1, .dim = 20, .sheet = &sheet,
     .above = &covers[1], .white = white},
    {.app = &app, .white = white},
    {.app = &app},
    {.white = white},
};
enum { SCENES = sizeof scenes / sizeof *scenes };

static void fill_layers(void)
{
    srand(11);
    for (unsigned i = 0; i < W * GFX_ROWS; ++i)
        app_pixels[i] = (uint16_t)rand();
    for (unsigned i = 0; i < sizeof white; ++i)
        white[i] = rand() % 3 ? 0 : (uint8_t)rand();
    for (unsigned i = 0; i < 96 * 96; ++i)
        picture_pixels[i] = (uint16_t)rand();
}

/* --- Helpers --------------------------------------------------------------- */

static void healthy(void)
{
    model_commit();
    if (model.errors)
        printf("model: %s\n", model.why);
    CHECK_EQ(model.errors, 0);
    CHECK_EQ(model.touched0, 0);
    CHECK_EQ(model.dma_pulses, 0);
}

static void boot(void)
{
    model_reset();
    model.budget = 40000000ull * s3_ticks_us; /* 40 s */
    model.refused = refuse;
    s3_display_reboot();
    CHECK(s3_panel_init());
}

/* The end of a test case. The driver keeps its state between them. */
static void down(void)
{
    s3_display_stop();
    healthy();
    if (refuse)
        CHECK_EQ(model.dma_transfers, 0);
}

static void capture(uint16_t out[H][W])
{
    model_commit();
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x)
            out[y][x] = model_visible(x, y);
}

static unsigned differences(uint16_t want[H][W])
{
    unsigned n = 0;
    model_commit();
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x)
            n += model_visible(x, y) != want[y][x];
    return n;
}

static void scribble_panel(void)
{
    for (unsigned y = 0; y < M_LINES; ++y)
        for (unsigned x = 0; x < M_COLUMNS; ++x)
            model.memory[y][x] = 0x1234;
}

/* Today's way: gfx_stream in 8 columns, turned into `pixels`, then
 * s3_panel_draw. targets/s3/home.c. */
static void compose_pixels(const gfx_scene_t *scene)
{
    static _Alignas(16) uint16_t columns[8 * GFX_ROWS];
    for (int x = 0; x < W; x += 8) {
        gfx_stream(scene, x, 8, columns);
        for (int y = 0; y < H; ++y)
            for (int i = 0; i < 8; ++i)
                pixels[y * W + x + i] = columns[i * GFX_ROWS + y];
    }
}

static void today(const gfx_scene_t *scene)
{
    compose_pixels(scene);
    CHECK(s3_panel_draw(pixels));
}

/* Compare the pixels sent by the loader with the complete UI picture,
 * including the rounded ends, even when only the bar is sent. */
static void boot_picture(unsigned percent)
{
    gfx_surface_t layer;
    gfx_surface_init(&layer, white, W, H, GFX_WHITE4);
    gfx_clear(&layer, 0);
    ui_boot(&layer, (ui_frac_t)(percent * UI_ONE / 100));
    compose_pixels(&(gfx_scene_t){.white = white});
    capture(reference);
    CHECK(!memcmp(reference, pixels, sizeof pixels));
    CHECK_EQ(loader_screen_percent(), percent);
}

static void boot_screen(void)
{
    static uint32_t scratch[IMAGE_LIMIT / 4];
    model_reset();
    model.budget = 2000000ull * s3_ticks_us;
    S3_PANEL_HANDOFF = 123;
    CHECK(!s3_panel_resume());
    loader_screen_begin(scratch);
    CHECK_EQ(S3_PANEL_HANDOFF, 0);
    CHECK_EQ(route(M_LIGHT), 73); /* PWM */
    boot_picture(0);
    memset(scratch, 0x55, sizeof scratch);
    for (unsigned percent = 1; percent <= S3_BOOT_MAPPED; ++percent) {
        unsigned before = model.transfers;
        loader_screen_set(percent);
        CHECK(model.transfers - before < 50);
        boot_picture(percent);
    }
    unsigned commands = model.commands;
    loader_screen_set(4); /* Another image after a bad digest. */
    CHECK_EQ(model.commands, commands);
    CHECK_EQ(S3_PANEL_HANDOFF, S3_BOOT_MAPPED);
    loader_screen_finish();
    boot_picture(S3_BOOT_READY);
    CHECK_EQ(S3_PANEL_HANDOFF, S3_PANEL_LIT);
    CHECK(s3_panel_resume());
    CHECK(!s3_panel_resume());
    CHECK_EQ(differences(reference), 0);
    CHECK_EQ(route(M_LIGHT), 73);
    for (unsigned i = 0; i < IMAGE_LIMIT / 4; ++i)
        CHECK_EQ(scratch[i], 0x55555555u);
    healthy();

    /* The shortcut coexists with the progress bar. At handoff the menu
     * has replaced the logo and neither stage may paint over it. */
    model_reset();
    model.budget = 2000000ull * s3_ticks_us;
    loader_screen_begin(scratch);
    loader_screen_set(S3_BOOT_MAPPED);
    loader_menu_t menu = {.language = "pl", .guest = true};
    CHECK(loader_draw(&menu, MENU_HINT));
    loader_screen_set(S3_BOOT_READY);
    capture(reference);
    CHECK(picture_same("tests/screens/boot-hint-pl.png", reference[0], W, H));
    memcpy(menu.language, "en", 3);
    CHECK(loader_draw(&menu, MENU_HINT));
    capture(reference);
    CHECK(picture_same("tests/screens/boot-hint-en.png", reference[0], W, H));
    CHECK(loader_draw(&menu, MENU_SECOND));
    S3_PANEL_HANDOFF = 100;
    loader_screen_finish();
    CHECK_EQ(S3_PANEL_HANDOFF, S3_PANEL_LIT);
    CHECK(s3_panel_resume());
    capture(reference);
    CHECK(picture_same("tests/screens/boot-menu-en.png", reference[0], W, H));
    healthy();

    /* A stale hint or a timeout is never permission to skip panel init. */
    model_reset();
    S3_PANEL_HANDOFF = S3_PANEL_LIT;
    CHECK(!s3_panel_resume());
    CHECK_EQ(S3_PANEL_HANDOFF, 0);
    model.cpu_stall = true;
    loader_screen_begin(scratch);
    commands = model.commands;
    loader_screen_set(50);
    loader_screen_finish();
    CHECK_EQ(model.commands, commands);
    CHECK_EQ(S3_PANEL_HANDOFF, 0);

    /* A timeout after the logo also stops all subsequent transfers. */
    model_reset();
    model.budget = 2000000ull * s3_ticks_us;
    loader_screen_begin(scratch);
    CHECK_EQ(S3_PANEL_HANDOFF, 0);
    model.cpu_stall = true;
    loader_screen_set(10);
    commands = model.commands;
    model.cpu_stall = false;
    loader_screen_set(20);
    loader_screen_finish();
    CHECK_EQ(model.commands, commands);
    CHECK_EQ(S3_PANEL_HANDOFF, 0);
    CHECK(!s3_panel_resume());
}

static void refer(const gfx_scene_t *scene)
{
    scribble_panel();
    today(scene);
    capture(reference);
    scribble_panel();
}

static bool wait_window(unsigned x, unsigned columns)
{
    for (unsigned i = 0; i < 100; ++i) {
        uint64_t before = model.now;
        int us = s3_display_window(x, columns);
        /* Two readings of the scan line, bit-banged, and three commands. */
        CHECK(model.now - before < 170u * s3_ticks_us);
        if (us < 0)
            return false;
        if (!us)
            return true;
        CHECK(us <= 20000);
        model_run((uint32_t)us);
    }
    CHECK(0);
    return false;
}

static uint16_t *wait_strip(void)
{
    for (unsigned i = 0; i < 2000; ++i) {
        uint16_t *p = s3_display_strip();
        if (p || s3_display_failed())
            return p;
        model_run(10);
    }
    CHECK(0);
    return NULL;
}

static void drain(void)
{
    unsigned i = 0;
    while (s3_display_poll() && ++i < 3000)
        model_run(10);
    CHECK(i < 3000);
    model_commit();
}

/* Compose strips of a scene while the last one is on the wire, the first one
 * before the window is asked for. */
static bool show(const gfx_scene_t *scene, unsigned step, unsigned work_us)
{
    for (unsigned x = 0; x < W; x += step) {
        uint16_t *p = wait_strip();
        if (!p)
            return false;
        model_run(work_us);
        gfx_stream(scene, (int)x, (int)step, p);
        if ((!x && !wait_window(0, W)) || !s3_display_send(step))
            return false;
    }
    drain();
    return !s3_display_failed();
}

static uint16_t mark(unsigned picture, unsigned x, unsigned y)
{
    return (uint16_t)(picture * 40961u + x * 149u + y * 7u);
}

static void paint(uint16_t *strip, unsigned picture, unsigned x, unsigned columns)
{
    for (unsigned i = 0; i < columns; ++i)
        for (unsigned y = 0; y < GFX_ROWS; ++y)
            strip[i * GFX_ROWS + y] = mark(picture, x + i, y);
}

static bool show_marks(unsigned picture, unsigned x, unsigned columns, unsigned step)
{
    if (!wait_window(x, columns))
        return false;
    for (unsigned at = 0; at < columns;) {
        unsigned n = columns - at < step ? columns - at : step;
        uint16_t *p = wait_strip();
        if (!p)
            return false;
        paint(p, picture, x + at, n);
        if (!s3_display_send(n))
            return false;
        at += n;
    }
    drain();
    return !s3_display_failed();
}

static unsigned wrong_marks(unsigned picture, unsigned x, unsigned columns)
{
    unsigned n = 0;
    model_commit();
    for (unsigned y = 0; y < H; ++y)
        for (unsigned i = x; i < x + columns; ++i)
            n += model_visible(i, y) != mark(picture, i, y);
    return n;
}

/* --- The picture ------------------------------------------------------------ */

static void same_picture_as_today(void)
{
    boot();
    for (unsigned s = 0; s < SCENES; ++s) {
        refer(&scenes[s]);
        /* The reference itself shows the scene. */
        static _Alignas(16) uint16_t column[8 * GFX_ROWS];
        gfx_stream(&scenes[s], 0, 8, column);
        CHECK_EQ(reference[0][0], column[0]);
        CHECK_EQ(reference[H - 1][7], column[7 * GFX_ROWS + H - 1]);
        for (unsigned step = 8; step <= 16; step += 8) {
            CHECK(s3_display_start(arena, 2));
            CHECK_EQ(s3_display_by_cpu(), refuse);
            CHECK_EQ(s3_panel_madctl(), 0x48);
            scribble_panel();
            CHECK(show(&scenes[s], step, 100));
            CHECK_EQ(differences(reference), 0);
            s3_display_stop();
        }
    }
    CHECK_EQ(model.torn, 0);
    down();
}

static void part_of_a_picture(void)
{
    static const struct { unsigned x, columns; } parts[] = {
        {13, 40}, {0, 8}, {232, 8}, {101, 24}, {1, 232}, {239 - 8, 8},
    };
    static uint16_t before[H][W];
    boot();
    CHECK(s3_display_start(arena, 3));
    CHECK_EQ(s3_display_by_cpu(), refuse);
    CHECK(show_marks(1, 0, W, 16));
    CHECK_EQ(wrong_marks(1, 0, W), 0);
    for (unsigned k = 0; k < sizeof parts / sizeof *parts; ++k) {
        unsigned x = parts[k].x, n = parts[k].columns;
        capture(before);
        uint16_t outside = model.memory[0][0];
        CHECK(show_marks(2 + k, x, n, 16));
        CHECK_EQ(wrong_marks(2 + k, x, n), 0);
        unsigned moved = 0;
        for (unsigned y = 0; y < H; ++y)
            for (unsigned i = 0; i < W; ++i)
                moved += (i < x || i >= x + n) && model_visible(i, y) != before[y][i];
        CHECK_EQ(moved, 0);
        CHECK_EQ(model.memory[0][0], outside);
    }
    down();
}

/* --- Strips ----------------------------------------------------------------- */

static void strips_wait_their_turn(void)
{
    for (unsigned strips = 2; strips <= 4; ++strips) {
        boot();
        CHECK(s3_display_start(arena, strips));
        uint16_t *sent[90];
        unsigned count = 0;
        for (unsigned picture = 0; picture < 3; ++picture) {
            CHECK(wait_window(0, W));
            for (unsigned x = 0; x < W; x += 16) {
                uint16_t *p = wait_strip();
                assert(p);
                CHECK(p == s3_display_strip()); /* the same until it is sent */
                unsigned done = model.dma_transfers - (model.wire.on && model.wire.dma);
                CHECK(count - done < strips);
                for (unsigned i = done; i < count; ++i)
                    CHECK(p != sent[i]);
                CHECK((uint8_t *)p >= arena && (uint8_t *)p + STRIP <= arena + strips * STRIP);
                /* A strip on the wire would take this with it. */
                memset(p, 0xee, STRIP);
                model_run(picture * 400); /* quicker and slower than the wire */
                paint(p, picture, x, 16);
                uint64_t before = model.now;
                CHECK(s3_display_send(16));
                CHECK(model.now - before < 110u * s3_ticks_us);
                sent[count++] = p;
            }
            drain();
            CHECK_EQ(wrong_marks(picture, 0, W), 0);
        }
        CHECK_EQ(model.dma_transfers, count);
        CHECK_EQ(model.torn, 0);
        for (unsigned i = 0; i < count; ++i)
            CHECK(model.order[i] == (const uint8_t *)sent[i]);
        /* With nothing sent out, all strips but the one on the wire come at once. */
        CHECK(wait_window(0, W));
        for (unsigned i = 0; i < strips; ++i) {
            uint16_t *p = s3_display_strip();
            CHECK(p != NULL);
            if (p)
                paint(p, 9, i * 8, 8);
            CHECK(s3_display_send(8));
        }
        CHECK(s3_display_strip() == NULL);
        CHECK(!s3_display_send(8));
        CHECK(s3_display_poll());
        /* The window can not be moved under a queued strip. */
        int us = s3_display_window(0, W);
        /* No less than the wire still needs, at 5 bytes a microsecond, and no
         * more than the queued strips take whole. */
        model_commit();
        unsigned left = model.wire.total - model.wire.sent + (strips - 1) * 8 * 272;
        CHECK(us >= (int)(left / 5) && us <= (int)(strips * 8 * 272 / 5 + 1));
        drain();
        CHECK_EQ(wrong_marks(9, 0, strips * 8), 0);
        down();
    }
}

static bool selected(void)
{
    model_commit();
    return !(model.out & MBIT(M_CS - 32));
}

/* A composer slower than the wire that looks at it now and then, as the probe
 * does: the queue runs empty inside the picture, and the panel has to stay
 * selected for the rest of it. */
static void slower_than_the_wire(void)
{
    for (unsigned strips = 2; strips <= 4; strips += 2) {
        boot();
        CHECK(s3_display_start(arena, strips));
        CHECK_EQ(s3_display_by_cpu(), refuse);
        for (unsigned picture = 0; picture < 2; ++picture) {
            for (unsigned x = 0; x < W; x += 16) {
                uint16_t *p = wait_strip();
                assert(p);
                model_run(1500 + x * 4); /* 2 to 3 ms in all */
                CHECK(!s3_display_poll()); /* the queue is empty */
                model_run(500);
                paint(p, picture, x, 16);
                if (!x)
                    CHECK(wait_window(0, W));
                else
                    CHECK(selected());
                CHECK(s3_display_send(16));
            }
            CHECK_EQ(selected(), !refuse); /* by the CPU it is out already */
            drain();
            CHECK(!selected());
            CHECK_EQ(wrong_marks(picture, 0, W), 0);
        }
        down();
    }
}

/* --- The refresh ------------------------------------------------------------ */

static void without_tearing(void)
{
    boot();
    /* The counter of tears sees one: rows cross every column. */
    fill_layers();
    unsigned torn_rows = 0;
    for (unsigned i = 0; i < 8; ++i) {
        model_run(2100);
        model_commit();
        memset(model.written, 0, sizeof model.written);
        CHECK(s3_panel_draw(pixels));
        torn_rows += model_tears(0, W) != 0;
    }
    CHECK(torn_rows >= 4);
    CHECK(s3_display_start(arena, 2));
    for (unsigned i = 0; i < 40; ++i) {
        unsigned x = i % 3 ? 0 : (i * 8) % 160, n = i % 3 ? W : 80;
        model_run(i * 977 % 17000);
        model_commit();
        memset(model.written, 0, sizeof model.written);
        CHECK(show_marks(i, x, n, 16));
        CHECK_EQ(model_tears(x, n), 0);
    }
    down();
}

/* With two strips, composing that is quicker than the wire adds no gap, so
 * the picture stays as fast as sweep.c counts on. */
static void composing_adds_no_gap(void)
{
    boot();
    CHECK(s3_display_start(arena, 2));
    for (unsigned i = 0; i < 24; ++i) {
        model_run(i * 977 % 17000);
        model_commit();
        memset(model.written, 0, sizeof model.written);
        CHECK(show(&scenes[0], 16, 600));
        CHECK_EQ(model_tears(0, W), 0);
        /* 240 columns take 13,056 us on the wire. */
        uint64_t us = (model.written[40 + W - 1][1] - model.written[40][0]) / s3_ticks_us;
        CHECK(us > 13000 && us < 13200);
    }
    down();
}

static void asks_the_sweep(void)
{
    boot();
    CHECK(s3_display_start(arena, 2));
    for (int line = 1; line <= 333; line += line == 1 ? 13 : 7)
        for (unsigned x = 0; x < W; x += 56) {
            model.line_stuck = line;
            int want = sweep_wait(line, (int)x, (int)(W - x));
            CHECK_EQ(s3_display_window(x, W - x), want);
        }
    /* A line that stands still holds a picture back three times. */
    model.line_stuck = 54;
    int us = sweep_wait(54, 0, W);
    CHECK(us > 0);
    CHECK_EQ(s3_display_window(0, W), us);
    for (unsigned i = 0; i < 10; ++i) /* asking early does not count */
        CHECK_EQ(s3_display_window(0, W), us);
    for (unsigned i = 0; i < 2; ++i) {
        model_run((uint32_t)us);
        CHECK_EQ(s3_display_window(0, W), us);
    }
    model_run((uint32_t)us);
    CHECK_EQ(s3_display_window(0, W), 0);
    CHECK_EQ(s3_display_window(0, W), us); /* and counts anew */
    /* A panel that answers nonsense is not waited for. */
    model.line_stuck = 700;
    CHECK_EQ(s3_display_window(0, W), 0);
    model.line_stuck = 0;
    down();
}

/* --- Start and stop ---------------------------------------------------------- */

static void stop_and_start(void)
{
    boot();
    for (unsigned i = 0; i < 4; ++i) {
        CHECK(s3_display_start(arena, 2 + i % 3));
        CHECK(!s3_display_start(arena, 2));
        CHECK_EQ(s3_panel_madctl(), 0x48);
        CHECK(show_marks(i, 0, W, 16));
        CHECK_EQ(wrong_marks(i, 0, W), 0);
        /* Stop with strips still queued: they are sent first. */
        CHECK(wait_window(8, 32));
        uint16_t *p = s3_display_strip();
        paint(p, 20 + i, 8, 16);
        CHECK(s3_display_send(16));
        p = s3_display_strip();
        paint(p, 20 + i, 24, 16);
        CHECK(s3_display_send(16));
        s3_display_stop();
        CHECK(!s3_display_failed());
        CHECK_EQ(wrong_marks(20 + i, 8, 32), 0);
        CHECK_EQ(s3_panel_madctl(), 0x6c);
        CHECK_EQ(model.dma[0x168 / 4], 0x3f);
        CHECK(!model.link.on);
        /* The memory is the caller's again. */
        memset(arena, 0x33, sizeof arena);
        refer(&scenes[i % SCENES]);
        today(&scenes[i % SCENES]);
        CHECK_EQ(differences(reference), 0);
        CHECK(!s3_display_strip());
        CHECK(!s3_display_poll());
        CHECK(s3_display_window(0, W) < 0);
    }
    down();
}

/* The pixels the probe reads back on the device. */
/* Half a picture is lent. No CPU has a strip out to be filled at that moment. */
static void lent_in_a_picture(void)
{
    boot();
    CHECK(!s3_display_lend());
    CHECK(s3_display_start(arena, 2));
    CHECK_EQ(s3_display_by_cpu(), refuse);
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(wait_window(0, W));
        for (unsigned x = 0; x < W; x += 16) {
            if (x == 160) {
                CHECK(s3_display_lend());
                s3_display_take();
            }
            uint16_t *p = wait_strip();
            assert(p);
            if (x < 160)
                CHECK(!s3_display_lend());
            paint(p, i, x, 16);
            CHECK(s3_display_send(16));
        }
        drain();
        s3_display_back(true);
        CHECK(!s3_display_failed());
        CHECK_EQ(wrong_marks(i, 0, W), 0);
    }
    /* Taken back in the middle: failed, and as good as new after that. */
    CHECK(wait_window(0, W));
    paint(wait_strip(), 5, 0, 16);
    CHECK(s3_display_send(16));
    CHECK(s3_display_lend());
    s3_display_back(false);
    CHECK(s3_display_failed());
    CHECK(!s3_display_lend());
    CHECK(s3_display_again());
    CHECK(show_marks(6, 0, W, 16));
    CHECK_EQ(wrong_marks(6, 0, W), 0);
    down();
}

static void reads_in_row_order(void)
{
    boot();
    CHECK(s3_display_start(arena, 2));
    CHECK(show_marks(1, 0, W, 16));
    s3_display_stop();
    static const struct { unsigned x, y; } at[] = {{0, 0}, {239, 0}, {0, 134}, {239, 134}, {97, 61}};
    for (unsigned i = 0; i < sizeof at / sizeof *at; ++i) {
        uint16_t p = mark(1, at[i].x, at[i].y);
        uint32_t raw = 0, r = p >> 11, g = p >> 5 & 63, b = p & 31;
        CHECK(s3_panel_read(at[i].x, at[i].y, &raw));
        CHECK_EQ(raw, (r << 1 | r >> 4) << 18 | g << 10 | (b << 1 | b >> 4) << 2);
    }
    down();
}

static void arguments(void)
{
    boot();
    /* Before the first start. */
    CHECK(s3_display_window(0, W) < 0);
    CHECK(!s3_display_strip());
    CHECK(!s3_display_send(16));
    CHECK(!s3_display_poll());
    CHECK(!s3_display_failed());
    unsigned commands = model.commands;
    s3_display_stop();
    CHECK_EQ(model.commands, commands);
    CHECK(!s3_display_start(NULL, 2));
    CHECK(!s3_display_start(arena + 8, 2));
    CHECK(!s3_display_start(arena, 1));
    CHECK(!s3_display_start(arena, 5));
    model.external = true;
    CHECK(!s3_display_start(arena, 2));
    model.external = false;
    CHECK(s3_display_start(arena, 2));
    static const struct { unsigned x, columns; } bad[] = {
        {0, 0}, {0, 12}, {0, 248}, {240, 8}, {233, 8}, {8, 240}, {0xfffffff8u, 16},
    };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i)
        CHECK(s3_display_window(bad[i].x, bad[i].columns) < 0);
    CHECK(!s3_display_send(16)); /* no strip taken */
    CHECK(s3_display_strip());
    CHECK(!s3_display_send(16)); /* no window */
    CHECK(wait_window(0, 8));
    CHECK(!s3_display_send(16)); /* more than the window takes */
    CHECK(!s3_display_send(0));
    CHECK(!s3_display_send(4));
    CHECK(s3_display_send(8));
    CHECK(s3_display_strip());
    CHECK(!s3_display_send(8)); /* the window is full */
    drain();
    CHECK(wait_window(0, W));
    CHECK(s3_display_strip());
    CHECK(!s3_display_send(24));
    CHECK(!s3_display_failed());
    down();
}

/* --- Faults ------------------------------------------------------------------ */

static bool send_one(void)
{
    if (!wait_window(0, W))
        return false;
    uint16_t *p = s3_display_strip();
    if (!p)
        return false;
    paint(p, 5, 0, 16);
    return s3_display_send(16);
}

/* The bits under `mask` as the failure found them, and where the wire was. */
static void kept(uint32_t spi_mask, uint32_t spi_want, uint32_t dma_mask, uint32_t dma_want,
                 bool on_wire)
{
    uint32_t spi = ~0u, dma = ~0u;
    CHECK_EQ(s3_display_fault(&spi, &dma), on_wire);
    CHECK_EQ(spi & spi_mask, spi_want);
    CHECK_EQ(dma & dma_mask, dma_want);
}

/* SPI_DMA_INT_RAW: starved, done. OUT_INT_RAW: EOF, descriptor error. */
enum { STARVED = MBIT(1), DONE = MBIT(12), END = MBIT(1), REFUSED = MBIT(2) };

/* Failed, quiet, and good again after a new start. */
static void failed_and_recovered(unsigned why)
{
    CHECK(s3_display_failed());
    CHECK_EQ(s3_display_error(), why);
    CHECK(!s3_display_poll());
    CHECK(!s3_display_strip());
    CHECK(!s3_display_send(16));
    CHECK(s3_display_window(0, W) < 0);
    model_commit();
    CHECK(!model.wire.on);
    CHECK(!model.link.on);
    CHECK(model.out & MBIT(M_CS - 32));
    model.stall = model.no_data = model.stuck_update = model.no_eof = false;
    model.dscr_error = model.starve_garbage = 0;
    CHECK(s3_display_start(arena, 2));
    CHECK(!s3_display_failed());
    kept(~0u, 0, ~0u, 0, false);
    CHECK(show_marks(6, 0, W, 16));
    CHECK_EQ(wrong_marks(6, 0, W), 0);
}

/* Microseconds of polling until the transfer is given up. */
static unsigned until_failed(void)
{
    uint64_t start = model.now;
    unsigned i = 0;
    while (s3_display_poll() && ++i < 5000)
        model_run(10);
    CHECK(s3_display_failed());
    return (unsigned)((model.now - start) / s3_ticks_us);
}

static void stalls(void)
{
    static const unsigned clocks[] = {40, 240};
    for (unsigned i = 0; i < 2; ++i) {
        s3_ticks_us = clocks[i];
        boot();
        CHECK(s3_display_start(arena, 2));
        CHECK(wait_window(0, W));
        model.stall = true;
        uint16_t *p = s3_display_strip();
        CHECK(p && s3_display_send(16));
        unsigned us = until_failed();
        CHECK(us > 9000 && us < 11500);
        failed_and_recovered(S3_DISPLAY_TIMEOUT);
        /* Stop alone gets out of a stall too. */
        CHECK(wait_window(0, W));
        model.stall = true;
        p = s3_display_strip();
        CHECK(p && s3_display_send(16));
        uint64_t start = model.now;
        s3_display_stop();
        CHECK(model.now - start < 12000u * s3_ticks_us);
        CHECK(s3_display_failed());
        model.stall = false;
        CHECK_EQ(s3_panel_madctl(), 0x6c);
        refer(&scenes[0]);
        today(&scenes[0]);
        CHECK_EQ(differences(reference), 0);
        /* A healthy strip that nobody polls for long is no stall. */
        CHECK(s3_display_start(arena, 2));
        CHECK(send_one());
        model_run(50000);
        CHECK(!s3_display_poll());
        CHECK(!s3_display_failed());
        down();
    }
    s3_ticks_us = 40;
}

static void dma_errors(void)
{
    boot();
    CHECK(s3_display_start(arena, 2));
    /* A descriptor the DMA refuses. */
    model.dscr_error = model.dma_transfers + 1;
    CHECK(send_one());
    CHECK(until_failed() < 1000);
    kept(DONE, 0, REFUSED, REFUSED, true);
    failed_and_recovered(S3_DISPLAY_DMA);
    /* The whole strip arrived and the DMA saw no end. */
    model.no_eof = true;
    CHECK(send_one());
    until_failed();
    kept(DONE | STARVED, DONE, END | REFUSED, 0, false);
    failed_and_recovered(S3_DISPLAY_DMA);
    /* The DMA never fills the FIFO: nothing goes on the wire. */
    CHECK(wait_window(0, W));
    model.no_data = true;
    unsigned transfers = model.dma_transfers;
    CHECK(s3_display_strip() && !s3_display_send(16));
    CHECK_EQ(model.dma_transfers, transfers);
    kept(DONE | STARVED, 0, ~0u, 0, false);
    failed_and_recovered(S3_DISPLAY_DMA);
    /* The data stops half way: SPI2 stops, or sends garbage. */
    for (unsigned garbage = 0; garbage < 2; ++garbage) {
        CHECK(send_one());
        model_run(400);
        model.starve_garbage = garbage ? model.dma_transfers : 0;
        model.no_data = true;
        if (garbage)
            model_run(2000); /* over before anyone looks */
        CHECK(until_failed() < 1000);
        kept(DONE | STARVED, garbage ? DONE | STARVED : STARVED, REFUSED, 0, !garbage);
        failed_and_recovered(S3_DISPLAY_UNDERRUN);
    }
    /* SPI2 does not take its configuration. */
    CHECK(wait_window(0, W));
    model.stuck_update = true;
    CHECK(s3_display_strip() && !s3_display_send(16));
    failed_and_recovered(S3_DISPLAY_SPI);
    s3_display_stop();
    model.stuck_update = true;
    CHECK(!s3_display_start(arena, 2));
    model.stuck_update = false;
    CHECK(s3_display_start(arena, 2));
    model.stuck_update = true;
    CHECK(s3_display_window(0, W) < 0);
    failed_and_recovered(S3_DISPLAY_SPI);
    down();
}

/* --- Shared with sound -------------------------------------------------------- */

/* A sound driver that is worse than i2s.c, which leaves the DMA's clock on:
 * start saves the two shared bits and sets them, stop puts them back. */
static struct { uint32_t gate, reset; } sound;

static void sound_start(void)
{
    model_commit();
    sound.gate = model.sys[0x1c / 4] & MBIT(6);
    sound.reset = model.sys[0x24 / 4] & MBIT(6);
    model.sys[0x1c / 4] |= MBIT(6);
    model.sys[0x24 / 4] &= ~MBIT(6);
}

static void sound_stop(void)
{
    model_commit();
    model.sys[0x24 / 4] = (model.sys[0x24 / 4] & ~MBIT(6)) | sound.reset;
    model.sys[0x1c / 4] = (model.sys[0x1c / 4] & ~MBIT(6)) | sound.gate;
    if (sound.reset)
        dma_defaults();
}

static bool dma_on(void)
{
    model_commit();
    return dma_powered();
}

static void shared_with_sound(void)
{
    boot();
    /* Sound first, the display after it, sound ends: between pictures and
     * between two strips of one. */
    CHECK(!dma_on());
    sound_start();
    CHECK(s3_display_start(arena, 2));
    CHECK(show_marks(1, 0, W, 16));
    sound_stop();
    CHECK(!dma_on());
    CHECK(show_marks(2, 0, W, 16));
    CHECK(!s3_display_failed());
    CHECK_EQ(wrong_marks(2, 0, W), 0);
    for (unsigned i = 0; i < 4; ++i) {
        CHECK(wait_window(0, 16));
        sound_start();
        sound.gate = sound.reset = 0;
        if (i & 1)
            sound.reset = MBIT(6);
        sound_stop();
        model.sys[0x1c / 4] &= ~MBIT(6); /* the clock too */
        uint16_t *p = s3_display_strip();
        paint(p, 3 + i, 0, 16);
        CHECK(s3_display_send(16));
        drain();
        CHECK(!s3_display_failed());
        CHECK_EQ(wrong_marks(3 + i, 0, 16), 0);
    }
    s3_display_stop();
    CHECK(dma_on());
    /* Sound starts while the display runs and outlives it. */
    model.sys[0x1c / 4] &= ~MBIT(6);
    model.sys[0x24 / 4] |= MBIT(6);
    CHECK(s3_display_start(arena, 2));
    sound_start();
    CHECK(show_marks(8, 0, W, 16));
    s3_display_stop();
    CHECK(dma_on());
    sound_stop(); /* it found them on */
    CHECK(dma_on());

    /* Sound ends under a strip on the wire. */
    for (unsigned way = 0; way < 4; ++way) {
        CHECK(s3_display_start(arena, 2));
        model.sys[0x1c / 4] &= ~MBIT(6);
        sound_start();
        CHECK(send_one());
        model_run(way < 3 ? 300 : 3000);
        if (way == 1) {
            sound.reset = MBIT(6);
            sound_stop();
            sound_start(); /* and another starts before anyone looks */
        } else if (way == 2) {
            sound.gate = MBIT(6);
            sound.reset = MBIT(6);
            sound_stop();
        } else {
            sound_stop();
        }
        model_commit();
        CHECK(until_failed() < 200);
        /* The last way is noticed after the end, the others under the strip. */
        kept(DONE | STARVED, way < 3 ? 0 : DONE, REFUSED, 0, way < 3);
        failed_and_recovered(S3_DISPLAY_LOST);
        s3_display_stop();
    }
    down();
}

/* --- Without the DMA --------------------------------------------------------- */

enum { NONE, LOSE, STARVE, STUCK };

/* One picture of marks, with `fault` under strip `k`. True if it went out. */
static bool attempt(unsigned picture, unsigned k, int fault)
{
    if (!wait_window(0, W))
        return false;
    for (unsigned i = 0; i < W / 16; ++i) {
        uint16_t *p = wait_strip();
        if (!p)
            break;
        paint(p, picture, i * 16, 16);
        bool strikes = fault != NONE && i == k;
        if (strikes) {
            drain(); /* so that this strip starts at once */
            model.cpu_stall = fault == STUCK;
        }
        if (!s3_display_send(16))
            break;
        if (strikes && fault == LOSE) {
            model_commit();
            model.sys[0x1c / 4] &= ~MBIT(6);
        }
        if (strikes && fault == STARVE) {
            model_run(100);
            model.no_data = true;
            model_run(100);
        }
    }
    drain();
    model.no_data = model.cpu_stall = false;
    return !s3_display_failed();
}

/* The whole glass, after nothing but noise on it. */
static void shows(unsigned picture)
{
    scribble_panel();
    CHECK(attempt(picture, 0, NONE));
    CHECK_EQ(wrong_marks(picture, 0, W), 0);
}

static bool slow_bus(void)
{
    model_commit();
    return model.spi[0x0c / 4] == (MBIT(12) | 1) && !(model.spi[0x30 / 4] & MBIT(28));
}

static void one_failure_keeps_the_dma(void)
{
    boot();
    CHECK(!s3_display_again()); /* not started */
    CHECK(s3_display_start(arena, 2));
    CHECK(!s3_display_again()); /* nothing failed */
    shows(1);
    CHECK(!s3_display_again());
    static const unsigned at[] = {0, 7, 14};
    for (unsigned i = 0; i < 6; ++i) {
        CHECK(!attempt(2, at[i % 3], i % 2 ? STARVE : LOSE));
        CHECK(s3_display_again());
        CHECK(!s3_display_by_cpu());
        CHECK(!s3_display_failed());
        shows(3 + i); /* a whole picture ends the row */
    }
    CHECK(!s3_display_by_cpu());
    CHECK(model.dma_transfers > 90);
    /* A start that fails leaves nothing to draw on. */
    CHECK(!attempt(9, 0, LOSE));
    model.stuck_update = true;
    CHECK(!s3_display_again());
    model.stuck_update = false;
    down();
}

static void two_in_a_row(void)
{
    static const unsigned at[][2] = {{0, 7}, {7, 14}, {14, 0}, {0, 14}};
    for (unsigned i = 0; i < 4; ++i) {
        boot();
        CHECK(s3_display_start(arena, 2 + i % 3));
        shows(1);
        CHECK(!attempt(2, at[i][0], LOSE));
        CHECK(!s3_display_by_cpu());
        CHECK(s3_display_again());
        CHECK(!attempt(2, at[i][1], STARVE));
        CHECK_EQ(s3_display_error(), S3_DISPLAY_UNDERRUN);
        CHECK(s3_display_by_cpu());
        kept(DONE | STARVED, STARVED, REFUSED, 0, true);
        unsigned touches = model.dma_touches, transfers = model.dma_transfers;
        CHECK(s3_display_again());
        CHECK(s3_display_by_cpu() && !s3_display_failed());
        kept(DONE | STARVED, STARVED, REFUSED, 0, true); /* still there to print */
        CHECK_EQ(s3_panel_madctl(), 0x48);
        shows(3); /* the third drawing */
        CHECK(slow_bus());
        CHECK(selected() == false);
        /* A line that stands still would hold back a picture on the DMA's way. */
        model.line_stuck = 54;
        CHECK_EQ(s3_display_window(0, W), 0);
        model.line_stuck = 0;
        /* For good: over a stop and a start, which clears the kept bits. */
        s3_display_stop();
        CHECK(!s3_display_failed());
        refer(&scenes[0]);
        today(&scenes[0]);
        CHECK_EQ(differences(reference), 0);
        CHECK(s3_display_start(arena, 2));
        CHECK(s3_display_by_cpu());
        kept(~0u, 0, ~0u, 0, false);
        shows(4);
        s3_display_stop();
        CHECK_EQ(model.dma_touches, touches);
        CHECK_EQ(model.dma_transfers, transfers);
        down();
    }
    /* The row goes on over a stop and a start of the caller's own. */
    boot();
    CHECK(s3_display_start(arena, 2));
    CHECK(!attempt(1, 3, STARVE));
    s3_display_stop();
    CHECK(!s3_display_again()); /* stopped: the memory is the caller's */
    CHECK(s3_display_start(arena, 2));
    CHECK(!s3_display_by_cpu());
    CHECK(!attempt(1, 3, LOSE));
    CHECK(s3_display_by_cpu());
    CHECK(s3_display_start(arena, 2));
    shows(2);
    down();
}

static void fails_by_the_cpu_too(void)
{
    boot();
    CHECK(s3_display_start(arena, 2));
    CHECK(!attempt(1, 0, LOSE));
    CHECK(s3_display_again());
    CHECK(!attempt(1, 0, LOSE));
    CHECK(s3_display_again());
    for (unsigned k = 0; k < 15; k += 7) {
        uint64_t before = model.now;
        CHECK(!attempt(2, k, STUCK));
        CHECK(model.now - before < 60000u * s3_ticks_us);
        CHECK_EQ(s3_display_error(), S3_DISPLAY_SPI);
        CHECK(!selected() && !model.wire.on);
        CHECK(!s3_display_again());
        kept(DONE | STARVED, 0, ~0u, 0, true); /* the DMA's failure, not this one */
        CHECK(s3_display_start(arena, 2)); /* the next one clears them */
        shows(3);
        /* Put a DMA failure's values back for the next round. */
        s3_display_reboot();
        CHECK(s3_display_start(arena, 2));
        CHECK(!attempt(1, 0, LOSE));
        CHECK(s3_display_again());
        CHECK(!attempt(1, 0, LOSE));
        CHECK(s3_display_again());
    }
    /* A command that fails. */
    model.stuck_update = true;
    CHECK(s3_display_window(0, W) < 0);
    model.stuck_update = false;
    CHECK(!s3_display_again());
    down();
}

static void no_dma_at_all(void)
{
    refuse = true;
    same_picture_as_today();
    part_of_a_picture();
    slower_than_the_wire();
    boot();
    CHECK(s3_display_start(arena, 2));
    CHECK(s3_display_by_cpu());
    CHECK(slow_bus());
    unsigned touches = model.dma_touches;
    shows(1);
    CHECK(!s3_display_again());
    s3_display_stop();
    model.refused = false; /* a DMA that works again changes nothing */
    CHECK(s3_display_start(arena, 2));
    CHECK(s3_display_by_cpu());
    shows(2);
    CHECK(slow_bus());
    s3_display_stop();
    CHECK_EQ(model.dma_touches, touches);
    down();
    refuse = false;
}

/* No glass to look at: the writes go nowhere. */
static void like_an_emulator(void)
{
    boot();
    model.emulator = true;
    uint64_t start = model.now;
    unsigned transfers = model.transfers;
    CHECK(s3_display_start(arena, 2));
    CHECK(s3_display_by_cpu());
    for (unsigned i = 0; i < 3; ++i)
        CHECK(attempt(i, 0, NONE));
    s3_display_stop();
    CHECK(!s3_display_failed());
    CHECK(model.now - start < 50000u * s3_ticks_us);
    CHECK_EQ(model.transfers, transfers); /* nothing reached SPI2 */
    healthy();
}

/* --- show.c ----------------------------------------------------------------- */

/* The desktop's side of show.c: a prepared scene. The previews run the real
 * one through this model, tests/show_panel.c. */
static const gfx_scene_t *prepared;
static unsigned piece, composed, commands_before, early_window;

unsigned s3_strip_piece(void)
{
    return prepared ? piece : 0;
}

void s3_strip(const desktop_t *d, unsigned x, unsigned columns, uint16_t *out)
{
    (void)d;
    CHECK(prepared && columns == piece);
    if (!composed++)
        early_window += model.commands != commands_before;
    if (prepared)
        gfx_stream(prepared, (int)x, (int)columns, out);
}

uint32_t s3_picture_crc(const desktop_t *d, uint16_t *strip)
{
    s3_strip(d, 0, piece, strip);
    return 0x12345678;
}

static bool present(void)
{
    composed = 0;
    commands_before = model.commands;
    return s3_show(NULL);
}

static void shows_a_prepared_picture(void)
{
    boot();
    for (unsigned s = 0; s < SCENES; ++s) {
        for (piece = 8; piece <= 16; piece += 8) {
            refer(&scenes[s]);
            prepared = &scenes[s];
            CHECK(s3_show_start());
            scribble_panel();
            CHECK(present());
            CHECK_EQ(composed, W / piece);
            CHECK_EQ(differences(reference), 0);

            /* A strip that fails, the first, a middle and the last one: all
             * are composed again. A picture that arrives keeps the DMA. */
            static const unsigned at[] = {1, 8, 15};
            for (unsigned i = 0; i < 3; ++i) {
                model.dscr_error = model.dma_transfers + at[i];
                scribble_panel();
                CHECK(present());
                CHECK(composed > W / piece);
                CHECK_EQ(differences(reference), 0);
                CHECK(!s3_display_by_cpu());
            }

            /* s3_picture_crc gets a strip between pictures. */
            unsigned transfers = model.transfers;
            composed = 0;
            commands_before = model.commands;
            CHECK_EQ(s3_show_crc(NULL), 0x12345678);
            CHECK_EQ(composed, 1);
            CHECK_EQ(model.transfers, transfers);

            prepared = NULL; /* Nothing to show: the panel keeps the picture. */
            transfers = model.transfers;
            CHECK(present());
            CHECK_EQ(composed, 0);
            CHECK_EQ(model.transfers, transfers);
            CHECK_EQ(differences(reference), 0);
            down();
        }
    }
    CHECK_EQ(early_window, 0); /* The first strip before the window. */

    /* Two failed pictures in a row: the CPU sends the third try. */
    piece = 8;
    boot();
    refer(&scenes[0]);
    prepared = &scenes[0];
    CHECK(s3_show_start());
    model.stall = true;
    scribble_panel();
    CHECK(present());
    CHECK(s3_display_by_cpu());
    CHECK_EQ(differences(reference), 0);
    /* And when that fails too, show says so. */
    model.cpu_stall = true;
    CHECK(!present());
    CHECK(s3_display_failed());
    healthy();
}

int main(void)
{
    boot_screen();
    fill_layers();
    same_picture_as_today();
    part_of_a_picture();
    strips_wait_their_turn();
    slower_than_the_wire();
    without_tearing();
    composing_adds_no_gap();
    asks_the_sweep();
    stop_and_start();
    lent_in_a_picture();
    reads_in_row_order();
    arguments();
    stalls();
    dma_errors();
    shared_with_sound();
    one_failure_keeps_the_dma();
    two_in_a_row();
    fails_by_the_cpu_too();
    no_dma_at_all();
    like_an_emulator();
    shows_a_prepared_picture();
    TEST_END();
}
