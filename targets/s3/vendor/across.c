#include "across.h"
#include "kernel.h"
#include "port_s3.h"

#ifndef REG                         /* the tests have their own */
#define REG(address) (*(volatile uint32_t *)(address))
#define BARRIER() __asm__ volatile ("memw; isync" ::: "memory")
#endif
#define CALL VP_STILL                   /* the register that interrupts CPU1 */
#define MODEM_RESET 0x60026018u        /* SYSCON_WIFI_RST_EN */
#define POWER 0x6000883cu               /* SENS_SAR_POWER_XPD_SAR */
#define GATES 0x60008904u               /* SENS_SAR_PERI_CLK_GATE_CONF */
#define APB_CLOCKS 0x600c0018u          /* SYSTEM_PERIP_CLK_EN0 */
#define APB_RESETS 0x600c0020u

enum { NOBODY, CPU0, CPU1 };
enum { TURN = 14400000 };               /* cycles of CPU0: 60 ms at 240 MHz */

static struct {
    uint32_t asked;             /* odd: CPU1 is to stand still. Another number each time */
    uint32_t stands;            /* the number that CPU1 has answered */
    uint32_t holds, since;      /* CPU0's */
    bool runs;
    uint32_t bus;               /* who has it */
    uint32_t again;             /* CPU0's takes inside the first */
    uint32_t depth, from;       /* CPU1's likewise, and when it got it */
    uint32_t radio;
    uint32_t late;              /* the turn of the radio that CPU0 no longer waits for */
    uint8_t converters;
} x;

vx_facts_t vx_facts;

/* Inlined even for size: CPU1 calls nothing while it stands still. */
#define INLINE static inline __attribute__((always_inline))
INLINE uint32_t get(const uint32_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
INLINE void put(uint32_t *p, uint32_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

static inline bool take(uint32_t who)
{
    uint32_t nobody = NOBODY;
    return __atomic_compare_exchange_n(&x.bus, &nobody, who, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

static inline void most(uint32_t *longest, uint32_t since)
{
    uint32_t cycles = vk_port_cycles() - since;
    if (cycles > *longest)
        *longest = cycles;
}

/* ---- The flash */

/* CPU1 is masked, or hangs, for far longer than any driver may. Nothing of it
 * can be trusted, so the modem goes too: its MAC answers frames by itself. */
static void give_up(void)
{
    vp_stop();
    REG(MODEM_RESET) |= 0x2a1f;
    vp_fault.kind = VP_DEAF;
    ++vx_facts.lost;
}

/* The PHY calibrates as its radio turns on, with test tones. If CPU1 stood in
 * the middle of one, it could go on for as long as the flash takes. So the
 * flash waits, about 35 ms. A calibration that hangs costs TURN once and not at
 * every hold. To end it is up to whoever started the driver.
 *
 * A turn that begins right after this look does no harm: the request comes
 * within a microsecond, and CPU1 stands before its first tone. */
INLINE void let_it_turn(void)
{
    uint32_t turn = get(&x.radio), from = vk_port_cycles();
    if ((turn & VX_RADIO) != VX_RADIO_TURNS || turn == x.late)
        return;
    while (get(&x.radio) == turn && !vp_fault.kind)
        if (vk_port_cycles() - from > TURN) {
            x.late = turn;
            return;
        }
}

void vx_hold(void)
{
    if (x.holds++ || !x.runs)
        return;
    let_it_turn();
    uint32_t n = x.asked + 1, from = vk_port_cycles();
    put(&x.asked, n);
    REG(CALL) = 1;
    while (get(&x.stands) != n) {
        if (vp_fault.kind)              /* It halts in RAM, for good. */
            break;
        if (vk_port_cycles() - from > VX_PATIENCE) {
            give_up();
            break;
        }
    }
    ++vx_facts.holds;
    most(&vx_facts.answer, from);
    x.since = vk_port_cycles();
}

void vx_release(void)
{
    if (--x.holds || !(x.asked & 1))
        return;
    most(&vx_facts.still, x.since);
    REG(CALL) = 0;                      /* before CPU1 could take it again */
    put(&x.asked, x.asked + 1);
}

/* CPU0 may ask anew before this has seen that it was let go. */
void vx_stand(void)
{
    uint32_t n;
    while ((n = get(&x.asked)) & 1)
        put(&x.stands, n);
    BARRIER();                          /* what was fetched before is old */
}

/* ---- The analog bus */

bool vx_bus_try(uint32_t cycles)
{
    if (get(&x.bus) == CPU0) {
        ++x.again;
        return true;
    }
    for (uint32_t from = vk_port_cycles(); !take(CPU0);)
        if (vk_port_cycles() - from > cycles) {
            ++vx_facts.missed;
            return false;
        }
    return true;
}

void vx_bus_give(void)
{
    if (x.again)
        --x.again;
    else
        put(&x.bus, NOBODY);
}

void vx_bus_enter(void)
{
    vk_enter();
    if (x.depth++)
        return;
    uint32_t from = vk_port_cycles();
    /* CPU0 changes no flash while it has the bus. If it ever did, each would
     * wait for the other, so CPU1 answers here too. */
    while (!take(CPU1))
        if (get(&x.asked) & 1)
            vx_stand();
    most(&vx_facts.bus, from);
    x.from = vk_port_cycles();
}

void vx_bus_leave(void)
{
    if (!--x.depth) {
        most(&vx_facts.held, x.from);
        put(&x.bus, NOBODY);
    }
    vk_leave();
}

void vx_converters(unsigned who, bool on)
{
    x.converters = (uint8_t)(on ? x.converters | who : x.converters & ~who);
    if (x.converters)
        REG(POWER) |= 3u << 29;
    else
        REG(POWER) &= ~(3u << 29);
}

void vx_radio(unsigned state)
{
    vx_bus_enter();
    put(&x.radio, (x.radio | VX_RADIO) + 1 + state);
    vx_bus_leave();
}

uint32_t vx_radio_state(void) { return get(&x.radio); }

void vx_cpu1(bool runs)
{
    x.runs = runs;
    if (runs) {
        /* The PHY needs the converters' clocks. CPU0 changes other bits of
         * these words at any time, so CPU1 never writes them. */
        REG(APB_CLOCKS) |= 1u << 28;
        REG(APB_RESETS) &= ~(1u << 28);
        REG(GATES) |= 7u << 29;
        return;
    }
    if (get(&x.bus) == CPU1)
        put(&x.bus, NOBODY);
    x.depth = 0;
    put(&x.radio, (x.radio | VX_RADIO) + 1 + VX_RADIO_OFF);
    if (x.converters & VX_PHY)
        vx_converters(VX_PHY, false);
}
