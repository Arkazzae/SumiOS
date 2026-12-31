/* The host test's board: SYSTEM, GPIO, SPI2, GDMA channel 1 and an
 * ST7789V2 with its own 240 x 320 memory behind them. panel.c and display.c
 * see only the hooks at the top. One test file defines DISPLAY_MODEL and
 * gets the model itself.
 *
 * Registers are memory. A write takes effect at the next access, which is
 * enough for one cooperative caller. Time passes on every access and on
 * model_run(). The DMA reads the strip while time passes, so a write into a
 * strip on the wire changes what arrives. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

volatile uint32_t *model_register(uint32_t address);
uint32_t model_cycles(void);
uint32_t model_address(const void *p); /* an address as the DMA gets it */
bool model_internal(const void *p, size_t n);

#define REG(a) (*model_register(a))
static inline uint32_t cycles(void) { return model_cycles(); }

#ifdef DISPLAY_MODEL
#include "../clock.h"
#include "../boot/loader/screen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

volatile uint32_t s3_panel_handoff;

#define MBIT(n) (1u << (n))
enum {
    M_LINES = 320, M_COLUMNS = 240, M_FIFO = 64,
    M_RST = 33, M_DC, M_SDA, M_SCK, M_CS, M_LIGHT,
    M_FRAME_US = 16812,
};
typedef struct { uint32_t flags, address, next; } model_descriptor_t;

static struct {
    /* Registers. */
    uint32_t sys[16], gpio[0x600 / 4], mux[64], spi[0x100 / 4], dma[0x400 / 4], ledc[0x100 / 4];
    uint32_t pending;  /* the address of the last access, 0 for none */
    uint32_t spare, found; /* the DMA reset bits as the last access saw them */
    uint32_t out, enable; /* pins 32 and up */
    /* Time, in CPU cycles. */
    uint64_t now, budget;
    /* The wire. */
    struct {
        bool on, dma;
        uint64_t last;
        uint32_t total, sent, fetched, per_byte, rest;
        uint8_t fifo[M_FIFO], cpu[64];
    } wire;
    /* The DMA channel. */
    struct {
        bool on;
        const model_descriptor_t *next;
        const uint8_t *data, *copy;
        uint32_t left;
        bool eof;
    } link;
    uint8_t snapshot[8192];
    uint32_t snapped, snap_at;
    /* The panel. */
    uint16_t memory[M_LINES][M_COLUMNS];
    uint64_t written[M_LINES][2]; /* first and last pixel write of a window */
    uint8_t madctl, ramctrl2, command, params[16];
    unsigned count, xs, xe, ys, ye, x, y;
    int half;
    bool writing;
    /* The bit-banged serial port of the panel. */
    unsigned in_bits, in_byte, out_bits;
    uint64_t out_value;
    bool reading, sda_in;
    uint32_t latched_line;
    /* Addresses given to the DMA. */
    const void *known[64];
    unsigned knows;
    /* Injected faults. */
    /* Boards without a DMA: one that never takes its setup, and one like an
     * emulator where SPI2, the DMA and its clock read zero. */
    bool refused, emulator, cpu_stall; /* cpu_stall: a 64 byte burst never ends */
    unsigned dma_touches;
    bool stall, stuck_update, external, no_data, no_eof;
    unsigned dscr_error, starve_garbage; /* the DMA transfer to break, 1 based */
    int line_stuck;
    /* What the test looks at. */
    unsigned transfers, dma_transfers, commands, errors, torn, touched0, dma_pulses;
    const uint8_t *last_buffer;
    const uint8_t *order[512];
    char why[128];
} model;

static void model_error(const char *what)
{
    if (!model.errors++)
        snprintf(model.why, sizeof model.why, "%s", what);
}

uint32_t model_address(const void *p)
{
    unsigned i = 0;
    while (i < model.knows && model.known[i] != p)
        ++i;
    if (i == model.knows) {
        if (model.knows == sizeof model.known / sizeof *model.known) {
            /* Descriptors are few, buffers change with every test. */
            model.knows = 0;
            i = 0;
        }
        model.known[model.knows++] = p;
    }
    return (uint32_t)(uintptr_t)p;
}

static const void *model_resolve(uint32_t address, uint32_t mask)
{
    for (unsigned i = model.knows; i--;)
        if (!(((uint32_t)(uintptr_t)model.known[i] ^ address) & mask))
            return model.known[i];
    return NULL;
}

bool model_internal(const void *p, size_t n)
{
    (void)p;
    (void)n;
    return !model.external;
}

/* --- The panel ---------------------------------------------------------- */

static void panel_pixel(uint16_t pixel)
{
    bool mv = model.madctl & 0x20, mx = model.madctl & 0x40, my = model.madctl & 0x80;
    unsigned column = mv ? model.y : model.x, line = mv ? model.x : model.y;
    if (column >= M_COLUMNS || line >= M_LINES) {
        model_error("pixel outside the panel memory");
        return;
    }
    if (mx)
        column = M_COLUMNS - 1 - column;
    if (my)
        line = M_LINES - 1 - line;
    model.memory[line][column] = pixel;
    if (!model.written[line][0])
        model.written[line][0] = model.now;
    model.written[line][1] = model.now;
    if (model.x++ >= model.xe) {
        model.x = model.xs;
        if (model.y++ >= model.ye)
            model.y = model.ys;
    }
}

static void panel_byte(bool data, uint8_t byte)
{
    if (!data) {
        model.command = byte;
        model.count = 0;
        model.half = -1;
        model.writing = byte == 0x2c;
        if (model.writing) {
            model.x = model.xs;
            model.y = model.ys;
        }
        ++model.commands;
        return;
    }
    if (model.writing) {
        if (model.half < 0) {
            model.half = byte;
        } else {
            /* RAMCTRL's ENDIAN bit: the low byte comes first. */
            panel_pixel(model.ramctrl2 & 8 ? (uint16_t)(model.half | byte << 8)
                                           : (uint16_t)(model.half << 8 | byte));
            model.half = -1;
        }
        return;
    }
    if (model.count < sizeof model.params)
        model.params[model.count++] = byte;
    const uint8_t *p = model.params;
    if (model.command == 0x2a && model.count == 4) {
        model.xs = p[0] << 8 | p[1];
        model.xe = p[2] << 8 | p[3];
    } else if (model.command == 0x2b && model.count == 4) {
        model.ys = p[0] << 8 | p[1];
        model.ye = p[2] << 8 | p[3];
    } else if (model.command == 0x36) {
        model.madctl = byte;
    } else if (model.command == 0xb0 && model.count == 2) {
        model.ramctrl2 = byte;
    }
}

/* The refresh: 344 lines a frame, the counter stands at 1 for 24 of them
 * and then runs from 14 to 333. components/board/src/sweep.c. */
static unsigned model_line(void)
{
    if (model.line_stuck)
        return (unsigned)model.line_stuck;
    uint64_t frame = (uint64_t)M_FRAME_US * s3_ticks_us;
    unsigned line = (unsigned)(model.now % frame * 344 / frame);
    return line < 24 ? 1 : 14 + line - 24;
}

static void panel_answer(uint8_t code)
{
    model.reading = true;
    model.out_bits = 0;
    model.out_value = 0;
    if (code == 0x04) { /* one dummy clock, 24 bits */
        model.out_value = 0x8181b3;
        model.out_bits = 25;
    } else if (code == 0x0b) {
        model.out_value = model.madctl;
        model.out_bits = 8;
    } else if (code == 0x45) { /* one dummy clock; the line of the last asking */
        model.out_value = model.latched_line;
        model.out_bits = 17;
        model.latched_line = model_line();
    } else if (code == 0x2e) { /* eight dummy clocks, 6 bits a channel */
        bool mv = model.madctl & 0x20, mx = model.madctl & 0x40, my = model.madctl & 0x80;
        unsigned column = mv ? model.ys : model.xs, line = mv ? model.xs : model.ys;
        column = mx ? M_COLUMNS - 1 - column : column;
        line = my ? M_LINES - 1 - line : line;
        if (column >= M_COLUMNS || line >= M_LINES) {
            model_error("a read outside the panel memory");
            return;
        }
        uint32_t p = model.memory[line][column], r = p >> 11, g = p >> 5 & 63, b = p & 31;
        model.out_value = (r << 1 | r >> 4) << 18 | g << 10 | (b << 1 | b >> 4) << 2;
        model.out_bits = 32;
    } else {
        model_error("a read the model does not know");
    }
}

/* --- GPIO ---------------------------------------------------------------- */

static bool pin(unsigned n) { return model.out & MBIT(n - 32); }
static uint32_t route(unsigned n) { return model.gpio[0x554 / 4 + n] & 0x3ff; }

static void model_pins(uint32_t was)
{
    uint32_t up = model.out & ~was, down = was & ~model.out;
    if (up & MBIT(M_CS - 32)) {
        model.in_bits = 0;
        model.reading = false;
        model.half = -1;
        model.writing = false;
    }
    /* A burst that hangs is given up by raising CS. */
    bool hung = model.cpu_stall && model.wire.total == 64;
    if (model.wire.on && !hung && ((up | down) & (MBIT(M_CS - 32) | MBIT(M_DC - 32))))
        model_error("CS or D/C changed during a transfer");
    if (pin(M_CS) || route(M_SCK) != 256)
        return;
    if ((up & MBIT(M_SCK - 32)) && !model.reading) {
        model.in_byte = model.in_byte << 1 | !!pin(M_SDA);
        if (++model.in_bits == 8) {
            model.in_bits = 0;
            if (!pin(M_DC))
                panel_answer((uint8_t)model.in_byte);
        }
    }
    if ((down & MBIT(M_SCK - 32)) && model.reading) {
        model.sda_in = model.out_bits && (model.out_value >> (model.out_bits - 1) & 1);
        if (model.out_bits)
            --model.out_bits;
    }
}

/* --- GDMA channel 1 ------------------------------------------------------ */

#define DMA_R(off) model.dma[(off) / 4]

static bool dma_powered(void)
{
    return (model.sys[0x1c / 4] & MBIT(6)) && !(model.sys[0x24 / 4] & MBIT(6));
}

static void dma_defaults(void)
{
    memset(model.dma, 0, sizeof model.dma);
    DMA_R(0x120) = MBIT(3);
    DMA_R(0x168) = 0x3f;
    model.link.on = false;
}

/* One byte from the outlink, or nothing. */
static bool dma_byte(uint8_t *out)
{
    if (!dma_powered() || (DMA_R(0x168) & 63) != 0 || model.no_data)
        return false;
    while (model.link.on && !model.link.left) {
        if (model.link.eof || !model.link.next) {
            model.link.on = false;
            break;
        }
        const model_descriptor_t *d = model.link.next;
        uint32_t length = d->flags >> 12 & 4095, size = d->flags & 4095;
        const uint8_t *data = model_resolve(d->address, ~0u);
        if (((DMA_R(0x124) & MBIT(12)) && !(d->flags & MBIT(31))) || !data || !length ||
            length > size || (d->address & 3)) {
            DMA_R(0x128) |= MBIT(2); /* descriptor error */
            model.link.on = false;
            return false;
        }
        model.link.data = data;
        model.link.left = length;
        model.link.eof = d->flags & MBIT(30);
        model.link.next = d->next ? model_resolve(d->next, ~0u) : NULL;
        if (d->next && !model.link.next) {
            model_error("the next descriptor is nowhere");
            model.link.on = false;
            return false;
        }
    }
    if (!model.link.on)
        return false;
    *out = *model.link.data++;
    if (!--model.link.left && model.link.eof && !model.no_eof)
        DMA_R(0x128) |= MBIT(1); /* out EOF */
    return true;
}

/* --- SPI2 ---------------------------------------------------------------- */

#define SPI_R(off) model.spi[(off) / 4]

static void spi_defaults(void)
{
    memset(model.spi, 0, sizeof model.spi);
    model.wire.on = false;
}

/* Where a byte goes if the pads are right. */
static void wire_byte(uint8_t byte)
{
    if (pin(M_CS))
        return;
    panel_byte(pin(M_DC), byte);
}

/* The strip as it stood when its transfer began, to see a write into it. */
static void snapshot_link(const model_descriptor_t *d)
{
    model.snapped = model.snap_at = 0;
    for (unsigned i = 0; d && i < 4; ++i) {
        uint32_t length = d->flags >> 12 & 4095;
        const uint8_t *data = model_resolve(d->address, ~0u);
        if (!data || model.snapped + length > sizeof model.snapshot)
            return;
        if (!i)
            model.last_buffer = data;
        memcpy(model.snapshot + model.snapped, data, length);
        model.snapped += length;
        if (d->flags & MBIT(30) || !d->next)
            return;
        d = model_resolve(d->next, ~0u);
    }
}

static void spi_start(void)
{
    if (model.wire.on) {
        model_error("a transfer started over another");
        return;
    }
    unsigned bits = (SPI_R(0x1c) & 0x3ffff) + 1;
    uint32_t clock = SPI_R(0x0c);
    unsigned divider = clock & MBIT(31) ? 1 : ((clock >> 12 & 63) + 1);
    if (!(clock & MBIT(31)) && ((clock >> 18 & 15) || (clock & 63) != divider - 1))
        model_error("an SPI divider the model does not know");
    if (SPI_R(0xe8) != 3)
        model_error("SPI clock gate or source");
    if (SPI_R(0x10) != MBIT(27) || SPI_R(0x08) || SPI_R(0x20) != 0x3f || bits % 8)
        model_error("SPI is not set for a write");
    if (!(model.sys[0x18 / 4] & MBIT(6)) || (model.sys[0x20 / 4] & MBIT(6)))
        model_error("SPI2 has no clock");
    if (route(M_SCK) != 101 || route(M_SDA) != 103)
        model_error("SCK and SDA are not routed to SPI2");
    model.wire.on = true;
    model.wire.dma = SPI_R(0x30) & MBIT(28);
    model.wire.total = bits / 8;
    model.wire.sent = model.wire.fetched = model.wire.rest = 0;
    model.wire.last = model.now;
    model.wire.per_byte = 8 * divider * s3_ticks_us / 40;
    ++model.transfers;
    if (!model.wire.dma) {
        if (model.wire.total > sizeof model.wire.cpu)
            model_error("more than the FIFO holds");
        else
            memcpy(model.wire.cpu, &SPI_R(0x98), model.wire.total);
        return;
    }
    if (divider != 1)
        model_error("a strip below 40 MHz");
    ++model.dma_transfers;
    if (model.dma_transfers <= 512)
        model.order[model.dma_transfers - 1] = model.last_buffer;
    if (model.dscr_error == model.dma_transfers)
        DMA_R(0x128) |= MBIT(2);
}

static void wire_advance(void)
{
    if (!model.wire.on)
        return;
    uint64_t passed = model.now - model.wire.last + model.wire.rest;
    model.wire.last = model.now;
    model.wire.rest = (uint32_t)(passed % model.wire.per_byte);
    if ((model.stall && model.wire.dma) ||
        (model.cpu_stall && !model.wire.dma && model.wire.total == 64)) {
        model.wire.rest = 0;
        return;
    }
    uint64_t due = passed / model.wire.per_byte;
    while (due-- && model.wire.sent < model.wire.total) {
        uint8_t byte;
        if (!model.wire.dma) {
            byte = model.wire.cpu[model.wire.sent];
        } else {
            /* The FIFO is read ahead of the wire. */
            bool broken = model.dscr_error == model.dma_transfers;
            while (!broken && model.wire.fetched < model.wire.total &&
                   model.wire.fetched < model.wire.sent + M_FIFO) {
                uint8_t got;
                if (!dma_byte(&got))
                    break;
                if (model.snap_at < model.snapped && got != model.snapshot[model.snap_at])
                    ++model.torn;
                ++model.snap_at;
                model.wire.fifo[model.wire.fetched++ % M_FIFO] = got;
            }
            if (model.wire.fetched <= model.wire.sent) {
                /* Starved. The register says the master stops; a test may
                 * ask for the other reading, garbage that goes on. */
                SPI_R(0x3c) |= MBIT(1);
                if (model.starve_garbage != model.dma_transfers)
                    return;
                byte = 0xaa;
                ++model.wire.fetched;
            } else {
                byte = model.wire.fifo[model.wire.sent % M_FIFO];
            }
        }
        wire_byte(byte);
        ++model.wire.sent;
    }
    if (model.wire.sent == model.wire.total) {
        model.wire.on = false;
        SPI_R(0x00) &= ~MBIT(24);
        SPI_R(0x3c) |= MBIT(12);
    }
}

/* --- Register access ----------------------------------------------------- */

static void model_commit(void)
{
    uint32_t a = model.pending;
    model.pending = 0;
    if (!a)
        return;
    if (a >= 0x600c0000u) {
        if (a == 0x600c0020u && (model.sys[0x20 / 4] & MBIT(6)))
            spi_defaults();
        /* Set by this access, not found set. */
        if (a == 0x600c0024u && (model.sys[0x24 / 4] & ~model.found & MBIT(6))) {
            ++model.dma_pulses;
            dma_defaults();
        }
        return;
    }
    if (a >= 0x6003f000u) {
        uint32_t off = a - 0x6003f000u;
        if (off == 0x120 && (DMA_R(0x120) & 1)) {
            model.link.on = false;
            DMA_R(0x128) = 0;
        }
        if (off == 0x134) {
            DMA_R(0x128) &= ~DMA_R(0x134);
            DMA_R(0x134) = 0;
        }
        if (off == 0x140) {
            uint32_t v = DMA_R(0x140);
            DMA_R(0x140) = v & 0xfffff;
            if (v & MBIT(20))
                model.link.on = false;
            if (v & MBIT(21)) {
                model.link.next = model_resolve(v & 0xfffff, 0xfffff);
                model.link.on = dma_powered() && !(DMA_R(0x120) & 1);
                model.link.left = 0;
                model.link.eof = false;
                if (!model.link.next)
                    model_error("the outlink points nowhere");
                snapshot_link(model.link.next);
            }
        }
        return;
    }
    if (a >= 0x60024000u) {
        uint32_t off = a - 0x60024000u;
        if (off == 0x00) {
            if (model.stuck_update)
                return;
            SPI_R(0x00) &= ~MBIT(23);
            if ((SPI_R(0x00) & MBIT(24)) && !model.wire.on)
                spi_start();
        }
        if (off == 0x30)
            SPI_R(0x30) &= ~(MBIT(31) | MBIT(30) | MBIT(29));
        if (off == 0x38) {
            SPI_R(0x3c) &= ~SPI_R(0x38);
            SPI_R(0x38) = 0;
        }
        return;
    }
    if (a >= 0x60004000u && a < 0x60004600u) {
        uint32_t off = a - 0x60004000u, was = model.out;
        if (off == 0x14)
            model.out |= model.gpio[off / 4];
        else if (off == 0x18)
            model.out &= ~model.gpio[off / 4];
        else if (off == 0x30)
            model.enable |= model.gpio[off / 4];
        else if (off == 0x34)
            model.enable &= ~model.gpio[off / 4];
        else
            return;
        model.gpio[off / 4] = 0;
        model_pins(was);
    }
}

static void model_advance(uint32_t step)
{
    model_commit();
    model.now += step;
    if (model.budget && model.now > model.budget) {
        printf("model: a wait without an end (%s)\n", model.why);
        exit(1);
    }
    wire_advance();
}

uint32_t model_cycles(void)
{
    model_advance(s3_ticks_us / 4);
    return (uint32_t)model.now;
}

volatile uint32_t *model_register(uint32_t a)
{
    model_advance(4);
    bool dma = a >= 0x6003f000u && a < 0x6003f400u;
    if (dma || a == 0x600c001cu || a == 0x600c0024u)
        ++model.dma_touches;
    if (model.emulator &&
        (dma || a == 0x600c001cu || (a >= 0x60024000u && a < 0x60024100u))) {
        model.spare = 0;
        return &model.spare;
    }
    if (model.refused && a == 0x6003f168u) { /* the peripheral does not stick */
        model.spare = 0x3f;
        return &model.spare;
    }
    model.pending = a;
    if (a == 0x600c0024u)
        model.found = model.sys[0x24 / 4];
    if (a >= 0x600c0000u && a < 0x600c0040u)
        return model.sys + (a - 0x600c0000u) / 4;
    if (a >= 0x60019000u && a < 0x60019100u)
        return model.ledc + (a - 0x60019000u) / 4;
    if (a >= 0x6003f000u && a < 0x6003f400u) {
        uint32_t off = a - 0x6003f000u;
        if (off < 0xc0)
            ++model.touched0;
        else if (off < 0x120 || off >= 0x180)
            model_error("a GDMA register that is not channel 1 out");
        return model.dma + off / 4;
    }
    if (a >= 0x60024000u && a < 0x60024100u) {
        if (a == 0x60024030u) {
            /* Bit 0: the DMA TX FIFO has nothing to send yet. */
            bool ready = model.link.on && dma_powered() && !model.no_data &&
                         (DMA_R(0x168) & 63) == 0;
            SPI_R(0x30) = (SPI_R(0x30) & ~1u) | !ready;
        }
        return model.spi + (a - 0x60024000u) / 4;
    }
    if (a >= 0x60004000u && a < 0x60004600u) {
        if (a == 0x60004040u)
            model.gpio[0x40 / 4] = (model.enable & MBIT(M_SDA - 32) ? model.out & MBIT(M_SDA - 32)
                                    : (uint32_t)model.sda_in << (M_SDA - 32));
        return model.gpio + (a - 0x60004000u) / 4;
    }
    if (a >= 0x60009004u && a < 0x60009100u) {
        model.pending = 0;
        return model.mux + (a - 0x60009004u) / 4;
    }
    model_error("a register the model does not have");
    model.pending = 0;
    return &model.spare;
}

/* --- For the test --------------------------------------------------------- */

/* Let the CPU do something else for `us`. */
static void model_run(uint32_t us)
{
    model_commit();
    for (uint32_t i = 0; i < us; ++i)
        model_advance(s3_ticks_us);
}

static void model_reset(void)
{
    memset(&model, 0, sizeof model);
    dma_defaults();
    model.sys[0x18 / 4] = 0x80000000;
    model.sys[0x24 / 4] = MBIT(6); /* The ROM leaves the DMA in reset. */
    model.half = -1;
    model.now = 1;
    for (unsigned y = 0; y < M_LINES; ++y)
        for (unsigned x = 0; x < M_COLUMNS; ++x)
            model.memory[y][x] = 0x5a5a; /* noise after power-on */
}

/* Where the glass shows picture pixel (x, y): line 40 + x, column 186 - y,
 * from the window offsets and the MADCTL of both drivers. */
static uint16_t model_visible(unsigned x, unsigned y)
{
    return model.memory[40 + x][186 - y];
}

/* The refreshes that read a half written window: columns x to x + n of the
 * picture written since `written` was cleared. */
static unsigned model_tears(unsigned x, unsigned n)
{
    uint64_t frame = (uint64_t)M_FRAME_US * s3_ticks_us, first = ~0ull, last = 0;
    unsigned tears = 0;
    for (unsigned i = x; i < x + n; ++i) {
        uint64_t *w = model.written[40 + i];
        if (!w[0])
            return ~0u;
        first = w[0] < first ? w[0] : first;
        last = w[1] > last ? w[1] : last;
    }
    for (uint64_t k = first / frame ? first / frame - 1 : 0; k <= last / frame + 1; ++k) {
        unsigned fresh = 0, old = 0;
        for (unsigned i = x; i < x + n; ++i) {
            uint64_t at = k * frame + (24 + 40 + i) * frame / 344;
            if (model.written[40 + i][1] < at)
                ++fresh;
            else if (model.written[40 + i][0] > at)
                ++old;
            else
                ++fresh, ++old;
        }
        tears += fresh && old;
    }
    return tears;
}
#endif
