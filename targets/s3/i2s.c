/* I2S0, Philips 16-bit mono in a two-slot frame. Two mutually
 * exclusive directions share the same GDMA channel and descriptor ring. */
#include "i2s.h"
#include "board/audio.h"
#include "board/pins.h"
#include <string.h>

typedef struct {
    volatile uint32_t flags;
    uint32_t address, next;
} descriptor_t;

typedef struct {
    uint32_t mux, route;
} pad_t;

static _Alignas(16) int16_t blocks[S3_BUFFERS][S3_FRAMES];
static _Alignas(16) descriptor_t ring[S3_BUFFERS];
static const unsigned pins[] = {PIN_SOUND_CLOCK, PIN_SOUND_OUT, PIN_SOUND_FRAME};
static const unsigned signals[] = {22, 25, 24};
static pad_t saved[3];
static uint32_t gates, resets, output;
static bool started, claimed, receiving;
static uint32_t mic_mux, mic_route;
static unsigned head;
static unsigned notes_only; /* A bit for each block, see s3_tx_publish. */

#define BIT(n) (1u << (n))
#define OWNER BIT(31)
#define EOF_FLAG BIT(30)
#define SIZE (sizeof blocks[0])
#define I2S(off) REG(0x6000f000u + (off))
#define DMA(off) REG(0x6003f000u + (off))
#define SYS(off) REG(0x600c0000u + (off))
#define GPIO(off) REG(0x60004000u + (off))
#define MUX(n) REG(0x60009004u + 4u * (n))
#define ROUTE(n) GPIO(0x554u + 4u * (n))
#define MIC_ROUTE GPIO(0x1b8) /* Matrix input 25, I2S0I_SD. */
#define ENABLE(n) BIT((n) - 32u)
#define PAD_MASK (ENABLE(PIN_SOUND_CLOCK) | ENABLE(PIN_SOUND_OUT) | ENABLE(PIN_SOUND_FRAME))

#ifdef S3_I2S_TEST
#include "tests/i2s_model.h"
#else
#define REG(addr) (*(volatile uint32_t *)(uintptr_t)(addr))
#define OWNED(n) (ring[n].flags & OWNER)
#endif

_Static_assert(sizeof(descriptor_t) == 12 && SIZE <= 4092 && !(SIZE % 4), "GDMA format");
_Static_assert(AUDIO_RATE * 256ULL * 3125 == 40000000ULL * 882, "clock ratio");

static void give(unsigned n)
{
    /* Publish the owner bit only after both samples and pointers are visible. */
    __atomic_thread_fence(__ATOMIC_RELEASE);
    ring[n].flags = OWNER | SIZE | (receiving ? 0 : EOF_FLAG | (SIZE << 12));
}

#ifdef S3_I2S_TEST
/* Model register calls make the inlined pin setup too large for SRAM0 in QEMU. */
__attribute__((noinline))
#endif
static void connect(void)
{
    output = GPIO(0x2c) & PAD_MASK;
    for (unsigned i = 0; i < 3; ++i) {
        unsigned n = pins[i];
        saved[i] = (pad_t){MUX(n), ROUTE(n)};
        if (receiving && n == PIN_SOUND_OUT)
            continue;
        ROUTE(n) = BIT(10) | (receiving ? (n == PIN_SOUND_CLOCK ? 26u : 27u) : signals[i]);
        MUX(n) = BIT(12) | (2u << 10);
    }
    if (receiving) {
        mic_mux = MUX(PIN_SOUND_IN);
        mic_route = MIC_ROUTE;
        MUX(PIN_SOUND_IN) = BIT(12) | BIT(9); /* GPIO function, input enabled. */
        MIC_ROUTE = BIT(7) | PIN_SOUND_IN;
        GPIO(0x30) = PAD_MASK & ~ENABLE(PIN_SOUND_OUT);
    } else {
        GPIO(0x30) = PAD_MASK;
    }
}

static void stop(bool rx)
{
    if (!started || rx != receiving)
        return;
    if (rx) {
        I2S(0x20) &= ~BIT(2);
        DMA(0x20) = BIT(21); /* Stop the inlink. */
        DMA(0x00) = BIT(0);
        DMA(0x48) = 63;
        DMA(0x14) = 0x3ff;
        I2S(0x30) = 0;
        MIC_ROUTE = mic_route;
        MUX(PIN_SOUND_IN) = mic_mux;
    } else {
        I2S(0x24) &= ~BIT(2);
        DMA(0x80) = BIT(20); /* Stop the outlink. */
        DMA(0x60) = BIT(0);
        DMA(0xa8) = 63;
        DMA(0x74) = 0xff;
    }
    I2S(0x34) = 0;
    SYS(0x20) |= BIT(4);
    /* WS borrows GPIO43 from the ROM console. */
    GPIO(0x34) = PAD_MASK;
    for (unsigned i = 0; i < 3; ++i) {
        ROUTE(pins[i]) = saved[i].route;
        MUX(pins[i]) = saved[i].mux;
    }
    GPIO(0x30) = output;
    SYS(0x20) = (SYS(0x20) & ~BIT(4)) | (resets & BIT(4));
    SYS(0x18) = (SYS(0x18) & ~BIT(4)) | (gates & BIT(4));
    /* The GDMA keeps its clock: another driver may be using a channel. */
    if (rx)
        memset(blocks, 0, sizeof blocks);
    started = claimed = false;
}

static bool start(bool rx)
{
    if (started)
        return false;
    receiving = rx;
    memset(blocks, 0, sizeof blocks);
    for (unsigned i = 0; i < S3_BUFFERS; ++i) {
        ring[i].address = (uint32_t)(uintptr_t)blocks[i];
        ring[i].next = (uint32_t)(uintptr_t)&ring[(i + 1) % S3_BUFFERS];
        give(i);
    }
    head = 0;
    notes_only = BIT(S3_BUFFERS) - 1; /* The silence of the start is nobody's. */
    gates = SYS(0x18);
    resets = SYS(0x20);
    SYS(0x18) |= BIT(4);
    SYS(0x1c) |= BIT(6);
    SYS(0x20) |= BIT(4);
    SYS(0x20) &= ~BIT(4);
    SYS(0x24) &= ~BIT(6);

    /* Start at divide-by-two before changing the fractional divider.
     * XTAL / (3 + 479/882) / 8 gives 32 bit clocks per 44.1 kHz frame.
     * For the inverted fraction, 882 = (X+1)*Z + Y = 2*403 + 76. */
    unsigned clock = BIT(29) | BIT(26);
    unsigned divider = rx ? 0x38 : 0x3c, source = rx ? 0x30 : 0x34;
    unsigned config = rx ? 0x20 : 0x24;
    if (rx)
        I2S(0x34) = BIT(29); /* I2S module clock. RX selects its own MCLK. */
    I2S(source) = clock | 2;
    I2S(divider) = 1u << 9;
    I2S(divider) = BIT(27) | BIT(18) | (76u << 9) | 403u;
    I2S(source) = clock | 3;
    I2S(config) = 3; /* Reset this direction and FIFO. */
    unsigned mode = BIT(19) | BIT(15) | BIT(12) | BIT(9) | BIT(5);
    unsigned format = BIT(29) | (15u << 24) | (15u << 18) | (15u << 13) | (7u << 7) | 15u;
    if (rx) {
        I2S(0x28) = format;
        I2S(0x50) = BIT(16) | 1; /* Only the first slot is valid. */
        I2S(0x64) = SIZE;
        DMA(0x00) = 1;
        DMA(0x00) = 0;
        DMA(0x04) = BIT(12) | 12; /* Owner check and default FIFO threshold. */
        DMA(0x10) = 0;
        DMA(0x14) = 0x3ff;
        DMA(0x48) = 3;
    } else {
        mode |= BIT(13) | BIT(6);
        I2S(0x2c) = format | BIT(30);
        I2S(0x54) = BIT(16) | 1; /* Two slots, duplicate the left sample. */
        DMA(0x60) = 1;
        DMA(0x60) = BIT(3) | BIT(2); /* Write back ownership at end of transfer. */
        DMA(0x64) = BIT(12);          /* Stop on starvation, never replay a stale block. */
        DMA(0x70) = 0;
        DMA(0x74) = 0xff;
        DMA(0xa8) = 3;
    }
    I2S(config) = mode;
    connect();
    started = true;
    I2S(config) = mode | BIT(8);
    for (unsigned poll = 0; poll < 2000; ++poll) {
        if (I2S(config) & BIT(8))
            continue;
        if ((I2S(source) & (clock | 255)) != (clock | 3) ||
            (DMA(rx ? 0x48 : 0xa8) & 63) != 3)
            break;
        DMA(rx ? 0x20 : 0x80) = (rx ? BIT(22) : BIT(21)) | ((uintptr_t)ring & 0xfffff);
        I2S(config) = mode | BIT(2);
        return true;
    }
    stop(rx);
    return false;
}

static int take(bool rx)
{
    if (!started || rx != receiving || claimed ||
        (rx ? DMA(0x08) & 0x3dc : DMA(0x68) & 0xfc))
        return -1;
    uint32_t flags = ring[head].flags;
    if (flags & OWNER)
        return 0;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (rx && ((flags >> 12) & 4095) != SIZE)
        return -1;
    claimed = true;
    return 1;
}

static void release(bool rx)
{
    if (!claimed || receiving != rx)
        return;
    give(head);
    head = (head + 1) % S3_BUFFERS;
    claimed = false;
}

bool s3_tx_start(void) { return start(false); }
void s3_tx_stop(void) { stop(false); }

void s3_tx_publish(bool notes)
{
    if (!claimed || receiving)
        return;
    notes_only = (notes_only & ~BIT(head)) | (unsigned)notes << head;
    release(false);
}

void s3_tx_keep(void) { notes_only = 0; }

unsigned s3_tx_slot(unsigned back)
{
    return (head + S3_BUFFERS - back) % S3_BUFFERS;
}

/* What may still change. A block goes back to the CPU once its last byte has left the FIFOs of the
 * GDMA channel, so the first block with the owner bit is in transfer. These FIFOs hold 24 + 128 +
 * 16 bytes (reference manual, 3.4.4), and the channel goes to the next descriptor when it has read
 * the last byte of one. So of the block after the one in transfer up to 168 of 512 bytes may be
 * read, and of the one after that nothing. That one is reached at the earliest when 344 bytes of
 * the block between have left, 3.9 ms after a change of the bits seen here, while the copy below
 * takes microseconds. The 256 bytes of the I2S FIFO lie behind the owner bit and add nothing. */
unsigned s3_tx_again(void)
{
    unsigned back = 0;
    if (!started || receiving)
        return 0;
    while (back < S3_BUFFERS - 2 && notes_only >> s3_tx_slot(back + 1) & 1)
        ++back;
    /* From the oldest one, so that the last look at the DMA is the one that counts. */
    while (back && !OWNED(s3_tx_slot(back + 2)))
        --back;
    return back;
}

bool s3_tx_rewrite(unsigned back, const int16_t *samples)
{
    if (!back || back > s3_tx_again())
        return false;
    memcpy(blocks[s3_tx_slot(back)], samples, SIZE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    return true;
}

int s3_tx_take(int16_t **samples)
{
    int slot = take(false);
    if (slot > 0)
        *samples = blocks[head];
    return slot;
}

bool s3_rx_start(void) { return start(true); }
void s3_rx_stop(void) { stop(true); }
void s3_rx_release(void) { release(true); }

int s3_rx_take(const int16_t **samples)
{
    int slot = take(true);
    if (slot > 0)
        *samples = blocks[head];
    return slot;
}

/* The owner check stops the inlink with a descriptor error (bit 3) when it comes round to a block
 * that is not released, so then every block is complete. A link that is broken stops it with some
 * still the DMA's. A FIFO that ran over meanwhile (bits 6 and 8) belongs to an overrun. */
bool s3_rx_overrun(void)
{
    if (!started || !receiving || claimed || (DMA(0x08) & 0x29c) != BIT(3))
        return false;
    for (unsigned i = 0; i < S3_BUFFERS; ++i)
        if ((ring[i].flags & OWNER) || ((ring[i].flags >> 12) & 4095) != SIZE)
            return false;
    return true;
}
