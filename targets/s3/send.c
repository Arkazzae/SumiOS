/* See send.h. CPU1 reads either a copy or the app's acquired frame.
 * CPU0 usually sends the first strips. It writes `asked`, the number of
 * the picture that CPU1 may finish. CPU1 writes `done`, the same number when all
 * of it has left, with FAILED if the display did not take it.
 *
 * At handover both strips are queued (one may have left), or both are free
 * and CPU1 must first scale the pending lines through the published boundary
 * and open the window. Until `done` the picture, the strips, their
 * queue, SPI2, the DMA's channel, the panel and the state of display.c are CPU1's,
 * and CPU0 reads nothing of them but `done`. When the two words agree they are
 * CPU0's. CPU1 also checks G0 independently of the picture hand-over.
 *
 * What CPU1 runs is in boot/resident.list. It reaches no flash. During
 * normal operation it only reads G0. A forced restart also uses the RTC
 * reset register and the loader's word for a requested restart.
 * ramcheck.py follows it from s3_send_entry. */
#include "send.h"

#include <string.h>

#include "clock.h"
#include "g0.h"
#include "board/pins.h"
#include "boot/loader/trial.h"
#include "core1.h"
#include "display.h"
#include "ram_plan.h"

/* Only the host tests replace the registers, the clock and the other CPU. */
#ifdef S3_SEND_TEST
#include "tests/send_model.h"
#else
#define SHUT(address) (*(volatile uint32_t *)(address) |= 2u)
static inline uint32_t cycles(void)
{
    uint32_t now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(now));
    return now;
}
/* The memw that these bring keeps every other access on its side of the word. */
static inline __attribute__((always_inline)) uint32_t get(const uint32_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline __attribute__((always_inline)) void put(uint32_t *p, uint32_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
#endif

#include "strips.h"

/* CPU1's part is as wide as the memory for its copy allows. The copy has blocks of
 * eight rows, so that it can lie in two pieces. */
enum {
    COPIED = (RAM_SEND_HIGH_SIZE + RAM_SEND_LOW_SIZE) / (GFX_ROWS * 2) / S3_DISPLAY_COLUMNS * S3_DISPLAY_COLUMNS,
    SPLIT = GFX_W - COPIED, /* the first column in the copy */
    STRIDE = COPIED * 2,
    BLOCK = 8 * STRIDE,
    BLOCKS = GFX_ROWS / 8,
    HIGH = RAM_SEND_HIGH_SIZE / BLOCK,
    LOW = BLOCKS - HIGH,
    COPY_AT = 2 * S3_DISPLAY_COLUMNS, /* both strips are full then and CPU0 would only wait */
};
_Static_assert(HIGH < BLOCKS && LOW * BLOCK <= RAM_SEND_LOW_SIZE && GFX_ROWS % 8 == 0, "the pieces hold the copy");
_Static_assert(COPIED > 0 && COPY_AT < SPLIT, "the copy is made on the way to it");

/* 0.87 ms a strip, up to 7 queued or 15 in direct mode, and 10 ms for one that hangs. */
enum { LIMIT_US = 20000, DIRECT_US = 25000 };
_Static_assert(GFX_W / S3_DISPLAY_COLUMNS * 870 + 10000 < DIRECT_US, "a full frame and one timeout");
_Static_assert((COPIED / S3_DISPLAY_COLUMNS + 2) * 870 + 10000 < LIMIT_US, "the strips and one that hangs");
/* CPU1 looks for the next picture as often. The strip on the wire has just begun
 * when CPU0 asks, so there are 0.8 ms until the queued one is due. */
enum { NAP_US = 50 };
#define FAILED (1u << 31)
#define NOT_UP UINT32_MAX

/* At ram_core1, behind it the stack of CPU1 (send_s3.S). */
typedef struct {
    uint32_t asked, done;
    uint32_t since;          /* CPU0's: when it asked, */
    uint8_t why, told, error; /* and what it has to say */
    volatile uint32_t fault; /* idle.S: the kind, */
    uint32_t pc, caller, cause, address;
    uint32_t call;          /* CPU0's generation, or CLAIMED by CPU1 */
    uint32_t presses, seen; /* CPU1 publishes, CPU0 consumes */
    uint32_t head, tail;      /* CPU0 queues scanlines, CPU1 consumes them */
    uint8_t through; /* ring index plus one, or zero when CPU0 opened the window */
    bool mapped, repeat, assist;
    bool centre; /* CPU0 has only submitted lines since the preceding plain frame */
    bool cropped; /* published to CPU1 alongside asked */
    bool direct;             /* CPU0 changes it only at rest */
    bool monitor;           /* immutable while CPU1 runs */
} shared_t;
_Static_assert(offsetof(shared_t, fault) == S3_CORE1_FAULT && sizeof(shared_t) <= 64, "idle.S and send_s3.S");
#define S ((shared_t *)(void *)ram_core1)

/* Only OPEN and the states above it may use ram_core1. */
enum {
    CLOSED,
    GONE,   /* and CPU1 is not started again */
    BUSY,   /* report the refusal without touching ram_core1 */
    OPEN,   /* CPU1 is in its reset */
    RESTS,  /* it waits for a picture */
    SENDS,
    OFF,    /* no more until the app closes */
    DEAD,   /* nor after that */
};
#define step s3_core1_pictures

void s3_send_entry(void);
void s3_send_core1(void);

#ifdef __XTENSA__
/* send_s3.S. Turns `columns` columns, a multiple of 8, as gfx_transpose does. */
void s3_send_turn(const uint16_t *in, unsigned columns, uint16_t *out, unsigned stride, unsigned blocks);
void s3_send_copy(const uint16_t *from, void *to, unsigned rows, unsigned columns);
#else
static void s3_send_turn(const uint16_t *in, unsigned columns, uint16_t *out, unsigned stride, unsigned blocks)
{
    for (unsigned y = 0; y < blocks * 8; ++y, in += stride / 2) {
        ROW(y);
        for (unsigned x = 0; x < columns; ++x)
            out[x * GFX_ROWS + y] = in[x];
    }
}

static void s3_send_copy(const uint16_t *from, void *to, unsigned rows, unsigned columns)
{
    for (unsigned y = 0; y < rows; ++y, from += GFX_W) {
        ROW(y);
        memcpy((uint8_t *)to + y * columns * 2, from, columns * 2);
    }
}
#endif

/* A return or a storage operation races the decision to restart. Only
 * one can win the same generation. Never write the card after losing. */
#define CLAIMED UINT32_MAX
static inline __attribute__((always_inline)) bool change(uint32_t from, uint32_t to)
{
    return __atomic_compare_exchange_n(&S->call, &from, to, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

/* Direct display leaves the whole copy unused. Reuse both parts for
 * a bounded line queue and the bilinear filter. Each slot contains a copy,
 * so the producer can immediately recycle its own stack and video memory. */
enum { LINES = 31, WIDTH = 202, OFFSET = (GFX_W - WIDTH) / 2 };
typedef struct {
    uint16_t pixels[GFX_W];
    uint16_t y, last; /* Up to eight identical inputs in one aligned slot. */
} source_t;
typedef struct {
    uint32_t expanded[GFX_W];
    uint8_t x[WIDTH], wx[WIDTH];
    uint32_t last[WIDTH];
    unsigned pending; /* CPU0 owns this unpublished slot until commit. */
    uint32_t released; /* CPU1 finished reading the surface, even if DMA is busy */
} filter_t;
#define FILTER ((filter_t *)(void *)ram_send_low)
typedef struct {
    uint32_t colours[1024];
    source_t incoming[LINES];
    uint32_t local[WIDTH];
} scale_t;
#define Q ((scale_t *)(void *)ram_send_high)

static inline __attribute__((always_inline)) uint32_t mix(uint32_t a, uint32_t b, uint32_t w)
{
    /* The high five bits drop out under the mask, also when b < a. */
    return (a + (((b - a) * w) >> 5)) & 0x07e0f81fu;
}

typedef uint32_t __attribute__((may_alias)) pair_t;

/* The slot before tail is the ring's gap when it fills. CPU0 cannot
 * overwrite that row until CPU1 releases the current slot. */
static inline __attribute__((always_inline)) bool same_row(unsigned index)
{
    const pair_t *a = (const pair_t *)(const void *)Q->incoming[index].pixels;
    const pair_t *b = (const pair_t *)(const void *)Q->incoming[index ? index - 1 : LINES - 1].pixels;
    for (unsigned i = 0; i < GFX_W / 2; i++)
        if (a[i] != b[i])
            return false;
    return true;
}

/* Source y completes output r when y = floor((32*r + 29)/27).
 * Invert that map to count all outputs completed before y. Each
 * non-emitting line starts an independent group of six or seven. */
static inline __attribute__((always_inline)) unsigned output_row(unsigned y)
{
    _Static_assert(GFX_H == 135, "vertical filter ratio");
    return (27 * y + 2) >> 5;
}

static inline __attribute__((always_inline)) void scale(unsigned index)
{
    const source_t *src = &Q->incoming[index];
    unsigned row = output_row(src->y);
    unsigned at = (row * 32 + 16) * 160 / GFX_H - 16;
    bool emit = src->y == (at >> 5) + 1;
    uint16_t *out = pixels + row * GFX_W + OFFSET;
    if (src->y && same_row(index)) {
        if (emit)
            for (unsigned x = 0; x < WIDTH; x++) {
                uint32_t v = FILTER->last[x];
                out[x] = v | (v >> 16);
            }
        return;
    }
    /* Each input dot participates in one or two pairs. Expand it once,
     * so the horizontal pass needs no branch at the skipped columns. */
    for (unsigned i = 0; i < GFX_W; i++) {
        unsigned c = src->pixels[i];
        FILTER->expanded[i] = Q->colours[c & 1023] | (c >> 10);
    }
    if (emit) {
        for (unsigned x = 0; x < WIDTH; ++x) {
            const uint32_t *p = FILTER->expanded + FILTER->x[x];
            uint32_t bottom = mix(p[0], p[1], FILTER->wx[x]);
            uint32_t top = FILTER->last[x];
            uint32_t v = mix(top, bottom, at & 31);
            out[x] = v | (v >> 16);
            FILTER->last[x] = bottom;
        }
    } else {
        for (unsigned x = 0; x < WIDTH; ++x) {
            const uint32_t *p = FILTER->expanded + FILTER->x[x];
            FILTER->last[x] = mix(p[0], p[1], FILTER->wx[x]);
        }
    }
}

/* ---- CPU1 */

static inline __attribute__((always_inline)) void button(g0_t *g)
{
#ifdef S3_SEND_TEST
    bool low = model_g0();
#else
    /* Same active-low input as bus.c. No pin configuration or bus calls. */
    bool low = !(*(volatile uint32_t *)0x6000403cu & (1u << PIN_BUTTON));
#endif
    uint32_t call = __atomic_load_n(&S->call, __ATOMIC_ACQUIRE);
    unsigned action = g0_sample(g, low, cycles(), s3_ticks_us * 1000u, call);
    if (action == G0_HOME)
        put(&S->presses, S->presses + 1);
    else if (action == G0_RESTART && change(call, CLAIMED)) {
#ifdef S3_SEND_TEST
        model_restart();
#else
        /* The radio is down in the arena. No CPU0 stack, flash, file
         * handles or application callbacks are safe to use here. Restart
         * only after G0 is released and mark it as requested by the user. */
        *S3_STOPS = s3_stops_word(S3_WANTED);
        *(volatile uint32_t *)0x60008000u |= 1u << 31;
        for (;;) {}
#endif
    }
}

static inline __attribute__((always_inline)) void from_copy(const void *of, unsigned x, uint16_t *strip)
{
    (void)of;
    if (S->direct) {
        s3_send_turn(pixels + x, S3_DISPLAY_COLUMNS, strip, GFX_W * 2, BLOCKS);
        return;
    }
    x = (x - SPLIT) * 2;
    s3_send_turn((const uint16_t *)(const void *)(ram_send_high + x), S3_DISPLAY_COLUMNS, strip, STRIDE, HIGH);
    s3_send_turn((const uint16_t *)(const void *)(ram_send_low + x), S3_DISPLAY_COLUMNS, strip + HIGH * 8, STRIDE, LOW);
}

static inline __attribute__((always_inline)) void consume(void)
{
    unsigned i = S->tail;
    scale(i);
    const source_t *src = &Q->incoming[i];
    if (src->last != src->y) {
        /* After the first input, both neighbours are identical. Bound
         * each run so CPU1 still samples G0 between small batches. */
        for (unsigned r = output_row(src->y + 1); r < output_row(src->last + 1); r++) {
            uint16_t *out = pixels + r * GFX_W + OFFSET;
            for (unsigned x = 0; x < WIDTH; x++) {
                uint32_t v = FILTER->last[x];
                out[x] = v | (v >> 16);
            }
        }
    }
    put(&S->tail, i + 1 == LINES ? 0 : i + 1);
}

/* From s3_send_entry, and never back. It sleeps by the timer of its own, as CPU0
 * does, so nothing has to wake it. */
void s3_send_core1(void)
{
    g0_t g = {.edge = cycles()};
    uint32_t last = 0;
    bool finishing = false;
    put(&S->done, last);
    for (;;) {
        if (S->monitor)
            button(&g);
        uint32_t n = get(&S->asked);
        if (n != last && (!S->through || S->tail + 1 == S->through)) {
            unsigned through = S->through;
            last = n;
            s3_display_take();
            unsigned margin = S->cropped ? S3_DISPLAY_COLUMNS : 0;
            unsigned begin = through ? margin : S->direct ? COPY_AT + margin : SPLIT;
            finishing = s3_region(from_copy, NULL, begin, GFX_W - margin, margin,
                                  through != 0, false);
            if (!finishing) {
                put(&S->done, n | FAILED);
                continue;
            }
            if (S->direct)
                put(&FILTER->released, n);
        }
        /* DMA now reads only its two private strips. Reuse the surface
         * immediately, but keep the display until the last byte leaves. */
        if (finishing && !s3_display_poll()) {
            finishing = false;
            put(&S->done, s3_display_failed() ? last | FAILED : last);
        }
        /* A new picture can have arrived between the first read of
         * asked and the producer's release of a row of the next one.
         * Always finish scanning the old pixels before replacing them. */
        if (get(&S->head) != S->tail && get(&S->asked) == n)
            consume();
        else if (!finishing)
            s3_idle_until(cycles() + NAP_US * s3_ticks_us);
    }
}

/* ---- CPU0 */

/* With CPU1 in its reset the display is CPU0's again, whatever became of a picture
 * on its way. */
static void stop(unsigned next, unsigned why)
{
    s3_core1_stop(S3_CORE1_PICTURES);
    if (step == SENDS)
        s3_display_back(why == S3_SEND_DISPLAY);
    step = (uint8_t)next;
    S->why = (uint8_t)why;
    S->error = (uint8_t)s3_display_error();
}

/* What became of the picture on its way. SENDS for as long as nothing did. */
static void look(void)
{
    uint32_t done = get(&S->done);
    if (done == S->asked) {
        s3_display_back(true);
        step = RESTS;
        return;
    }
    bool failed = done == (S->asked | FAILED);
    if (!failed && !S->fault && cycles() - S->since < (S->direct ? DIRECT_US : LIMIT_US) * s3_ticks_us)
        return;
    stop(failed ? OFF : DEAD, failed ? S3_SEND_DISPLAY : S->fault ? S3_SEND_FAULT : S3_SEND_DEAF);
}

static bool space_for(unsigned avoid, bool drain)
{
    uint32_t since = cycles();
    while (step == RESTS || step == SENDS) {
        uint32_t tail = get(&S->tail);
        if (drain ? tail == S->head : tail != avoid)
            return true;
        if (S->fault || cycles() - since >= DIRECT_US * s3_ticks_us) {
            stop(DEAD, S->fault ? S3_SEND_FAULT : S3_SEND_DEAF);
            break;
        }
    }
    return false;
}

/* Never extend a published slot. The producer owns one free slot
 * while the previous picture is still being scanned. Flush it before
 * any operation which inspects the end of the picture. */
static void commit_lines(void)
{
    if (FILTER->pending) {
        put(&S->head, FILTER->pending - 1);
        FILTER->pending = 0;
    }
}

static void settle(void)
{
    while (step == SENDS)
        look();
    if (step == RESTS && S->mapped) {
        commit_lines();
        space_for(0, true);
    }
}

/* CPU0 can take a whole group instead of waiting for slots. CPU1
 * reads only the common, immutable weights and colour table here.
 * Separate horizontal history and disjoint output rows need no lock. */
static void local_line(unsigned y, const uint16_t *line, bool emit)
{
    unsigned row = output_row(y);
    unsigned at = (row * 32 + 16) * 160 / GFX_H - 16;
    uint16_t *out = pixels + row * GFX_W + OFFSET;
    for (unsigned x = 0; x < WIDTH; x++) {
        const uint16_t *p = line + FILTER->x[x];
        uint32_t a = Q->colours[p[0] & 1023] | (p[0] >> 10);
        uint32_t b = Q->colours[p[1] & 1023] | (p[1] >> 10);
        uint32_t bottom = mix(a, b, FILTER->wx[x]);
        if (emit) {
            uint32_t v = mix(Q->local[x], bottom, at & 31);
            out[x] = v | (v >> 16);
        }
        Q->local[x] = bottom;
    }
}

bool s3_send_line(unsigned y, const uint16_t *line)
{
    if (sizeof *Q > RAM_SEND_HIGH_SIZE || sizeof *FILTER > RAM_SEND_LOW_SIZE || y >= 160 || !line ||
        (step != RESTS && step != SENDS) || !S->direct)
        return false;
    if (!S->mapped) {
        if (y)
            return false;
        for (unsigned x = 0; x < WIDTH; x++) {
            unsigned at = (x * 32 + 16) * GFX_W / WIDTH - 16;
            FILTER->x[x] = at >> 5;
            FILTER->wx[x] = at & 31;
        }
        for (unsigned i = 0; i < 1024; i++) {
            unsigned green = i >> 5;
            Q->colours[i] = ((i & 31) << 11) | ((2 * green + (green >> 4)) << 21);
        }
        FILTER->pending = 0;
        S->mapped = true;
    }
    if (FILTER->pending) {
        source_t *prev = &Q->incoming[S->head];
        if (y == prev->last + 1u && !memcmp(prev->pixels, line, sizeof prev->pixels)) {
            prev->last = y;
            if (y == prev->y + 7u || y == 159)
                commit_lines();
            return true;
        }
        commit_lines();
    }
    unsigned i = S->head;
    if (!y)
        S->centre = S->repeat;
    S->repeat = false;
    bool emit = output_row(y) != output_row(y + 1);
    if (!emit) {
        unsigned tail = get(&S->tail);
        unsigned free = (tail <= i ? tail + LINES : tail) - i - 1;
        S->assist = free < 7 && (step == RESTS || get(&FILTER->released) == S->asked);
    }
    if (S->assist) {
        local_line(y, line, emit);
        return true;
    }
    unsigned next = i + 1 == LINES ? 0 : i + 1;
    if (!space_for(next, false))
        return false;
    source_t *slot = &Q->incoming[i];
    if ((uintptr_t)line & 3)
        memcpy(slot->pixels, line, sizeof slot->pixels);
    else {
        const pair_t *in = (const pair_t *)(const void *)line;
        pair_t *out = (pair_t *)(void *)slot->pixels;
        for (unsigned x = 0; x < GFX_W / 2; x += 4) {
            uint32_t a = in[x], b = in[x + 1], c = in[x + 2], d = in[x + 3];
            out[x] = a;
            out[x + 1] = b;
            out[x + 2] = c;
            out[x + 3] = d;
        }
    }
    slot->y = slot->last = y;
    if (step == SENDS && y < 159 && get(&FILTER->released) != S->asked)
        FILTER->pending = next + 1;
    else
        put(&S->head, next);
    return true;
}

bool s3_send_ready(void)
{
    if (step != SENDS || get(&S->done) == S->asked)
        return true;
    /* The last pair of DMA strips no longer uses the surface.
     * CPU0 can now handle a whole group even if the ring fills. */
    return S->direct && S->mapped && get(&FILTER->released) == S->asked;
}

void s3_send_acquire(void)
{
    settle();
    if (step == OPEN || step == RESTS) {
        S->centre = false;
        if (step == RESTS && !S->direct)
            FILTER->released = S->asked;
        S->direct = true;
        S->repeat = false;
    }
}

static bool start(void)
{
    /* Check again after a pause, before changing either cache. */
    if (!s3_core1_free()) {
        step = BUSY;
        return false;
    }
    S->asked = 0;
    S->done = NOT_UP;
    S->fault = 0;
    S->through = 0;
    S->head = S->tail = 0;
    S->mapped = S->repeat = S->centre = S->cropped = false;
    /* EXTMEM_DCACHE_SHUT_CORE1_BUS, and the other cache's: the driver opens them. */
    SHUT(0x600c4004);
    SHUT(0x600c4064);
    if (!s3_core1_start(S3_CORE1_PICTURES, s3_send_entry)) {
        step = OFF;
        S->why = S3_SEND_TAKEN;
        return false;
    }
    /* The ROM's stack for CPU1 lies in the copy until then. */
    uint32_t from = cycles();
    while (get(&S->done))
        if (S->fault || cycles() - from >= LIMIT_US * s3_ticks_us) {
            stop(DEAD, S->fault ? S3_SEND_FAULT : S3_SEND_DEAF);
            return false;
        }
    /* The ROM is done with its stack. Picture numbers restart at one,
     * so a release from before a pause must not survive the restart. */
    FILTER->released = 0;
    S->assist = false;
    step = RESTS;
    return true;
}

static bool watching(void)
{
    return (step == RESTS || step == SENDS) && S->monitor;
}

void s3_g0_enter(void)
{
    /* The first open can hang before there is a picture to send. */
    if (step == OPEN && S->monitor)
        start();
    if (watching()) {
        uint32_t n = __atomic_load_n(&S->call, __ATOMIC_RELAXED);
        put(&S->call, n == CLAIMED - 1 ? 1 : n + 1);
    }
}

bool s3_g0_leave(void)
{
    if (!watching())
        return false;
    uint32_t n = __atomic_load_n(&S->call, __ATOMIC_ACQUIRE);
    if (!(n & 1))
        return false;
    if (n == CLAIMED || !change(n, n + 1))
        for (;;) {} /* CPU1 won. The hardware watchdog remains armed. */
    return true;
}

bool s3_g0_home(void)
{
    if (!watching())
        return false;
    uint32_t n = get(&S->presses);
    if (S->seen == n)
        return false;
    S->seen = n;
    return true;
}

static inline __attribute__((always_inline)) void from_frame(const void *of, unsigned x, uint16_t *strip)
{
    const uint16_t *frame = of;
    if (x == COPY_AT && !S->direct) {
        s3_send_copy(frame + SPLIT, ram_send_high, HIGH * 8, COPIED);
        s3_send_copy(frame + HIGH * 8 * GFX_W + SPLIT, ram_send_low, LOW * 8, COPIED);
    }
    s3_send_turn(frame + x, S3_DISPLAY_COLUMNS, strip, GFX_W * 2, BLOCKS);
}

bool s3_send(const desktop_t *d)
{
    /* An app that owns the surface only after acquire may have used its
     * entire turn for emulation. Keep a plain picture in flight instead of
     * waiting and sending it twice. Never retain overlays across a redraw. */
    if ((step == SENDS || step == RESTS) && S->repeat && s3_plain(d))
        return true;
    while (step == SENDS)
        look();
    if (step == RESTS) {
        if (S->mapped)
            commit_lines();
        S->cropped = S->centre;
        S->centre = S->repeat = false;
        /* Freeze the end of this picture before the next one can enter
         * the ring. CPU1 scales up to that point and opens its own window. */
        if (S->mapped && S->head != get(&S->tail)) {
            if (s3_plain(d) && !s3_display_failed() && !s3_display_by_cpu()) {
                S->through = S->head + 1;
                goto lend;
            }
            if (!space_for(0, true))
                return false;
        }
    }
    if ((step != OPEN && step != RESTS) || !s3_plain(d) || s3_display_failed() || s3_display_by_cpu() ||
        (step == OPEN && !start()))
        return false;
    /* Streaming only touches columns 19..220. A menu, a badge, a new
     * acquisition or a restart always requires a full window again. */
    _Static_assert((int)OFFSET >= S3_DISPLAY_COLUMNS, "both edges keep one whole strip");
    unsigned margin = S->cropped ? S3_DISPLAY_COLUMNS : 0;
    unsigned split = S->direct ? COPY_AT + margin : SPLIT;
    S->through = 0;
    if (!s3_region(from_frame, pixels, margin, split, margin, true, false)) {
        stop(OFF, S3_SEND_DISPLAY);
        return false;
    }
lend:
    if (!s3_display_lend()) {
        stop(OFF, S3_SEND_DISPLAY);
        return false;
    }
    S->repeat = S->direct;
    S->since = cycles();
    step = SENDS;
    put(&S->asked, S->asked + 1);
    return true;
}

bool s3_send_lost(void)
{
    if (step != SENDS)
        return false;
    look();
    return step == OFF || step == DEAD;
}

void s3_send_pause(void)
{
    settle();
    if (step == RESTS)
        stop(OPEN, S3_SEND_FINE);
}

void s3_send_open(bool emulator)
{
    if (step != CLOSED || s3_display_by_cpu())
        return;
    if (!s3_core1_free()) {
        step = BUSY;
        return;
    }
    memset(S, 0, sizeof *S);
    S->monitor = emulator;
    S->told = UINT8_MAX;
    step = OPEN;
}

void s3_send_close(void)
{
    s3_send_pause();
    step = step == DEAD || step == GONE ? GONE : CLOSED;
}

bool s3_send_news(uint32_t out[3])
{
    if (step == BUSY) {
        step = CLOSED;
        out[0] = S3_SEND_TAKEN;
        out[1] = out[2] = 0;
        return true;
    }
    if (step <= OPEN || S->told == S->why)
        return false;
    S->told = S->why;
    out[0] = S->why;
    out[1] = S->fault ? S->pc : 0;
    out[2] = S->fault ? S->fault << 8 | S->cause : S->error;
    return true;
}
