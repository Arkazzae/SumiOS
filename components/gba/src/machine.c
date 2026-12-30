/* Display events use master cycles. Service DMA between instructions,
 * never recursively inside an I/O write. */
#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("Os")
#endif
#include "internal.h"
/* Halfword and word waits for each bus, including the second transfer
 * on a 16-bit bus. Keep the lookup out of the instruction decoder. */
static void waitcnt(gba_t *g, unsigned v)
{
    static const uint8_t first[] = {5, 4, 3, 9};
    memset(g->wait, 1, sizeof g->wait);
    for (unsigned seq = 0; seq < 2; seq++) {
        uint8_t *h = g->wait[seq][0], *w = g->wait[seq][1];
        h[2] = 3;
        w[2] = 6;
        w[5] = w[6] = 2;
        h[14] = h[15] = w[14] = w[15] = first[v & 3];
        for (unsigned i = 0; i < 3; i++) {
            unsigned shift = 2 + 3 * i, region = 8 + 2 * i;
            unsigned next = (v & (4 << shift)) ? 2 : 1 + (2 << i);
            h[region] = h[region + 1] = seq ? next : first[(v >> shift) & 3];
            w[region] = w[region + 1] = h[region] + next;
        }
    }
}
static void request(gba_t *g, unsigned timing)
{
    /* Each channel has one enable bit and a two-bit start condition.
     * Check the four control registers without walking their address fields. */
    unsigned match = 0x8000 | (timing << 12);
    if ((REG(0xba) & 0xb000) == match)
        g->dma_ready |= 1;
    if ((REG(0xc6) & 0xb000) == match)
        g->dma_ready |= 2;
    if ((REG(0xd2) & 0xb000) == match)
        g->dma_ready |= 4;
    if ((REG(0xde) & 0xb000) == match)
        g->dma_ready |= 8;
}
static void dma(gba_t *g, unsigned i)
{
    unsigned a = 0xb0 + 12 * i, ctrl = REG(a + 10);
    g->dma_ready &= ~(1u << i);
    if (!(ctrl & 0x8000))
        return;
    unsigned count = REG(a + 8) & (i == 3 ? 65535u : 16383u);
    if (!count)
        count = i == 3 ? 65536 : 16384;
    unsigned w = ctrl & 1024 ? 4 : 2;
    unsigned src = g->dma[i].src & ~(w - 1), dst = g->dma[i].dst & ~(w - 1);
    unsigned sm = (ctrl >> 7) & 3, dm = (ctrl >> 5) & 3;
    unsigned ds = sm == 2 ? 0 : sm == 1 ? 0u - w : w, dd = dm == 2 ? 0 : dm == 1 ? 0u - w : w;
    if ((src >> 24) >= 8 && (src >> 24) < 14)
        ds = w;
    if (i == 3 && serial(g, dst))
        gba_serial_start(g, count);
    unsigned duration = cost(g, src, w, false) + cost(g, dst, w, false) +
                        (count - 1) * (cost(g, src, w, true) + cost(g, dst, w, true));
    bool previous = g->cpu.data_bus;
    if (!ds && !dm && (dst >> 24) == 2 && !(dst & 3) && !((count * w) & 3)) {
        uint32_t v = gba_read(g, src, w);
        gba_fill(g, dst, count * w, w == 4 ? v : v * 65537u);
        dst += count * w;
    } else {
        for (unsigned j = 0, n; j < count && !g->error; j += n) {
            n = ds == w && dd == w ? gba_copy(g, src, dst, count - j, w) : 0;
            if (n) {
                src += n * w;
                dst += n * w;
                continue;
            }
            n = 1;
            unsigned v = gba_read(g, src, w);
            gba_write(g, dst, v, w);
            src += ds;
            dst += dd;
        }
    }
    g->penalty = duration;
    g->cpu.data_bus = previous;
    g->dma[i].src = src;
    if (dm != 3)
        g->dma[i].dst = dst;
    if (ctrl & 0x4000)
        REG(0x202) |= 256 << i;
    if (!(ctrl & 512) || !(ctrl & 0x3000))
        REG(a + 10) &= 32767;
}
static void keypad(gba_t *g)
{
    unsigned v = REG(0x132), mask = v & 1023, held = ~REG(0x130) & mask;
    if ((v & 0x4000) && (v & 32768 ? held == mask : held != 0))
        REG(0x202) |= 4096;
}
void gba_io(gba_t *g, unsigned a, unsigned v, unsigned mask)
{
    /* The registers of the picture and of the sound are only kept. */
    if (a < 0x28 ? a > 6 || !a : a >= 0x40 && a < 0xb0) {
        REG(a) = (v & mask) | (REG(a) & ~mask);
        return;
    }
    if (a >= 0xb0) {
        /* DMA, timers, interrupts or waits: the plan of the inner loop is void. */
        g->limit = 0;
        if (a >= 0x100 && a < 0x110)
            gba_sync(g);
    }
    unsigned old = REG(a);
    v = (v & mask) | (old & ~mask);
    if (a == 6 || a == 0x130)
        return;
    if (a == 4)
        v = (v & 0xff38) | (old & 7);
    if (a == 0x202)
        v = old & ~(v & mask);
    if (a == 0x204)
        waitcnt(g, v);
    if (a == 0x208)
        v &= 1;
    if (a == 0x300 && (mask & 0xff00))
        g->cpu.halted = true;
    if (a >= 0x100 && a < 0x110) {
        unsigned i = (a - 256) >> 2;
        if (!(a & 2)) {
            g->reload[i] = (g->reload[i] & ~mask) | (v & mask);
            return;
        }
        if ((v & 128) && !(old & 128)) {
            REG(a - 2) = g->reload[i];
            g->ticks[i] = 0;
        }
        if (v & 128)
            g->timers |= 1 << i;
        else
            g->timers &= ~(1 << i);
    }
    REG(a) = v;
    if (a == 0x132)
        keypad(g);
    if ((a >= 0x28 && a <= 0x2e) || (a >= 0x38 && a <= 0x3e)) {
        unsigned n = ((a & 16) >> 3) + ((a & 4) >> 2);
        g->ref[n] = (int32_t)sign_ext(io32(g, a & ~3u) & 0xfffffff, 28);
    }
    if (a >= 0xba && a <= 0xde && (a - 0xba) % 12 == 0 && (v & ~old & 0x8000)) {
        unsigned i = (a - 0xba) / 12;
        g->dma[i].src = io32(g, a - 10) & (i ? 0xfffffff : 0x7ffffff);
        g->dma[i].dst = io32(g, a - 6) & (i == 3 ? 0xfffffff : 0x7ffffff);
        if (!(v & 0x3000))
            g->dma_ready |= 1u << i;
    }
}
/* Timers count when somebody looks: at a read or a write of theirs and when the
 * next overflow with an interrupt is due. */
void gba_sync(gba_t *g)
{
    unsigned delta = g->cycles - g->timed, over = 0;
    g->timed = g->cycles;
    if (!g->timers || !delta)
        return;
    for (unsigned i = 0, active = g->timers; active; ++i, active >>= 1) {
        if (!(active & 1)) {
            over = 0;
            continue;
        }
        unsigned a = 256 + i * 4, v = REG(a + 2), n;
        if (i && (v & 4))
            n = over;
        else if (!(v & 3)) {
            n = delta + g->ticks[i];
            g->ticks[i] = 0;
        }
        else {
            unsigned s = gba_prescale(v);
            g->ticks[i] += delta;
            n = g->ticks[i] >> s;
            g->ticks[i] &= (1u << s) - 1;
        }
        over = 0;
        if (!n)
            continue;
        n += REG(a);
        if (n >= 65536) {
            unsigned period = 65536 - g->reload[i];
            over = 1 + (n - 65536) / period;
            n = g->reload[i] + (n - 65536) % period;
            if (v & 64)
                REG(0x202) |= 8 << i;
        }
        REG(a) = n;
    }
}
/* Clocks to the next overflow that raises an interrupt, or less when timers are
 * chained. The timers are in step with the clock. */
static unsigned due(const gba_t *g)
{
    if (!((REG(258) | REG(262) | REG(266) | REG(270)) & 64))
        return ~0u;
    unsigned least = ~0u;
    for (unsigned mask = g->timers; mask; mask &= mask - 1) {
        unsigned i = __builtin_ctz(mask);
        if (!(REG(258 + i * 4) & 64))
            continue;
        unsigned j = i;
        while (j && (REG(258 + j * 4) & 132) == 132)
            j--;
        unsigned v = REG(258 + j * 4);
        if (!(v & 128))
            continue;
        unsigned left = ((65536u - REG(256 + j * 4)) << gba_prescale(v)) - g->ticks[j];
        if (left < least)
            least = left;
    }
    return least;
}
static void run(gba_t *g, unsigned end)
{
    gba_cpu_t *c = &g->cpu;
    gba_loop_t *l = &g->loop;
    g->stop = end;
    while (g->cycles < end && !g->error) {
        g->penalty = 0;
        if (g->dma_ready) {
            if (l->asleep) {
                gba_wake(g);
                continue;
            }
            gba_drop(g);
            unsigned i = 0;
            while (!(g->dma_ready & (1 << i)))
                i++;
            dma(g, i);
            g->cycles += 2 + g->penalty;
            continue;
        }
        unsigned left = end - g->cycles, next = ~0u;
        if (g->timers) {
            gba_sync(g);
            next = due(g);
        }
        unsigned irq = REG(0x200) & REG(0x202);
        bool taken = irq && REG(0x208) && !(c->psr & DISABLE);
        if (l->asleep) {
            if (taken)
                gba_wake(g);
            else
                g->cycles = next < left ? g->cycles + next : end;
            continue;
        }
        if (c->halted && !irq) {
            /* The clock goes on in steps of 32 while a timer runs. */
            next = next < left ? (next + 31) & ~31u : left;
            g->cycles += next < left ? next : left;
            continue;
        }
        c->halted = false;
        if (taken) {
            gba_drop(g);
            gba_irq(g);
            g->cycles += g->penalty;
            continue;
        }
        g->limit = next < left ? g->cycles + next : end;
        l->events = true;
        if (l->again)
            l->left = 1;
        l->again = false;
        gba_execute(g);
    }
}
/* HBlank handlers often run both ARM and Thumb code on every line.
 * Alternating both interpreters and the pixel renderer 160 times can
 * evict the same instructions on every line. Save only what the renderer
 * reads from the registers. A write to graphics memory ends a batch. */
static inline void snapshot(const gba_t *g, gba_view_t *v)
{
    memcpy(v->io, g->io, sizeof v->io);
    memcpy(v->ref, g->ref, sizeof v->ref);
}
static inline void apply_view(gba_t *g, const gba_view_t *v)
{
    memcpy(g->io, v->io, sizeof v->io);
    memcpy(g->ref, v->ref, sizeof v->ref);
}
void gba_flush_rows(gba_t *g)
{
    gba_rows_t *rows = g->rows;
    unsigned line = g->line, count = g->queued;
    gba_view_t now;
    snapshot(g, &now);
    g->queued = 0;
    uint8_t objects[129];
    const uint8_t *list = NULL;
    for (unsigned i = 0; i < count; i++) {
        apply_view(g, &rows->view[i]);
        g->line = rows->first + i;
        if (!list && count - i >= 2 && (REG(0) & 0x1080) == 0x1000) {
            gba_objects(g, objects, g->line, count - i);
            list = objects;
        }
        gba_render_list(g, rows->out, list);
    }
    g->line = line;
    apply_view(g, &now);
}
static void draw_line(gba_t *g, gba_line_t out)
{
    gba_rows_t *rows = g->rows;
    if (!rows) {
        gba_render(g, out);
        return;
    }
    if (!g->queued) {
        rows->out = out;
        rows->first = g->line;
    }
    snapshot(g, &rows->view[g->queued++]);
    if (g->queued == GBA_ROWS || g->line == 159)
        gba_flush_rows(g);
}
#ifdef GBA_IRAM
gba_result_t gba_frame(gba_t *g, unsigned pad, gba_line_t out)
{
    if (g->resident_frame)
        return g->resident_frame(g, pad, out);
    return gba_frame_body(g, pad, out);
}
gba_result_t gba_frame_body(gba_t *g, unsigned pad, gba_line_t out)
#else
gba_result_t gba_frame(gba_t *g, unsigned pad, gba_line_t out)
#endif
{
    /* A long read-only walk may span several frames. */
    g->read_burst = g->reads > 48 && !g->writes;
    g->reads = g->writes = 0;
    g->strange[0] = g->strange[1] = NULL;
    REG(0x130) = ~pad & 1023;
    keypad(g);
    do {
        unsigned y = g->line;
        REG(6) = y;
        REG(4) &= ~6;
        if (y == 227)
            REG(4) &= ~1;
        if (!y) {
            if (out && g->video_ready && !g->video_ready())
                out = NULL;
            for (unsigned i = 0; i < 4; i++)
                g->ref[i] =
                    (int32_t)sign_ext(io32(g, 0x28 + (i / 2) * 16 + (i & 1) * 4) & 0xfffffff, 28);
        }
        if ((REG(4) >> 8) == y) {
            REG(4) |= 4;
            if (REG(4) & 32)
                REG(0x202) |= 4;
        }
        run(g, 1006);
        if (g->error)
            break;
        if (y < 160) {
            if (out)
                draw_line(g, out);
            for (unsigned i = 0; i < 4; i++) {
                unsigned off = 0x22 + (i / 2) * 16 + (i & 1) * 4;
                g->ref[i] = (int32_t)((uint32_t)g->ref[i] + (int16_t)REG(off));
            }
            request(g, 2);
        }
        REG(4) |= 2;
        if (REG(4) & 16)
            REG(0x202) |= 2;
        run(g, 1232);
        if (g->error)
            break;
        g->cycles -= 1232;
        g->timed -= 1232;
        g->loop.cycles -= 1232;
        g->loop.first -= 1232;
        g->line = y == 227 ? 0 : y + 1;
        if (g->line == 160) {
            REG(4) |= 1;
            if (REG(4) & 8)
                REG(0x202) |= 1;
            request(g, 1);
        }
    } while (g->line != 160);
    if (g->queued)
        gba_flush_rows(g);
    if (g->loop.asleep)
        gba_wake(g);
    gba_drop(g);
    g->loop.left = 1;
    g->loop.wait = GBA_WAIT;
    return g->error;
}
