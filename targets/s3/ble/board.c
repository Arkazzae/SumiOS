/* See board.h. Register facts are in ../radio/notes/phy.md and ble.md. */
#include "board.h"
#if S3_BLE_TX
#include "../clock.h"
#include <string.h>
#ifdef __XTENSA__
#include "ram_plan.h"
_Static_assert(sizeof(s3_ble_memory_t) == RAM_BLE_SIZE, "tools/ram/buffers.json");
#endif

enum {
    CPU_PERIOD = 0x600C0010u,
    SYSCLK = 0x600C0060u,
    BB_CFG = 0x6002600Cu,
    BB_ON = 1u << 1,            /* the Wi-Fi baseband */
    RX_CONTROL = 0x60033084u,   /* of the Wi-Fi MAC */
    ANALOG_0 = 0x6000E000u,     /* the two command words of the analog bus */
    ANALOG_1 = 0x6000E004u,
    POLL_LOOP = 64,             /* reads of one register in a row */
    /* The core receives 2 MHz above what it sends on. */
    LOWEST = BLE_TX_LOW, HIGHEST = BLE_TX_HIGH + 2, STEP = 2,
    ANY_CHANNEL = 1,            /* phy_start tunes to one of Wi-Fi's */
};
static const uint32_t RX_ON = 1u << 31; /* in RX_CONTROL */

#ifdef __XTENSA__
static const s3_ble_port_t port; /* The chip itself: no room for hooks that nobody sets. */
#else
static s3_ble_port_t port;
#endif

static struct {
    s3_ble_memory_t *lent;      /* NULL while off */
    ble_radio_t *radio;
    uint32_t turn, polled;      /* as in wifi/radio.c */
    uint8_t mhz, polls;
    bool refused, up;
    volatile bool told;
    s3_ble_facts_t facts;
} s;

/* ---- The chip, or a model of it --------------------------------------------- */

static uint32_t rd(uint32_t a)
{
    return port.read ? port.read(port.context, a) : *(volatile uint32_t *)(uintptr_t)a;
}

static void wr(uint32_t a, uint32_t v)
{
    if (port.write)
        port.write(port.context, a, v);
    else
        *(volatile uint32_t *)(uintptr_t)a = v;
}

static uint32_t cycles(void)
{
#ifdef __XTENSA__
    if (!port.cycles) {
        uint32_t v;
        __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
        return v;
    }
#endif
    return port.cycles(port.context);
}

/* ---- The start, in slices ------------------------------------------------------- */

static void breathe(void)
{
    if (s3_fiber_self() != &s.lent->fiber || cycles() - s.turn < S3_BLE_SLICE_US * s.mhz)
        return;
    if (!s3_fiber_yield())
        s3_fiber_exit(PHY_TIMEOUT);
}

/* A slice may end only where no change of a shared register is open: in a delay,
 * or far into a poll loop, but not in one of the analog bus. */
static uint32_t phy_read(void *context, uint32_t a)
{
    (void)context;
    if (a != s.polled) {
        s.polled = a;
        s.polls = 0;
    } else if (s.polls < POLL_LOOP) {
        ++s.polls;
    } else if (a != ANALOG_0 && a != ANALOG_1) {
        breathe();
    }
    return rd(a);
}

static void phy_write(void *context, uint32_t a, uint32_t v)
{
    (void)context;
    s.polled = 0;
    if (a == BB_CFG && v & BB_ON) {
        /* Out of reset the Wi-Fi MAC receives, into wherever its ring was. */
        wr(RX_CONTROL, rd(RX_CONTROL) & ~RX_ON);
        if (rd(RX_CONTROL) & RX_ON) {
            s.refused = true;
            return;
        }
    }
    wr(a, v);
}

static void phy_delay(void *context, unsigned us)
{
    (void)context;
    s.polled = 0;
    do {
        unsigned part = us < S3_BLE_SLICE_US / 4 ? us : S3_BLE_SLICE_US / 4;
        uint32_t from = cycles();
        while (cycles() - from < part * s.mhz) {}
        breathe();
        us -= part;
    } while (us);
}

/* ---- What the driver asks for ------------------------------------------------------ */

static const ble_tx_data_t *data(void)
{
    return port.data ? port.data : &ble_tx_data;
}

static uint32_t core_read(void *context, uint32_t a)
{
    (void)context;
    return rd(a);
}

static void core_write(void *context, uint32_t a, uint32_t v)
{
    (void)context;
    wr(a, v);
}

static uint32_t address(void *context, const volatile void *p)
{
    (void)context;
    return port.address ? port.address(port.context, p) : (uint32_t)(uintptr_t)p;
}

static uint32_t hold(void *context)
{
    (void)context;
    return s3_ble_hold();
}

static void release(void *context, uint32_t held)
{
    (void)context;
    s3_ble_release(held);
}

static void notify(void *context)
{
    (void)context;
    s.told = true;
}

static bool fill(void *context)
{
    (void)context;
    s.facts.phy = (uint8_t)phy_hop_fill(&s.lent->phy, LOWEST, HIGHEST, STEP);
    return s.facts.phy == PHY_OK;
}

static bool vouch(void *context)
{
    (void)context;
    return ble_tx_release(&s.lent->tx, &s.lent->phy, data());
}

static int power(void *context, unsigned mhz, unsigned gain)
{
    (void)context;
    return ble_tx_power(&s.lent->tx, data(), mhz, gain);
}

static void silence(void *context)
{
    (void)context;
    ble_tx_hold(&s.lent->tx, &s.lent->phy);
}

/* On the fiber. */
static int bring_up(void *context)
{
    static const phy_io_t io = {phy_read, phy_write, phy_delay};
    static const ble_scan_io_t core = {core_read, core_write};
    s3_ble_memory_t *m = context;
    if (s3_fiber_cancelled())
        return S3_BLE_PHY;
    const phy_config_t config = {.io = &io};
    phy_status_t phy = phy_start(&m->phy, &config, ANY_CHANNEL);
    s.facts.phy = (uint8_t)phy;
    if (s.refused)
        return S3_BLE_NOT_QUIET;
    if (phy != PHY_OK && phy != PHY_UNMEASURED)
        return S3_BLE_PHY;
    /* Before the driver: a path that had to be cut leaves the core without power. */
    if (!ble_tx_open(&m->tx, &m->phy, data()))
        return S3_BLE_PATH;
    const ble_peripheral_config_t driver = {
        .ll = &m->ll, .io = &core, .address = address, .hold = hold, .restore = release, .notify = notify,
        .fill = fill, .vouch = vouch, .power = power, .silence = silence,
        .timing = data()->timing, .timing_count = data()->timing_count, .gain = data()->gain,
        .ppm = BLE_TX_PPM, .latency = BLE_TX_LATENCY,
    };
    s.facts.core = (int8_t)ble_peripheral_start(&m->driver, &driver, &m->core, s.radio);
    return s.facts.core == BLE_CORE_OK ? S3_BLE_OK : S3_BLE_CORE;
}

static void interrupt(void *driver)
{
    ble_peripheral_interrupt(driver);
}

static int failed(s3_ble_error_t error)
{
    s3_ble_radio_stop();
    s.facts.error = (uint8_t)error;
    return -1;
}

void s3_ble_radio_init(const s3_ble_port_t *hooks)
{
    memset(&s, 0, sizeof s);
#ifdef __XTENSA__
    (void)hooks;
#else
    port = hooks ? *hooks : (s3_ble_port_t){0};
#endif
}

int s3_ble_radio_start(s3_ble_memory_t *m, ble_radio_t *radio, uint32_t now)
{
    if (s.up)
        return 1;
    if (!s.lent) {
        s.facts = (s3_ble_facts_t){0};
        /* Before the first register: without the data no start can end well. */
        if (!ble_tx_complete(data()))
            return failed(S3_BLE_NO_DATA);
        unsigned mhz = s3_clock_mhz(rd(SYSCLK), rd(CPU_PERIOD));
        if (mhz < 80)
            return failed(S3_BLE_BAD_CLOCK);
        s.mhz = (uint8_t)mhz;
        s.lent = m;
        s.radio = radio;
        s.refused = s.told = false;
        memset(&m->phy, 0, sizeof m->phy);
        memset(&m->tx, 0, sizeof m->tx);
        memset(&m->driver, 0, sizeof m->driver);
        memset(&m->fiber, 0, sizeof m->fiber);
        s3_fiber_start(&m->fiber, m->stack, sizeof m->stack, bring_up, m);
    }
    s.turn = cycles();
    s.polled = 0;
    s3_fiber_state_t state = s3_fiber_step(&m->fiber, now);
    uint32_t took = (cycles() - s.turn) / s.mhz;
    if (took > s.facts.longest)
        s.facts.longest = took;
    ++s.facts.slices;
    if (state == S3_FIBER_BROKEN)
        return failed(S3_BLE_STACK_LOST);
    if (state != S3_FIBER_DONE)
        return 0;
    s.facts.peak = (uint16_t)s3_fiber_peak(&m->fiber);
    if (m->fiber.result != S3_BLE_OK)
        return failed((s3_ble_error_t)m->fiber.result);
    s.up = true;
    m->warmed = now;
    /* The calibration is over: its stack is the interrupt's now. */
    s3_ble_attach(m->stack, sizeof m->stack, interrupt, &m->driver);
    return 1;
}

void s3_ble_radio_stop(void)
{
    s3_ble_memory_t *m = s.lent;
    if (!m)
        return;
    if (s.up) {
        s3_ble_detach();
    } else if (m->fiber.state != S3_FIBER_DONE && m->fiber.state != S3_FIBER_BROKEN) {
        /* In the middle of a start. Its next step ends the fiber. */
        s3_fiber_cancel(&m->fiber);
        s3_fiber_step(&m->fiber, 0);
    }
    ble_peripheral_stop(&m->driver);
    if (m->phy.config.io) {
        bool powered = ble_tx_close(&m->tx, &m->phy);
        wr(BB_CFG, rd(BB_CFG) & ~(uint32_t)BB_ON);
        if (powered)
            phy_stop(&m->phy);
    }
    s.lent = NULL;
    s.up = s.told = false;
}

bool s3_ble_radio_told(void)
{
    bool told = s.told;
    if (told)
        s.told = false;
    return told;
}

void s3_ble_radio_warm(uint32_t now)
{
    if (!s.up || now - s.lent->warmed < S3_BLE_WARM)
        return;
    s.lent->warmed = now;
    ble_tx_warm(&s.lent->tx, &s.lent->phy, data());
}

bool s3_ble_radio_broken(void)
{
    return s.up && (s.lent->driver.broken || !s.lent->tx.released);
}

const s3_ble_facts_t *s3_ble_radio_facts(void)
{
    return &s.facts;
}
#endif
