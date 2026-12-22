/* Display probe, RAM only. See README.md.
 *
 * Draws with s3_panel_draw and with display.c, reads pixels and the scan line
 * back and times both. Only SPI2, GDMA channel 1, the panel's pads and the
 * backlight are used. No flash, no sound, no lock bit: a reset puts the chip
 * back as it was. */
#include <stddef.h>
#include <stdint.h>
#include "clock.h"
#include "display.h"
#include "panel.h"
#include "usb.h"
#include "gfx/stream.h"

#define REG(a) (*(volatile uint32_t *)(a))
#define BIT(n) (1u << (n))

enum { W = GFX_W, H = GFX_H, PICTURES = 60, BY_CPU = 20, SAMPLES = 400 };
#ifdef S3_CLOCK_SWITCH
unsigned s3_ticks_us = 40;
#endif
#define US s3_ticks_us

enum { ARENA = S3_DISPLAY_STRIPS * S3_DISPLAY_STRIP };
#ifdef STRIPS_AT /* A place outside the image, build.sh. */
#define arena ((uint8_t *)STRIPS_AT)
_Static_assert((STRIPS_AT >= 0x3FC88000 && STRIPS_AT + ARENA <= 0x3FC90000) ||
               (STRIPS_AT >= 0x3FCF0000 && STRIPS_AT + ARENA <= 0x3FCF8000), "a range nothing else uses");
#else
static _Alignas(16) uint8_t arena[ARENA];
#endif
static _Alignas(16) uint8_t white[W / 2 * GFX_ROWS];
static uint16_t pixels[W * H], art[64 * 64];

/* --- Output ---------------------------------------------------------------- */

static char text[256];
static unsigned used, lines;

static void add(const char *s)
{
    while (*s && used < sizeof text - 2)
        text[used++] = *s++;
}

static void hex(uint32_t v, unsigned digits)
{
    while (digits--)
        if (used < sizeof text - 2)
            text[used++] = "0123456789abcdef"[v >> (4 * digits) & 15];
}

static void begin(const char *tag)
{
    used = 0;
    add("#");
    hex(lines++, 2);
    add(" ");
    add(tag);
}

static void word(const char *key, const char *value)
{
    add(" ");
    add(key);
    add("=");
    add(value);
}

static void num(const char *key, uint32_t value)
{
    add(" ");
    add(key);
    add("=");
    hex(value, 8);
}

static void end(void)
{
    text[used++] = '\n';
    text[used] = 0;
    usb_send(text);
}

/* Printed before a step that could hang, so the last line says where. */
static void stage(const char *what)
{
    begin("stage");
    word("at", what);
    end();
}

static void done(void)
{
    used = 0;
    add("@done");
    num("lines", lines);
    end();
}

static void stop(const char *reason)
{
    begin("abort");
    word("reason", reason);
    end();
    done();
    for (;;)
        s3_ram_progress();
}

static uint32_t ccount(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v));
    return v;
}

static void sleep_us(uint32_t us)
{
    uint32_t start = ccount();
    while (ccount() - start < us * US)
        s3_ram_progress();
}

static int way = -1; /* the last reported: 0 the DMA's, 1 the CPU's */

static void report_way(const char *at)
{
    way = s3_display_by_cpu();
    begin("way");
    word("at", at);
    num("cpu", (uint32_t)way);
    end();
}

/* A line when the driver has changed its way. */
static void watch(void)
{
    if (way >= 0 && s3_display_by_cpu() != way)
        report_way("change");
}

/* --- Pictures --------------------------------------------------------------- */

/* Black with a block of its own colour in each corner. */
static uint16_t corner_pixel(unsigned x, unsigned y)
{
    if (x >= 8 && x < W - 8)
        return 0;
    if (y < 8)
        return x < 8 ? 0xffff : 0xf800;
    if (y >= H - 8 && y < H)
        return x < 8 ? 0x07e0 : 0x001f;
    return 0;
}

static void corner_strip(uint16_t *strip, unsigned x)
{
    for (unsigned i = 0; i < S3_DISPLAY_COLUMNS; ++i)
        for (unsigned y = 0; y < GFX_ROWS; ++y)
            strip[i * GFX_ROWS + y] = corner_pixel(x + i, y);
}

static const gfx_backdrop_t backdrop = {{
    {{200, 40, 40}, {40, 200, 40}, {40, 40, 200}, {200, 200, 40}, {40, 200, 200}},
    {{10, 90, 160}, {160, 10, 90}, {90, 160, 10}, {250, 128, 0}, {0, 128, 250}},
    {{90, 90, 90}, {0, 0, 0}, {128, 128, 128}, {64, 64, 200}, {200, 64, 64}},
}};
/* As home with a card: the computed background, two pictures and the system
 * layer. */
static const gfx_picture_t cards[] = {
    {{.w = 64, .h = 64, .stride = 64, .pixels = art}, 16, 40, GFX_FX(12), 0},
    {{.w = 64, .h = 64, .stride = 64, .pixels = art}, 196, 40, GFX_FX(12), 24},
};
static const gfx_scene_t scene = {
    .backdrop = &backdrop, .pictures = cards, .picture_count = 2, .white = white,
};

static void fill_layers(void)
{
    for (unsigned y = 0; y < 64; ++y)
        for (unsigned x = 0; x < 64; ++x)
            art[y * 64 + x] = (uint16_t)(x << 11 | y << 5 | (x ^ y) >> 1);
    /* Bars of white where home has its clock and lines of text. */
    for (unsigned y = 12; y < 124; ++y)
        for (unsigned x = 0; x < W / 2; ++x)
            white[y * (W / 2) + x] = (y % 24 < 10 && x % 9 < 6 && x > 45) ? 0xff : 0;
}

/* --- Drawing ----------------------------------------------------------------- */

enum { CORNERS, REAL, PLAIN };

typedef struct {
    uint32_t total, longest, waited, composed, refresh, asked, at_once, window_longest, errors, last_error;
} tally_t;

static void compose(int what, uint16_t *strip, unsigned x, uint16_t colour)
{
    if (what == REAL) {
        /* Eight columns at a time and a look at the wire between. */
        gfx_stream(&scene, (int)x, 8, strip);
        s3_display_poll();
        gfx_stream(&scene, (int)x + 8, 8, strip + 8 * GFX_ROWS);
    } else if (what == CORNERS) {
        corner_strip(strip, x);
    } else {
        for (unsigned i = 0; i < S3_DISPLAY_COLUMNS * GFX_ROWS; ++i)
            strip[i] = colour;
    }
}

/* The next strip, filled. NULL if the display failed. */
static uint16_t *filled(int what, unsigned x, uint16_t colour, tally_t *t)
{
    uint32_t before = ccount();
    uint16_t *strip;
    while (!(strip = s3_display_strip()) && !s3_display_failed()) {}
    t->waited += ccount() - before;
    if (!strip)
        return 0;
    before = ccount();
    compose(what, strip, x, colour);
    t->composed += ccount() - before;
    return strip;
}

/* One picture of `columns` from `x`. PLAIN fills with `colour`. */
static void picture(int what, unsigned x, unsigned columns, uint16_t colour, tally_t *t)
{
    /* The first strip is ready before the window is asked for. */
    if (!filled(what, x, colour, t))
        goto failed;
    uint32_t began = ccount(), first = 1;
    int us;
    for (;;) {
        uint32_t before = ccount();
        us = s3_display_window(x, columns);
        uint32_t spent = ccount() - before;
        if (first) {
            ++t->asked;
            t->at_once += us == 0;
            first = 0;
        }
        if (us == 0 && spent > t->window_longest)
            t->window_longest = spent;
        if (us <= 0 || ccount() - began > 1000000u * US)
            break;
        sleep_us((uint32_t)us);
    }
    if (us)
        goto failed;
    uint32_t start = ccount();
    t->refresh += start - began;
    for (unsigned at = 0; at < columns; at += S3_DISPLAY_COLUMNS) {
        if (at && !filled(what, x + at, colour, t))
            goto failed;
        unsigned n = columns - at < S3_DISPLAY_COLUMNS ? columns - at : S3_DISPLAY_COLUMNS;
        if (!s3_display_send(n))
            goto failed;
    }
    {
        uint32_t before = ccount();
        while (s3_display_poll()) {}
        t->waited += ccount() - before;
    }
    if (s3_display_failed())
        goto failed;
    uint32_t spent = ccount() - start;
    t->total += spent;
    if (spent > t->longest)
        t->longest = spent;
    watch();
    s3_ram_progress();
    return;
failed:
    ++t->errors;
    t->last_error = s3_display_error() ? s3_display_error() : 0x100;
    watch();
    s3_ram_progress();
}

/* After a line that reports a failed picture: the driver's failure as it was
 * before the resets. */
static void report_fault(const char *at)
{
    if (!s3_display_failed())
        return;
    uint32_t spi, dma;
    bool wire = s3_display_fault(&spi, &dma);
    begin("fault");
    word("at", at);
    num("code", s3_display_error());
    num("spi", spi);
    num("dma", dma);
    num("wire", wire);
    end();
}

static void clear(void)
{
    for (unsigned i = 0; i < W * H; ++i)
        pixels[i] = 0;
    if (!s3_panel_draw(pixels))
        stop("draw");
}

/* --- Reading back ------------------------------------------------------------ */

static const struct {
    const char *name;
    uint8_t x, y;
} points[] = {{"tl", 2, 2}, {"tr", 237, 2}, {"bl", 2, 132}, {"br", 237, 132}, {"mid", 120, 67}};

static void read_points(const char *phase)
{
    for (unsigned i = 0; i < sizeof points / sizeof *points; ++i) {
        uint32_t raw = 0xffffffff;
        if (!s3_panel_read(points[i].x, points[i].y, &raw))
            raw = 0xffffffff;
        begin("pixel");
        word("phase", phase);
        word("at", points[i].name);
        num("raw", raw);
        end();
    }
}

static void start_display(unsigned strips)
{
    if (!s3_display_start(arena, strips))
        stop("start");
}

/* --- Steps ------------------------------------------------------------------- */

static void scan_lines(void)
{
    stage("scan");
    uint32_t low = ~0u, high = 0, ones = 0, bad = 0, spent = 0, longest = 0;
    for (unsigned i = 0; i < SAMPLES; ++i) {
        uint32_t before = ccount();
        uint32_t line = s3_panel_register(0x45, 17) & 0xffff;
        uint32_t took = ccount() - before;
        spent += took;
        longest = took > longest ? took : longest;
        if (line == 1) {
            ++ones;
        } else if (line < 14 || line > 333) {
            ++bad;
        } else {
            low = line < low ? line : low;
            high = line > high ? line : high;
        }
        s3_ram_progress();
    }
    begin("scan");
    num("n", SAMPLES);
    num("min", low);
    num("max", high);
    num("ones", ones);
    num("bad", bad);
    num("read", spent / SAMPLES);
    num("longest", longest);
    end();
    /* Lines gone by in about 5 ms. The pause between frames counts as 24,
     * so both ends must be outside it. */
    for (unsigned i = 0, good = 0; i < 20 && good < 3; ++i) {
        s3_panel_register(0x45, 17);
        uint32_t a = s3_panel_register(0x45, 17) & 0xffff, from = ccount();
        sleep_us(5000);
        s3_panel_register(0x45, 17);
        uint32_t b = s3_panel_register(0x45, 17) & 0xffff, took = ccount() - from;
        if (a < 14 || a > 333 || b < 14 || b > 333)
            continue;
        ++good;
        /* Lines 0 to 319 are 14 to 333; the pause is 24 more. */
        begin("rate");
        num("lines", (b + 344 - a) % 344);
        num("cycles", took);
        end();
    }
}

static void timed(const char *what, int kind, unsigned strips)
{
    stage(what);
    tally_t t = {0};
    start_display(strips);
    for (unsigned i = 0; i < PICTURES; ++i) {
        picture(kind, 0, W, 0, &t);
        if (t.errors)
            break;
        sleep_us(i * 977 % 9000); /* every phase of the refresh */
    }
    begin("time");
    word("what", what);
    num("strips", strips);
    num("n", t.asked);
    num("atonce", t.at_once);
    num("total", t.total);
    num("longest", t.longest);
    num("waited", t.waited);
    num("composed", t.composed);
    num("refresh", t.refresh);
    num("window", t.window_longest);
    num("errors", t.errors);
    num("error", t.last_error);
    end();
    report_fault(what);
    begin("int");
    word("what", what);
    num("spi", REG(0x6002403c));
    num("dma", REG(0x6003f128));
    end();
    s3_display_stop();
}

/* A part of the picture, read on both sides of both edges. */
static void part(void)
{
    stage("part");
    clear();
    tally_t t = {0};
    start_display(2);
    picture(PLAIN, 96, 48, 0xffff, &t);
    s3_display_stop();
    static const uint8_t at[] = {95, 96, 143, 144};
    begin("part");
    num("errors", t.errors);
    static const char *const keys[] = {"before", "first", "last", "after"};
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t raw = 0xffffffff;
        if (!s3_panel_read(at[i], 67, &raw))
            raw = 0xffffffff;
        num(keys[i], raw);
    }
    end();
    report_fault("part");
}

static void dma_off(void)
{
    REG(0x600c001c) &= ~BIT(6);
    REG(0x600c0024) |= BIT(6);
}

/* A DMA clock switched off under the first strip of a picture. True if the
 * strip was sent and the picture failed. */
static bool strike(uint32_t *took)
{
    int us = 0;
    for (unsigned i = 0; i < 100 && (us = s3_display_window(0, W)) > 0; ++i)
        sleep_us((uint32_t)us);
    uint16_t *strip = s3_display_strip();
    if (us || !strip)
        stop("window");
    corner_strip(strip, 0);
    uint32_t from = ccount();
    bool sent = s3_display_send(16);
    dma_off();
    while (s3_display_poll() && ccount() - from < 100000u * US) {}
    *took = (ccount() - from) / US;
    return sent && s3_display_failed();
}

static void losses(void)
{
    /* As another user of the DMA that turns it off between two pictures. */
    stage("loss-idle");
    clear();
    tally_t t = {0};
    start_display(2);
    picture(CORNERS, 0, W, 0, &t);
    dma_off();
    picture(CORNERS, 0, W, 0, &t);
    begin("loss");
    word("when", "idle");
    num("errors", t.errors);
    num("error", t.last_error);
    num("us", 0);
    end();
    report_fault("idle");
    s3_display_stop();
    /* Under a strip on the wire. */
    stage("loss-flight");
    start_display(2);
    uint32_t took;
    bool failed = strike(&took);
    begin("loss");
    word("when", "flight");
    num("errors", failed);
    num("error", s3_display_error());
    num("us", took);
    end();
    report_fault("flight");
    stage("recover");
    clear();
    tally_t again = {0};
    start_display(2);
    picture(CORNERS, 0, W, 0, &again);
    s3_display_stop();
    begin("loss");
    word("when", "after");
    num("errors", again.errors);
    num("error", again.last_error);
    num("us", 0);
    end();
    report_fault("after");
    read_points("recovered");
}

/* Today's drawing of a plain picture, at the same clock as the CPU's way. */
static void time_draw(void)
{
    uint32_t total = 0, longest = 0, errors = 0, n = 0;
    clear();
    for (; n < BY_CPU && !errors; ++n) {
        uint32_t before = ccount();
        errors += !s3_panel_draw(pixels);
        uint32_t spent = ccount() - before;
        total += spent;
        longest = spent > longest ? spent : longest;
        s3_ram_progress();
    }
    begin("time");
    word("what", "draw");
    num("n", n);
    num("total", total);
    num("longest", longest);
    num("errors", errors);
    end();
}

/* Plain pictures by the CPU, only the sending timed. The arena's two strips
 * are already of one colour. */
static void time_by_cpu(void)
{
    uint32_t total = 0, longest = 0, errors = 0, n = 0;
    start_display(2);
    tally_t fill = {0};
    picture(PLAIN, 0, W, 0, &fill);
    for (; n < BY_CPU && !fill.errors && !errors; ++n) {
        uint32_t before = ccount();
        errors += s3_display_window(0, W) != 0;
        for (unsigned x = 0; x < W && !errors; x += S3_DISPLAY_COLUMNS)
            errors += !s3_display_strip() || !s3_display_send(S3_DISPLAY_COLUMNS);
        while (s3_display_poll()) {}
        uint32_t spent = ccount() - before;
        total += spent;
        longest = spent > longest ? spent : longest;
        s3_ram_progress();
    }
    begin("time");
    word("what", "cpu");
    num("strips", 2);
    num("n", n);
    num("total", total);
    num("longest", longest);
    num("errors", errors + fill.errors);
    num("error", s3_display_error());
    end();
    report_fault("cpu");
    s3_display_stop();
}

/* Two losses in a row, each followed by s3_display_again: from then on the
 * CPU sends. For good, so this comes last. */
static void cpu_way(void)
{
    stage("cpu");
    start_display(2);
    uint32_t took;
    uint32_t lost1 = strike(&took) ? s3_display_error() : 0;
    report_fault("cpu1");
    bool again1 = s3_display_again(), early = s3_display_by_cpu();
    watch();
    uint32_t lost2 = again1 && strike(&took) ? s3_display_error() : 0;
    report_fault("cpu2");
    bool again2 = s3_display_again(), bycpu = s3_display_by_cpu();
    watch();
    s3_display_stop();
    clear();
    tally_t t = {0};
    start_display(2);
    picture(CORNERS, 0, W, 0, &t);
    s3_display_stop();
    begin("cpu");
    num("lost1", lost1);
    num("again1", again1);
    num("early", early);
    num("lost2", lost2);
    num("again2", again2);
    num("bycpu", bycpu);
    num("errors", t.errors);
    num("error", t.last_error);
    end();
    read_points("cpu");
    time_by_cpu();
}

void probe(unsigned entry);
void probe(unsigned entry)
{
    (void)entry;
    s3_ram_progress();
    usb_send("@display\n");
#ifdef S3_CLOCK_SWITCH
    s3_ticks_us = s3_clock_start();
#endif
    uint32_t sys = REG(0x600c0060), cpu = REG(0x600c0010);
    begin("chip");
    num("reset", REG(0x60008038) & 63);
    num("sysclk", sys);
    num("cpuper", cpu);
    num("mhz", s3_clock_mhz(sys, cpu));
    num("strips", (uint32_t)(uintptr_t)arena);
    end();
#ifdef S3_CLOCK_SWITCH
    if (US != 240)
#else
    if (s3_clock_mhz(sys, cpu) != US)
#endif
        stop("clock");
    stage("panel");
    if (!s3_panel_init())
        stop("panel");
    begin("panel");
    num("id", s3_panel_probe());
    num("madctl", s3_panel_madctl());
    end();
    fill_layers();

    /* What the known path leaves in the panel. */
    stage("reference");
    time_draw();
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x)
            pixels[y * W + x] = corner_pixel(x, y);
    if (!s3_panel_draw(pixels))
        stop("draw");
    s3_panel_light(255);
    read_points("reference");
    sleep_us(500000);

    /* The same picture in strips, on a cleared panel. */
    stage("strips");
    clear();
    tally_t t = {0};
    start_display(2);
    begin("panel");
    num("id", s3_panel_probe());
    num("madctl", s3_panel_madctl());
    end();
    picture(CORNERS, 0, W, 0, &t);
    sleep_us(500000);
    s3_display_stop();
    begin("corners");
    num("errors", t.errors);
    num("error", t.last_error);
    end();
    report_fault("corners");
    report_way("first");
    read_points("strips");

    part();
    scan_lines();
    for (unsigned strips = 2; strips <= 4; ++strips)
        timed("trivial", PLAIN, strips);
    for (unsigned strips = 2; strips <= 4; ++strips)
        timed("real", REAL, strips);
    losses();

    stage("restored");
    begin("panel");
    num("id", s3_panel_probe());
    num("madctl", s3_panel_madctl());
    end();
    report_way("last");
    cpu_way();
    done();
}
