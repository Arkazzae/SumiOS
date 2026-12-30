/* SPI2 with GDMA channel 1 sends column strips to the ST7789V2. No
 * interrupts: every call moves the queue on. Without a working DMA the CPU
 * sends them. display.md. */
#include "display.h"
#include "clock.h"
#include "panel.h"
#include "board/pins.h"
#include "sweep.h"

/* Only the host test replaces the registers and the addresses. */
#ifdef S3_DISPLAY_TEST
#include "tests/display_model.h"
#define ADDRESS(p) model_address(p)
#define INTERNAL(p, n) model_internal(p, n)
#else
#define REG(addr) (*(volatile uint32_t *)(uintptr_t)(addr))
#define ADDRESS(p) ((uint32_t)(uintptr_t)(p))
/* Internal SRAM on the data bus, the only memory the DMA is given here. */
#define INTERNAL(p, n) ((uintptr_t)(p) >= 0x3fc88000u && (uintptr_t)(p) + (n) <= 0x3fd00000u)
static inline uint32_t cycles(void)
{
    uint32_t now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(now));
    return now;
}
#endif

#define BIT(n) (1u << (n))

/* soc/esp32s3/register/soc/system_reg.h. Both are shared with i2s.c and
 * vault_engine.c: only ever set the clock and clear the reset. */
#define DMA_CLOCK REG(0x600c001cu) /* SYSTEM_PERIP_CLK_EN1 */
#define DMA_RESET REG(0x600c0024u) /* SYSTEM_PERIP_RST_EN1 */
#define DMA_GATE BIT(6)

/* soc/esp32s3/register/soc/gdma_reg.h, the OUT registers of channel 1. */
#define DMA(off) REG(0x6003f000u + (off))
#define OUT_CONF0 DMA(0x120)
#define OUT_CONF1 DMA(0x124)
#define OUT_INT_RAW DMA(0x128)
#define OUT_INT_CLR DMA(0x134)
#define OUT_LINK DMA(0x140)
#define OUT_PERIPHERAL DMA(0x168)
#define OUT_RESET BIT(0)
#define OUT_EOF_MODE BIT(3)    /* EOF when the last byte left the DMA */
#define CHECK_OWNER BIT(12)
#define INT_EOF BIT(1)
#define INT_DESCRIPTOR BIT(2)
#define LINK_STOP BIT(20)
#define LINK_START BIT(21)
#define PERIPHERAL_SPI2 0      /* soc/esp32s3/include/soc/gdma_channel.h */
#define PERIPHERAL_NONE 0x3f

/* soc/esp32s3/register/soc/spi_reg.h, SPI2. The order of a DMA transfer
 * follows hal/esp32s3/include/hal/spi_ll.h. */
#define SPI(off) REG(0x60024000u + (off))
#define SPI_CMD SPI(0x00)
#define SPI_CLOCK SPI(0x0c)
#define SPI_LENGTH SPI(0x1c) /* SPI_MS_DLEN: bits - 1, 18 bits */
#define SPI_DMA SPI(0x30)    /* SPI_DMA_CONF */
#define SPI_INT_CLR SPI(0x38)
#define SPI_INT_RAW SPI(0x3c)
#define CMD_UPDATE BIT(23)
#define CMD_USER BIT(24)
#define CLOCK_UNDIVIDED BIT(31) /* SPI_CLK_EQU_SYSCLK */
#define TX_NOT_READY BIT(0)     /* SPI_DMA_OUTFIFO_EMPTY, read only */
#define TX_DMA BIT(28)
#define TX_FIFO_RESET BIT(31)
#define INT_TX_STARVED (BIT(1) | BIT(18)) /* DMA_OUTFIFO_EMPTY_ERR, MST_TX_AFIFO_REMPTY_ERR */
#define INT_DONE BIT(12)

/* soc/esp32s3/register/soc/gpio_reg.h, pins 32 and up. */
#define PINS_SET REG(0x60004014u)
#define PINS_CLEAR REG(0x60004018u)
#define SELECT BIT(PIN_PANEL_SELECT - 32)

enum {
    WIDTH = 240,
    FIRST_LINE = 40,            /* docs/hardware.md */
    FIRST_ROW = 53,
    LAST_ROW = FIRST_ROW + GFX_ROWS - 1,
    ROW_ORDER = 0x6c,           /* as s3_panel_init */
    COLUMN_ORDER = 0x48,
    LAST_COUNT = 333,           /* the highest line the panel reports */
    COLUMN_BYTES = GFX_ROWS * 2,
    FILL_US = 100,              /* for the DMA to fill the FIFO */
    UPDATE_US = 1000,
    TRANSFER_US = 10000,        /* a strip takes 0.87 ms */
    PATIENCE = 3,               /* waits that may fail before a torn picture */
    FAILURES = 2,               /* pictures in a row before the CPU takes over */
};

/* The GDMA link item: size, length, EOF and owner, buffer, next item. */
typedef struct {
    volatile uint32_t flags;
    uint32_t address, next;
} descriptor_t;
#define EOF_FLAG BIT(30)
#define OWNER BIT(31)

_Static_assert(S3_DISPLAY_STRIP <= 2 * 4095 && S3_DISPLAY_STRIP * 8 <= 1 << 18, "Two descriptors, one transfer");

/* A strip is longer than one descriptor may be. */
static _Alignas(16) descriptor_t chain[S3_DISPLAY_STRIPS][2];

static struct {
    uint8_t *memory;
    uint16_t bytes[S3_DISPLAY_STRIPS];
    uint32_t since; /* the transfer on the wire started then */
    uint32_t due;   /* the end of the last wait asked for */
    uint32_t spi_raw, dma_raw; /* the interrupt bits as fail() found them */
    uint8_t strips, head, queued, remaining, misses, error;
    bool started, handed, flying, waiting, on_wire;
    bool retry : 1; /* the failure was the DMA way's */
    bool lent : 1;  /* the other CPU calls */
} state;

/* Both outlive s3_display_stop: the CPU's way is for good. */
static bool by_cpu;
static uint8_t failures; /* failed pictures in a row, on the DMA's way */

#ifdef S3_DISPLAY_TEST
void s3_display_reboot(void);
void s3_display_reboot(void)
{
    state.started = state.retry = by_cpu = false;
    state.error = failures = 0;
}
#endif

static void select_panel(bool selected)
{
    if (selected)
        PINS_CLEAR = SELECT;
    else
        PINS_SET = SELECT;
}

/* Clock on, out of reset and set up for SPI2. Channel 1 only: the others
 * may be running, so the whole GDMA is never reset. */
static void channel(void)
{
    DMA_CLOCK |= DMA_GATE;
    DMA_RESET &= ~DMA_GATE;
    OUT_CONF0 = OUT_EOF_MODE | OUT_RESET;
    OUT_CONF0 = OUT_EOF_MODE;
    OUT_CONF1 = CHECK_OWNER;
    OUT_PERIPHERAL = PERIPHERAL_SPI2;
    OUT_INT_CLR = 0xff;
}

/* The other users of the DMA leave its clock on. If one ever turns it off or
 * resets the DMA, the setup is gone and this sees it. */
static bool intact(void)
{
    return (DMA_CLOCK & DMA_GATE) && !(DMA_RESET & DMA_GATE) &&
           (OUT_PERIPHERAL & 63) == PERIPHERAL_SPI2 && (OUT_CONF1 & CHECK_OWNER);
}

/* Stops both ends. The DMA must not read `memory` after this. */
static void halt(void)
{
    if (!by_cpu) {
        channel();
        OUT_LINK = LINK_STOP;
        OUT_PERIPHERAL = PERIPHERAL_NONE;
        state.retry = true;
        by_cpu = ++failures == FAILURES;
    }
    s3_panel_bus(); /* resets SPI2, also in the middle of a transfer */
    select_panel(false);
}

static void fail(unsigned why)
{
    state.error = (uint8_t)why;
    state.flying = state.handed = false;
    state.queued = state.remaining = 0;
    if (!by_cpu) {
        /* The resets in halt() wipe what happened. */
        state.spi_raw = SPI_INT_RAW;
        state.dma_raw = OUT_INT_RAW;
        state.on_wire = SPI_CMD & CMD_USER;
    }
    if (!state.lent) /* Else s3_display_back does it: the clocks have other users. */
        halt();
}

static bool await(volatile uint32_t *reg, uint32_t mask, unsigned us)
{
    uint32_t start = cycles();
    while (*reg & mask)
        if (cycles() - start >= us * s3_ticks_us)
            return false;
    return true;
}

/* The strip at the head has arrived. */
static void arrived(void)
{
    state.flying = false;
    state.head = (uint8_t)((state.head + 1) % state.strips);
    if (!--state.queued && !state.remaining) {
        select_panel(false);
        failures = 0; /* a whole picture ends the row */
    }
}

/* Puts the strip at the head on the wire, which is free. By the CPU it has
 * arrived on return. */
static void launch(void)
{
    if (by_cpu) {
        const void *data = state.memory + state.head * S3_DISPLAY_STRIP;
        if (s3_panel_pixels(data, state.bytes[state.head] / 2u))
            arrived();
        else
            fail(S3_DISPLAY_SPI);
        return;
    }
    if (!intact()) {
        if (state.lent) {
            fail(S3_DISPLAY_LOST);
            return;
        }
        channel();
    }
    OUT_CONF0 = OUT_EOF_MODE | OUT_RESET;
    OUT_CONF0 = OUT_EOF_MODE;
    OUT_INT_CLR = 0xff;
    SPI_INT_CLR = INT_DONE | INT_TX_STARVED;
    SPI_DMA = TX_FIFO_RESET;
    SPI_DMA = TX_DMA;
    /* The pixels and the descriptors must be in memory first. */
    __atomic_thread_fence(__ATOMIC_RELEASE);
    OUT_LINK = LINK_START | (ADDRESS(chain[state.head]) & 0xfffff);
    if (!await(&SPI_DMA, TX_NOT_READY, FILL_US)) {
        fail(S3_DISPLAY_DMA);
        return;
    }
    SPI_LENGTH = state.bytes[state.head] * 8u - 1;
    SPI_CMD = CMD_UPDATE;
    if (!await(&SPI_CMD, CMD_UPDATE, UPDATE_US)) {
        fail(S3_DISPLAY_SPI);
        return;
    }
    SPI_CMD = CMD_USER;
    state.since = cycles();
    state.flying = true;
}

bool s3_display_poll(void)
{
    if (!state.started || state.error)
        return false;
    if (state.flying) {
        if (SPI_CMD & CMD_USER) {
            if (!intact())
                fail(S3_DISPLAY_LOST);
            else if (OUT_INT_RAW & INT_DESCRIPTOR)
                fail(S3_DISPLAY_DMA);
            else if (SPI_INT_RAW & INT_TX_STARVED) /* SPI2 stops there */
                fail(S3_DISPLAY_UNDERRUN);
            else if (cycles() - state.since >= TRANSFER_US * s3_ticks_us)
                fail(S3_DISPLAY_TIMEOUT);
            return state.flying;
        }
        /* SPI2 has sent the bits. Were they the strip? */
        unsigned why = !intact() ? S3_DISPLAY_LOST
                       : SPI_INT_RAW & INT_TX_STARVED ? S3_DISPLAY_UNDERRUN
                       : (OUT_INT_RAW & (INT_EOF | INT_DESCRIPTOR)) != INT_EOF ? S3_DISPLAY_DMA : 0;
        if (why) {
            fail(why);
            return false;
        }
        arrived();
    }
    if (state.queued)
        launch();
    return state.flying;
}

uint16_t *s3_display_strip(void)
{
    if (!state.started)
        return 0;
    s3_display_poll();
    if (state.error || state.queued == state.strips)
        return 0;
    state.handed = true;
    unsigned slot = (state.head + state.queued) % state.strips;
    return (uint16_t *)(void *)(state.memory + slot * S3_DISPLAY_STRIP);
}

bool s3_display_send(unsigned columns)
{
    if (!state.started || state.error || !state.handed || !columns || columns % 8 ||
        columns > S3_DISPLAY_COLUMNS || columns > state.remaining)
        return false;
    unsigned slot = (state.head + state.queued) % state.strips;
    unsigned bytes = columns * COLUMN_BYTES, half = bytes / 2;
    const uint8_t *data = state.memory + slot * S3_DISPLAY_STRIP;
    descriptor_t *d = chain[slot];
    d[0].address = ADDRESS(data);
    d[0].next = ADDRESS(&d[1]);
    d[0].flags = OWNER | half << 12 | half;
    d[1].address = ADDRESS(data + half);
    d[1].next = 0;
    d[1].flags = OWNER | EOF_FLAG | half << 12 | half;
    state.bytes[slot] = (uint16_t)bytes;
    state.remaining = (uint8_t)(state.remaining - columns);
    state.handed = false;
    ++state.queued;
    s3_display_poll();
    return !state.error;
}

static bool command(uint8_t code, const uint8_t *args, unsigned count)
{
    return s3_panel_command(code, args, count);
}

int s3_display_window(unsigned x, unsigned columns)
{
    if (!state.started || state.error || !columns || columns % 8 || x >= WIDTH || columns > WIDTH - x)
        return -1;
    s3_display_poll();
    if (state.error)
        return -1;
    if (state.queued) { /* The bus is taken. 5 bytes a microsecond. */
        unsigned bytes = 0;
        for (unsigned i = 0; i < state.queued; ++i)
            bytes += state.bytes[(state.head + i) % state.strips];
        return (int)(bytes / 5) + 1;
    }
    select_panel(false);
    state.remaining = 0;
    SPI_DMA = 0; /* Commands come from the CPU's FIFO. */
    int wait = 0; /* At 20 MHz the refresh overtakes the picture anyway. */
    if (!by_cpu) {
        /* The panel answers with the line of the last asking: ask twice. */
        unsigned line = 0;
        for (unsigned i = 0; i < 2; ++i)
            line = s3_panel_register(0x45, 17) & 0xffffu;
        /* A line that can not be is not waited for. */
        wait = line <= LAST_COUNT ? sweep_wait((int)line, (int)x, (int)columns) : 0;
    }
    if (wait > 0) {
        uint32_t now = cycles();
        if (state.waiting && (int32_t)(now - state.due) >= 0)
            ++state.misses;
        /* If the line stood still, a torn picture is better than none. */
        if (state.misses < PATIENCE) {
            state.waiting = true;
            state.due = now + (uint32_t)wait * s3_ticks_us;
            return wait;
        }
    }
    state.waiting = false;
    state.misses = 0;
    unsigned first = FIRST_LINE + x, last = first + columns - 1;
    /* CPU1 has no flash mapping. Build the command here so it needs
     * no read from a constant array in flash. */
    uint8_t rows[4];
    rows[0] = 0;
    rows[1] = FIRST_ROW;
    rows[2] = LAST_ROW >> 8;
    rows[3] = LAST_ROW & 255;
    const uint8_t lines[] = {(uint8_t)(first >> 8), (uint8_t)first, (uint8_t)(last >> 8), (uint8_t)last};
    select_panel(true);
    if (!command(0x2a, rows, sizeof rows) || !command(0x2b, lines, sizeof lines) || !command(0x2c, 0, 0)) {
        fail(S3_DISPLAY_SPI);
        return -1;
    }
    state.remaining = (uint8_t)columns;
    return 0;
}

static bool orientation(uint8_t madctl)
{
    select_panel(true);
    bool ok = command(0x36, &madctl, 1);
    select_panel(false);
    return ok;
}

/* With the memory and strips in `state`. */
static bool begin(void)
{
    state.started = state.flying = state.handed = state.waiting = state.retry = state.lent = false;
    state.head = state.queued = state.remaining = state.misses = state.error = 0;
    s3_panel_bus(); /* 20 MHz from the FIFO */
    if (!by_cpu) {
        channel();
        by_cpu = !intact();
    }
    if (!orientation(COLUMN_ORDER)) {
        s3_panel_bus();
        return false;
    }
    if (!by_cpu) /* 40 MHz: the crystal itself, whatever the CPU runs from. */
        SPI_CLOCK = CLOCK_UNDIVIDED;
    state.started = true;
    return true;
}

bool s3_display_start(void *memory, unsigned strips)
{
    if ((state.started && !state.error) || !memory || (uintptr_t)memory % 16 || strips < 2 ||
        strips > S3_DISPLAY_STRIPS || !INTERNAL(memory, strips * S3_DISPLAY_STRIP))
        return false;
    state.memory = memory;
    state.strips = (uint8_t)strips;
    state.spi_raw = state.dma_raw = 0;
    state.on_wire = false;
    return begin();
}

bool s3_display_again(void)
{
    return state.started && state.retry && begin();
}

bool s3_display_by_cpu(void)
{
    return by_cpu;
}

bool s3_display_lend(void)
{
    if (!state.started || state.error || state.handed || by_cpu)
        return false;
    state.lent = true;
    return true;
}

void s3_display_take(void)
{
    state.since = cycles();
}

void s3_display_back(bool whole)
{
    state.lent = false;
    if (state.error)
        halt();
    else if (!whole)
        fail(S3_DISPLAY_TIMEOUT);
}

void s3_display_stop(void)
{
    if (!state.started)
        return;
    while (s3_display_poll()) {} /* every strip has its own limit */
    if (!state.error && !by_cpu) {
        channel();
        OUT_PERIPHERAL = PERIPHERAL_NONE;
    }
    /* The DMA's clock stays on: a channel that started after this one may
     * be using it. */
    s3_panel_bus(); /* 20 MHz from the FIFO, as s3_panel_draw expects */
    static const uint8_t columns[] = {0, FIRST_LINE, 1, 23}, rows[] = {0, FIRST_ROW, 0, 187};
    if (!orientation(ROW_ORDER))
        state.error = S3_DISPLAY_SPI;
    select_panel(true);
    if (!command(0x2a, columns, sizeof columns) || !command(0x2b, rows, sizeof rows))
        state.error = S3_DISPLAY_SPI;
    select_panel(false);
    state.started = false;
    state.memory = 0;
}

bool s3_display_failed(void)
{
    return state.error != 0;
}

unsigned s3_display_error(void)
{
    return state.error;
}

bool s3_display_fault(uint32_t *spi_raw, uint32_t *dma_raw)
{
    *spi_raw = state.spi_raw;
    *dma_raw = state.dma_raw;
    return state.on_wire;
}
