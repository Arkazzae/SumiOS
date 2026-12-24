/* See system.h. */
#include "system.h"
#include "station.h"
#include "../fiber.h"
#if S3_WIFI_TX
#include "../guard.h"
#endif
#include "../radio/owner.h"
#include "../vault.h"
#if S3_VENDOR_ON
#include "../vendor/air.h"
#include "../vendor/log.h"
#endif
#include <stdio.h>
#include <string.h>
#ifdef __XTENSA__
#include "ram_plan.h"
#endif

enum {
    /* The factory's address, in the read-only copy the chip makes of eFuse
     * block 1 at reset. No eFuse command is involved. */
    EFUSE_MAC_LOW = 0x60007044,  /* the last four octets */
    EFUSE_MAC_HIGH = 0x60007048, /* 15:0 the first two */
    /* The driver with 16 receive buffers, or 13 and what sending needs, and the manager with a table of
     * four access points for one network. */
#if S3_VENDOR_ON
    /* The closed driver: 78 KB of heap and 10 KB of slots and rings, behind the manager's own part. */
    MANAGER = 2048,
    MEMORY = 90112,
#elif defined __XTENSA__
    MEMORY = 31792,
#else
    MEMORY = 65536,
#endif
#if S3_VENDOR_ON
    LENT = MANAGER,              /* to the manager. The driver has the rest from va_init(). */
#else
    LENT = MEMORY,
#endif
#if S3_VENDOR_ON
    LINE_MS = 50,                /* between two lines of the log */
    LOOK_MS = 2000,              /* between two looks whether somebody reads them */
#endif
    /* Where the DMA has been seen to work. The last 32 KB are the data cache
     * unless that has 32 KB, as in the product (ram_start.c). */
    DMA_FROM = 0x3FC88000, DMA_END = 0x3FCF8000,
};

#ifdef __XTENSA__
static uint8_t buffer[MEMORY] __attribute__((aligned(16)));
#if !S3_VENDOR_ON
_Static_assert(WIFI_SCAN_MAX == 4 && S3_WIFI_BUFFERS == (S3_WIFI_TX ? 13 : 16), "build every Wi-Fi file for this memory");
#endif
#ifdef RAM_WIFI_SIZE
_Static_assert(RAM_WIFI_SIZE == MEMORY, "tools/ram/buffers.json");
#endif
#else
extern uint8_t s3_wifi_model_memory[MEMORY]; /* where a test's DMA can write */
#define buffer s3_wifi_model_memory
#endif

/* The driver only listens, so a connection never succeeds, and the rows that
 * would switch Wi-Fi off are hidden. Until both change the radio stays off,
 * and what the release stored is not touched. */
#ifdef S3_WIFI_SHOWN
static const bool shown = true;
#else
static const bool shown = false;
#endif

static struct {
#if !S3_VENDOR_ON
    s3_radio_t radio;
#endif
    s3_wifi_radio_t inner, outer; /* the driver's calls, and with the owner around them */
    uint32_t now;
#if S3_VENDOR_ON
    uint32_t ran;                 /* the last turn */
    bool read;                    /* and one line of the log went out in it */
#endif
    uint8_t closed;               /* S3_WIFI_FOR_ bits */
    bool lent, dark, poke, tell, failed, busy, address;
} s;

/* ---- What the driver takes from the system -------------------------------- */

static uint32_t milliseconds(void *context)
{
    (void)context;
    return s.now;
}

#if !S3_VENDOR_ON
static bool random_bytes(void *context, uint8_t *out, unsigned size)
{
    (void)context;
    return vault_random(out, size);
}
#endif

#if S3_WIFI_TX
#if WIFI_TX_PRODUCT && !defined S3_GUARD
#error "the product may send only under the watchdog"
#endif
#if S3_WIFI_ON && !WIFI_TX_PRODUCT
#error "S3_WIFI_ON needs WIFI_TX_PRODUCT: only the product opens its own runs"
#endif
/* Acknowledgements leave without the CPU, so a hang must end in a reset. */
static bool guarded(void *context)
{
    (void)context;
#ifdef S3_GUARD
    return s3_guard_on();
#else
    return false;
#endif
}
#endif

static uint32_t word(const s3_radio_port_t *port, uint32_t address)
{
    return port->read ? port->read(port->context, address)
                      : *(volatile uint32_t *)(uintptr_t)address;
}

static bool own_address(const s3_radio_port_t *port, uint8_t mac[6])
{
    uint32_t low = word(port, EFUSE_MAC_LOW), high = word(port, EFUSE_MAC_HIGH);
    mac[0] = (uint8_t)(high >> 8);
    mac[1] = (uint8_t)high;
    for (unsigned i = 0; i < 4; ++i)
        mac[2 + i] = (uint8_t)(low >> (24 - 8 * i));
    /* Empty fuses, or a group address, cannot be a station. */
    return (low || (uint16_t)high) && !(mac[0] & 1);
}

/* ---- The radio with one owner --------------------------------------------- */

static int start(void *context, void *memory, size_t size)
{
    s.busy = !s3_phy_take(S3_PHY_WIFI);
    if (s.busy || !s.address) {
        s3_phy_give(S3_PHY_WIFI);
#if !S3_VENDOR_ON
        s.radio.facts = (s3_radio_facts_t){0}; /* of an earlier start */
#endif
        s.tell = s.failed = true;
        return -1;
    }
    int up = s.inner.start(context, memory, size);
    if (up < 0)
        s3_phy_give(S3_PHY_WIFI);
    s.failed = up < 0;
#if !S3_VENDOR_ON
    if (up)
        s.tell |= up < 0 || s.radio.facts.restarts || s.radio.facts.pll_retries || s.radio.facts.hop_repeats;
#endif
    return up;
}

static void stop(void *context)
{
    /* Before the first turn of a start the PHY may be somebody else's. Then
     * both do nothing. */
    s.inner.stop(context);
#if !S3_VENDOR_ON /* That one takes a while, see turn(). */
    s3_phy_give(S3_PHY_WIFI);
#endif
}

static uint8_t why(void *context)
{
    (void)context;
    if (s.busy)
        return LINK_RADIO_BUSY;
    if (!s.address)
        return LINK_NOT_STARTED;
#if S3_VENDOR_ON
    return LINK_NOT_STARTED;
#else
    switch (s.radio.facts.error) {
    case S3_RADIO_BAD_MEMORY: return LINK_NO_MEMORY;
    case S3_RADIO_BAD_CLOCK: return LINK_SLOW_CLOCK;
    default: return LINK_NOT_STARTED;
    }
#endif
}

/* ---- Memory ---------------------------------------------------------------- */

/* Whether the driver has let go of its part. */
static bool off(void)
{
#if S3_VENDOR_ON
    return va_facts.state == VA_OFF;
#else
    return true;
#endif
}

static bool usable(void)
{
#ifdef __XTENSA__
    uintptr_t from = (uintptr_t)buffer;
    if (from < DMA_FROM || from + MEMORY > DMA_END)
        return false;
#endif
    return s3_wifi_need() <= LENT;
}

#if S3_VENDOR_BLE
uint8_t *s3_wifi_driver_memory(size_t *size)
{
    *size = MEMORY - MANAGER;
    return s3_phy_owner() == S3_PHY_BLUETOOTH ? buffer + MANAGER : NULL;
}
#endif

#if S3_VENDOR_ON
/* Of the whole buffer what nobody uses once the manager's part is back. */
static size_t left(void)
{
    /* The closed driver still says goodbye, on the other CPU, and clears its
     * part at its end. So does Bluetooth's controller, which may run in it. */
    return off() && s3_phy_owner() != S3_PHY_BLUETOOTH ? MEMORY : LENT;
}
#else
static size_t left(void) { return MEMORY; }
#endif

/* Bring the memory to where the switch and the closers want it. */
static void settle(void)
{
    bool want = !s.closed && s3_wifi_allowed() && usable();
    if (want == s.lent)
        return;
    s.lent = want;
    if (want) {
        /* What was in it is somebody else's. */
        s3_wifi_lend(buffer, LENT);
        return;
    }
    s3_wifi_recall();
    memset(buffer, 0, left());
}

/* ---- The system's side ------------------------------------------------------ */

void s3_wifi_system_start(const s3_radio_port_t *port, link_t *links, uint32_t now)
{
    s3_radio_port_t p = port ? *port : (s3_radio_port_t){0};
    memset(&s, 0, sizeof s);
    s.now = now;
    s.address = own_address(&p, p.mac);
#if S3_VENDOR_ON
    va_init(&s.inner, p.mac, milliseconds, buffer + MANAGER, MEMORY - MANAGER);
#else
    p.milliseconds = milliseconds;
    p.random = random_bytes;
#if S3_WIFI_TX
    if (!p.data)
        p.data = &phy_tx_data;
    if (!p.guarded)
        p.guarded = guarded;
#endif
    s3_radio_init(&s.radio, &p, &s.inner);
#endif
    s.outer = s.inner;
    s.outer.start = start;
    s.outer.stop = stop;
    s.outer.why = why;
    s3_wifi_start(&s.outer, links, now);
    if (!shown)
        s3_wifi_keep_off();
    settle();
}

void s3_wifi_system_run(void *context, uint32_t now)
{
    (void)context;
    s.now = now;
    s.poke = false;
#if S3_VENDOR_ON
    s.ran = now;
    s.read = false;
    if (!va_turn(now))
        s3_wifi_broken();
    if (off())
        s3_phy_give(S3_PHY_WIFI);
#endif
    settle();
#if S3_WIFI_TX
    if (!s3_radio_turn(&s.radio)) {
        s.tell = s.failed = true;
        s3_wifi_broken();
    }
#endif
    s3_wifi_run(now);
    if (s.dark && s.lent && !s3_wifi_holds() && s3_wifi_state() != LINK_CONNECTING &&
        s3_phy_owner() == S3_PHY_WIFI) {
        /* Nobody watches and nobody waits: do not linger. */
        s3_wifi_recall();
        s3_wifi_lend(buffer, LENT);
    }
}

void s3_wifi_system_arm(s3_task_t *task, uint32_t now)
{
    s.now = now;
    s3_wifi_arm(task, now);
    if (s.poke)
        s3_arm(task, now, 0, 0);
#if S3_VENDOR_ON
    uint32_t wait = 0;
    if (va_facts.state == VA_STARTING || va_facts.state == VA_STOPPING)
        wait = VA_LOOK_MS;
    else if (vl_waits() && (s.read || !s.dark))
        wait = s.read ? LINE_MS : LOOK_MS;
    if (wait && !s.poke) {
        /* Since the last turn, not from now on: every pass of the loop is here. */
        uint32_t passed = now - s.ran, due = passed < wait ? wait - passed : 0;
        if (!task->armed || (int32_t)(task->due - (now + due)) > 0)
            s3_arm(task, now, due, 0);
    }
#endif
}

bool s3_wifi_system_ask(link_request_t *request)
{
    if (!shown || s3_fiber_self()) {
        vault_wipe(request->password, sizeof request->password);
        return false;
    }
    bool ours = s3_wifi_ask(request);
    settle();
    return ours;
}

void s3_wifi_system_clock(bool automatic)
{
    if (shown)
        s3_wifi_clock(automatic);
}

void s3_wifi_dark(bool dark)
{
    s.poke |= dark && !s.dark;
    s.dark = dark;
    s3_wifi_awake(!dark);
}

bool s3_wifi_close(unsigned who)
{
    s.closed |= (uint8_t)who;
    if (s3_fiber_self()) {
        s.poke |= s.lent;
        return !s.lent;
    }
    settle();
    return off();
}

void s3_wifi_open(unsigned who)
{
    s.closed &= (uint8_t)~who;
    s.poke = true;
}

const uint8_t *s3_wifi_address(void)
{
    return s.outer.mac;
}

#if !S3_VENDOR_ON
const s3_radio_facts_t *s3_wifi_radio_facts(void)
{
    return &s.radio.facts;
}
#endif

bool s3_wifi_line(char line[S3_WIFI_LINE])
{
#if S3_VENDOR_ON
    bool more = vl_next(line);
    s.read |= more;
    return more;
#else
    if (!s.tell)
        return false;
    s.tell = false;
    const s3_radio_facts_t *f = &s.radio.facts;
    snprintf(line, S3_WIFI_LINE, "@wifi why %u error %u phy %u mac %d restarts %u searches %u hops %u\n",
             s.failed ? why(NULL) + 1u : 0, f->error, f->phy, f->mac, f->restarts, f->pll_retries, f->hop_repeats);
    return true;
#endif
}
