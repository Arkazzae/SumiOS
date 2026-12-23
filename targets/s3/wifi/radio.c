/* See radio.h. Register facts are in ../radio/notes/wifi-mac.md and
 * ../radio/notes/phy.md, the choices made here in
 * ../radio/notes/wifi-driver.md. */
#include "radio.h"
#include "../clock.h"
#include "../fiber.h"
#include <string.h>

enum {
    CPU_PERIOD = 0x600C0010u,
    SYSCLK = 0x600C0060u,
    BB_CFG = 0x6002600Cu,
    BB_ON = 1u << 1,           /* the Wi-Fi baseband */
    WIFI_RST = 0x60026018u,
    MAC_RST = 1u << 2,
    ANALOG_0 = 0x6000E000u,    /* the two command words of the analog bus */
    ANALOG_1 = 0x6000E004u,
    RX_CONTROL = WIFI_MAC_BASE + 0x084,
    POLL_LOOP = 64,            /* reads of one register in a row */
    FIRST_CHANNEL = 1,
#if S3_WIFI_TX
    TX_SLOTS = 2,
    GOODBYE_US = 20000,
#endif
};

static const uint32_t RX_ON = 1u << 31; /* in RX_CONTROL */

struct s3_radio_memory {
    phy_t phy;
    wifi_mac_t mac;
    s3_fiber_t fiber;
    wifi_driver_t inner;       /* the MAC driver's own calls */
    wifi_mac_desc_t desc[S3_WIFI_BUFFERS];
#if S3_WIFI_TX
    phy_tx_t path;
    wifi_tx_t tx;
    wifi_mac_desc_t tx_desc[TX_SLOTS];
    uint8_t tx_buffers[WIFI_TX_BUFFERS(TX_SLOTS)] __attribute__((aligned(4)));
#endif
    /* Also the stack of the calibration. */
    uint8_t buffers[WIFI_MAC_BUFFERS(S3_WIFI_BUFFERS, WIFI_MAC_BUFFER)] __attribute__((aligned(16)));
};
_Static_assert(sizeof ((s3_radio_memory_t *)0)->buffers >= S3_RADIO_STACK, "room for the stack");
#ifdef __XTENSA__
_Static_assert(sizeof(s3_radio_memory_t) <= 26288, "its part of the memory in system.c");
#endif

/* ---- The chip, or a model of it --------------------------------------------- */

static uint32_t rd(const s3_radio_t *r, uint32_t a)
{
    return r->port.read ? r->port.read(r->port.context, a) : *(volatile uint32_t *)(uintptr_t)a;
}

static void wr(const s3_radio_t *r, uint32_t a, uint32_t v)
{
    if (r->port.write)
        r->port.write(r->port.context, a, v);
    else
        *(volatile uint32_t *)(uintptr_t)a = v;
}

static void field(const s3_radio_t *r, uint32_t a, uint32_t mask, uint32_t v)
{
    wr(r, a, (rd(r, a) & ~mask) | v);
}

static uint32_t cycles(const s3_radio_t *r)
{
#ifdef __XTENSA__
    if (!r->port.cycles) {
        uint32_t v;
        __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
        return v;
    }
#endif
    return r->port.cycles(r->port.context);
}

static void wait_us(const s3_radio_t *r, unsigned us)
{
    uint32_t from = cycles(r);
    while (cycles(r) - from < us * r->mhz) {}
}

#if S3_WIFI_TX
bool s3_radio_is_cut(const s3_radio_t *r)
{
    return r->lent && r->lent->path.cut;
}
#endif

static bool cut(const s3_radio_t *r)
{
#if S3_WIFI_TX
    return s3_radio_is_cut(r);
#else
    (void)r;
    return false;
#endif
}

static void longest(uint32_t *us, const s3_radio_t *r, uint32_t from)
{
    uint32_t took = (cycles(r) - from) / r->mhz;
    if (took > *us)
        *us = took;
}

/* ---- The calibration, in slices ------------------------------------------------ */

/* Give the turn back when the slice is used up. After a cancel the fiber
 * ends here. */
static void breathe(s3_radio_t *r)
{
    if (s3_fiber_self() != &r->lent->fiber || cycles(r) - r->turn < S3_RADIO_SLICE_US * r->mhz)
        return;
    if (!s3_fiber_yield())
        s3_fiber_exit(PHY_TIMEOUT);
}

/* The PHY code changes shared registers by reading and writing them back.
 * Others may use those registers between two slices, so a slice may end only
 * where no such change is open: in a delay, or far into a poll loop. A poll
 * of the analog bus does not count, for a command is on its way there. */
static uint32_t phy_read(void *context, uint32_t a)
{
    s3_radio_t *r = context;
    if (a != r->polled) {
        r->polled = a;
        r->polls = 0;
    } else if (++r->polls >= POLL_LOOP && a != ANALOG_0 && a != ANALOG_1) {
        breathe(r);
    }
    return rd(r, a);
}

static void phy_write(void *context, uint32_t a, uint32_t v)
{
    s3_radio_t *r = context;
    r->polled = 0;
    if (a == BB_CFG && v & BB_ON) {
        /* Out of reset the MAC receives, into wherever its ring was. Stop it
         * before it can hear anything. The PHY code has already shut the
         * transmitter and the filters that acknowledge. */
        wr(r, RX_CONTROL, rd(r, RX_CONTROL) & ~RX_ON);
        if (rd(r, RX_CONTROL) & RX_ON) {
            r->refused = true;
            return;
        }
    }
    wr(r, a, v);
}

static void phy_delay(void *context, unsigned us)
{
    s3_radio_t *r = context;
    r->polled = 0;
    /* A long wait gives turns back as well. It may only get longer. */
    do {
        unsigned part = us < S3_RADIO_SLICE_US / 4 ? us : S3_RADIO_SLICE_US / 4;
        wait_us(r, part);
        breathe(r);
        us -= part;
    } while (us);
}

#if S3_WIFI_TX
static phy_status_t open_path(s3_radio_t *r)
{
    static const phy_tx_gain_t none;
    const phy_tx_data_t *d = r->port.data;
    return phy_tx_open(&r->lent->path, &r->lent->phy, d ? &d->cal : NULL, d ? d->gain : none,
                       d ? &d->evidence : NULL);
}

/* Let the MAC send on the channel now tuned, if the evidence covers it. Its
 * queue must be idle. */
static void release(s3_radio_t *r)
{
    if (!cut(r))
        r->facts.release = (uint8_t)phy_tx_release(&r->lent->path);
}
#endif

static int calibrate(void *context)
{
    static const phy_io_t io = {phy_read, phy_write, phy_delay};
    s3_radio_t *r = context;
    if (s3_fiber_cancelled())
        return PHY_TIMEOUT;
    r->powered = true;
    const phy_config_t config = {.io = &io, .context = r};
#if S3_WIFI_TX
    phy_status_t s = phy_start(&r->lent->phy, &config, FIRST_CHANNEL);
    if (s != PHY_OK && s != PHY_UNMEASURED)
        return s;
    /* Before the MAC, whose queue is idle now. Refused, the radio listens. */
    r->facts.path = (uint8_t)open_path(r);
    return cut(r) ? PHY_TX_NOT_OFF : s;
#else
    return phy_start(&r->lent->phy, &config, FIRST_CHANNEL);
#endif
}

/* ---- What the MAC driver asks for ------------------------------------------------ */

static uint32_t mac_read(void *context, unsigned offset)
{
    if (cut(context))
        return 0;
    return rd(context, WIFI_MAC_BASE + offset);
}

static void mac_write(void *context, unsigned offset, uint32_t v)
{
    if (cut(context))
        return;
    wr(context, WIFI_MAC_BASE + offset, v);
}

static uint32_t mac_address(void *context, const void *p)
{
    const s3_radio_t *r = context;
    return r->port.address ? r->port.address(r->port.context, p) : (uint32_t)(uintptr_t)p;
}

static void mac_reset(void *context)
{
    s3_radio_t *r = context;
    /* On an error the baseband stays off, and so does the radio. */
    phy_status_t s = phy_mac_reset(&r->lent->phy);
    if (s != PHY_OK)
        r->facts.phy = (uint8_t)s;
}

static void mac_tune(void *context, unsigned channel)
{
    s3_radio_t *r = context;
    uint32_t from = cycles(r);
#if S3_WIFI_TX
    s3_radio_memory_t *m = r->lent;
    /* A line that had to be cleared by hand ends the set-up. */
    bool set_up = m->phy.tx == &m->path;
    phy_status_t s = phy_tx_tune(&m->path, channel);
    if (s == PHY_TX_REFUSED || s == PHY_CAL_FAILED)
        s = PHY_OK; /* It tuned, and stays held off. */
    if (s == PHY_OK || s == PHY_UNMEASURED) {
        if (set_up && m->phy.tx != &m->path)
            r->facts.path = (uint8_t)open_path(r);
        /* phy_tx_tune releases only what was released on the channel before. */
        if (!m->path.released)
            release(r);
    }
#else
    phy_status_t s = phy_tune(&r->lent->phy, channel);
#endif
    /* The next retune starts afresh. Until then this channel stays silent. */
    r->facts.failed_tunes += s != PHY_OK && s != PHY_UNMEASURED;
    longest(&r->facts.tune, r, from);
}

static void mac_receive(void *sink, const wifi_mac_rx_t *rx)
{
    (void)sink;
    s3_wifi_receive(rx->frame, rx->size, rx->rssi, rx->channel, false);
}

static uint32_t mac_milliseconds(void *context)
{
    const s3_radio_t *r = context;
    return r->port.milliseconds(r->port.context);
}

static bool mac_random(void *context, uint8_t *out, unsigned size)
{
    const s3_radio_t *r = context;
    return r->port.random && r->port.random(r->port.context, out, size);
}

#if S3_WIFI_TX
static void mac_delay(void *context, unsigned us)
{
    wait_us(context, us);
}

/* Both rates are the slowest of their kind: the power is low. */
static const wifi_tx_config_t own = {
    .power = wifi_radio_power, .power_cap = WIFI_TX_POWER_CEILING, .delay_us = mac_delay,
    .basic = WIFI_RATE_1M, .data = WIFI_RATE_6M, .tries = WIFI_TX_TRIES,
};
#endif

static bool listen(s3_radio_t *r)
{
    static const wifi_mac_io_t io = {mac_read, mac_write};
    s3_radio_memory_t *m = r->lent;
    const wifi_mac_config_t c = {
        .context = r, .sink = r, .io = &io, .address = mac_address, .reset = mac_reset,
        .tune = mac_tune, .receive = mac_receive, .milliseconds = mac_milliseconds,
        .random = mac_random,
    };
    /* From here on the hardware may write to the memory. */
    r->listening = true;
    r->facts.mac = (int8_t)wifi_mac_start(&m->mac, &c, m->desc, m->buffers, S3_WIFI_BUFFERS,
                                          WIFI_MAC_BUFFER);
    if (r->facts.phy != PHY_OK && r->facts.phy != PHY_UNMEASURED) {
        r->facts.error = S3_RADIO_PHY;
        return false;
    }
    if (r->facts.mac != WIFI_MAC_OK) {
        r->facts.error = S3_RADIO_MAC;
        return false;
    }
    m->mac.channel = FIRST_CHANNEL;
#if S3_WIFI_TX
    if (!wifi_tx_start(&m->tx, &m->mac, r->port.tx ? r->port.tx : &own, m->tx_desc, m->tx_buffers,
                       TX_SLOTS)) {
        r->facts.error = S3_RADIO_MAC;
        return false;
    }
    wifi_tx_driver(&m->tx, &m->inner);
    r->power.tx = &m->path;
    r->warmed = mac_milliseconds(r); /* phy_start has read it */
    release(r);
    if (cut(r)) {
        r->facts.error = S3_RADIO_PHY;
        return false;
    }
#if !WIFI_TX_PRODUCT
    if (r->port.run)
        wifi_tx_arm(&m->tx, r->port.run);
#endif
#else
    wifi_mac_driver(&m->mac, &m->inner);
#endif
    return true;
}

/* ---- Off -------------------------------------------------------------------------- */

static void off(s3_radio_t *r)
{
    s3_radio_memory_t *m = r->lent;
    if (!m)
        return;
#if S3_WIFI_TX
    if (r->listening && m->tx.mac && !cut(r)) {
        /* A goodbye may be on its way. */
        for (unsigned us = 0; us < GOODBYE_US && m->tx.used; us += 20) {
            wait_us(r, 20);
            wifi_tx_poll(&m->tx, 0);
        }
        wifi_tx_disarm(&m->tx);
    }
    /* With the MAC's queue idle, and before the PHY goes. */
    if (m->path.phy && !cut(r))
        phy_tx_off(&m->path);
    r->power.tx = NULL;
#endif
    wr(r, BB_CFG, rd(r, BB_CFG) & ~(uint32_t)BB_ON);
    if (r->listening)
        wifi_mac_stop(&m->mac);
    /* A frame may be on its way to memory, and the end of reset turns
     * receiving on. So the MAC stays in reset; the next PHY start ends it. */
    field(r, WIFI_RST, MAC_RST, MAC_RST);
    if (r->powered && !cut(r))
        phy_stop(&m->phy);
    r->powered = r->listening = false;
    r->lent = NULL;
}

/* ---- The manager's calls ------------------------------------------------------------ */

static bool on(const s3_radio_t *r)
{
    return r->lent && r->listening && !cut(r);
}

static int failed(s3_radio_t *r, s3_radio_error_t error)
{
    if (error)
        r->facts.error = error;
    off(r);
    return -1;
}

static int begin(s3_radio_t *r, void *memory, size_t size)
{
    r->facts = (s3_radio_facts_t){0};
    if (!memory || size < sizeof(s3_radio_memory_t) || (uintptr_t)memory & 15)
        return failed(r, S3_RADIO_BAD_MEMORY);
    /* From the PLL the APB clock is 80 MHz, which the PHY needs. */
    r->mhz = s3_clock_mhz(rd(r, SYSCLK), rd(r, CPU_PERIOD));
    if (r->mhz < 80)
        return failed(r, S3_RADIO_BAD_CLOCK);
    r->lent = memory;
    memset(r->lent, 0, offsetof(s3_radio_memory_t, buffers));
    r->powered = r->listening = r->refused = false;
    s3_fiber_start(&r->lent->fiber, r->lent->buffers, S3_RADIO_STACK, calibrate, r);
    return 0;
}

static void count(s3_radio_t *r)
{
    const phy_t *phy = &r->lent->phy;
    r->facts.restarts = (uint8_t)phy->restarts;
    r->facts.pll_retries = (uint16_t)phy->pll_retries;
    r->facts.hop_repeats = (uint16_t)phy->hop_repeats;
}

static int start(void *context, void *memory, size_t size)
{
    s3_radio_t *r = context;
    if (on(r))
        return 1;
    if (!r->lent && begin(r, memory, size) < 0)
        return -1;
    s3_fiber_t *f = &r->lent->fiber;
    r->turn = cycles(r);
    r->polled = 0;
    s3_fiber_state_t state = s3_fiber_step(f, mac_milliseconds(r));
    r->facts.slices++;
    longest(&r->facts.longest, r, r->turn);
    if (state == S3_FIBER_BROKEN)
        return failed(r, S3_RADIO_STACK_LOST);
    if (state != S3_FIBER_DONE)
        return 0;
    r->facts.phy = (uint8_t)f->result;
    r->facts.peak = (uint16_t)s3_fiber_peak(f);
    count(r);
    if (r->refused)
        return failed(r, S3_RADIO_NOT_QUIET);
    if (f->result != PHY_OK && f->result != PHY_UNMEASURED)
        return failed(r, S3_RADIO_PHY);
    bool up = listen(r);
    count(r); /* It has tuned once more. */
    if (!up)
        return failed(r, S3_RADIO_OK);
    return r->refused ? failed(r, S3_RADIO_NOT_QUIET) : 1;
}

static void stop(void *context)
{
    s3_radio_t *r = context;
    if (r->lent && !r->listening) {
        /* In the middle of a start. Its next step ends the fiber. */
        s3_fiber_cancel(&r->lent->fiber);
        s3_fiber_step(&r->lent->fiber, mac_milliseconds(r));
    }
    off(r);
}

static unsigned poll(void *context, unsigned budget)
{
    s3_radio_t *r = context;
    if (!on(r))
        return 0;
#if S3_WIFI_TX
    return wifi_tx_poll(&r->lent->tx, budget);
#else
    return wifi_mac_poll(&r->lent->mac, budget);
#endif
}

#if S3_WIFI_TX
bool s3_radio_turn(s3_radio_t *r)
{
    if (!r->lent || !r->listening)
        return true;
    s3_radio_memory_t *m = r->lent;
    if (cut(r) || m->tx.broken)
        return false;
    uint32_t now = mac_milliseconds(r);
    if (!m->tx.flying &&
        now - r->warmed >= (m->phy.tsens_raw ? S3_RADIO_WARM : S3_RADIO_WARM_AGAIN)) {
        r->warmed = now;
        phy_temperature(&m->phy);
        /* Refused before at another temperature, and nothing answers. */
        if (!m->path.released && !m->tx.responding)
            release(r);
        if (cut(r))
            return false;
    }
    if (now - r->warmed >= 2 * S3_RADIO_WARM)
        m->phy.tsens_raw = 0;
#if WIFI_TX_PRODUCT
    static const wifi_tx_run_t RUN = {WIFI_TX_PER_RUN, WIFI_TX_PER_SECOND, WIFI_TX_RUN_MS};
    if (!r->port.guarded || !r->port.guarded(r->port.context)) {
        wifi_tx_disarm(&m->tx);
        return true;
    }
    if (m->tx.armed && now - m->tx.opened < S3_RADIO_RENEW)
        return true;
    /* Without a vouched power the open run ends by itself. */
    int power = m->tx.config.power(r, m->mac.channel, m->tx.config.basic);
    if (power == WIFI_TX_NO_POWER || power > m->tx.config.power_cap)
        return true;
    if (!wifi_tx_renew(&m->tx)) {
        wifi_tx_disarm(&m->tx);
        wifi_tx_arm(&m->tx, &RUN);
    }
    r->facts.runs++;
#endif
    return true; /* what broke just now is told on the next turn */
}
#endif

static bool ready(void *context)
{
#if S3_WIFI_TX
    /* The manager does not poll while this is false, so move on here. */
    s3_radio_t *r = context;
    if (!on(r))
        return false;
    wifi_tx_poll(&r->lent->tx, 0);
    return r->lent->tx.used < TX_SLOTS;
#else
    return on(context);
#endif
}

static bool send(void *context, const uint8_t *frame, unsigned size, bool encrypt)
{
    s3_radio_t *r = context;
    return on(r) && r->lent->inner.send(r->lent->inner.context, frame, size, encrypt);
}

static void set_channel(void *context, unsigned channel)
{
    s3_radio_t *r = context;
    if (on(r))
        r->lent->inner.set_channel(r->lent->inner.context, channel);
}

static void set_filter(void *context, const uint8_t mac[6], const uint8_t *bssid)
{
    s3_radio_t *r = context;
    if (on(r))
        r->lent->inner.set_filter(r->lent->inner.context, mac, bssid);
}

void s3_radio_init(s3_radio_t *r, const s3_radio_port_t *port, s3_wifi_radio_t *radio)
{
    *r = (s3_radio_t){.port = *port};
    *radio = (s3_wifi_radio_t){
        .driver = {.context = r, .send = send, .set_channel = set_channel,
                   .set_filter = set_filter, .install_key = NULL,
                   .milliseconds = mac_milliseconds, .random = mac_random},
        .memory = sizeof(s3_radio_memory_t),
        .start = start, .stop = stop, .poll = poll, .ready = ready,
    };
    memcpy(radio->mac, port->mac, 6);
}

const wifi_mac_stats_t *s3_radio_stats(const s3_radio_t *r)
{
    return on(r) ? &r->lent->mac.stats : NULL;
}
