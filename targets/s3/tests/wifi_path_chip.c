/* See wifi_path.h. The MAC is the model of wifi_tx_model.h, which checks the
 * order and the content of every write that sends. The PHY is that of
 * test_phy.c. This file joins them and adds what only both together show:
 * - a frame or an acknowledgement leaves only with the baseband on, the PHY
 *   released, evidence for the channel and the watchdog running;
 * - nothing touches the PHY or the MAC after their power was cut;
 * - attempts and time on the air in any second stay under the limits. */
#include "wifi_path.h"
#define WIFI_MODEL_MEMORY s3_wifi_model_memory
#include "wifi_tx_model.h"
#include "../guard.h"
#include "../vault.h"

enum {
    MHZ = 80, ACCESS = 20,     /* cycles */
    BB = 0x6002600Cu, RST = 0x60026018u, POWER = 0x60008090u, FORCE = 0x60006110u, MODE = 0x6000610Cu,
    MAC_LOW = 0x60007044, MAC_HIGH = 0x60007048,
    COVERED = 11,              /* channels 1 to 11 have evidence */
};

_Alignas(16) uint8_t s3_wifi_model_memory[65536];
s3_kept_t s3_kept;
static struct {
    uint64_t cycles;
    uint32_t low, high;
    bool guard, in_reset, shipped, deaf, keeps;
    unsigned loss;
    path_counts_t counts;
    struct { uint64_t at; unsigned air; } last[512];
    unsigned at;
} chip;

/* Made up: no board was measured. 6 dBm at the usual temperature. */
#define SET(block, reg, value) ((block) << 20 | (reg) << 18 | (uint32_t)(value) << 9 | 0x1ffu)
#define LOAD(what) (0xF00000u | (what) << 16)
static phy_tx_data_t made_up = {
    .cal = {
        .on = {SET(0, 1, 2), SET(1, 1, 0x33), LOAD(0), LOAD(1)}, .on_count = 4,
        .off = {SET(0, 1, 0), SET(1, 1, 0)}, .off_count = 2,
        .pa_on = {SET(4, 1, 0x15), LOAD(3)}, .pa_on_count = 2,
        .pa_off = {SET(5, 1, 0), SET(4, 1, 0)}, .pa_off_count = 2,
        .cap = {0x2a, 0x35},
    },
    .gain = {.pa = PHY_TX_PA, .digital = -6},
    .evidence = {
        .basis = PHY_TX_BY_RECEIVER, .gain = {.pa = PHY_TX_PA, .digital = -6},
        .channels = (1u << (COVERED + 1)) - 2, .measured = -60, .margin = 60, .tsens_raw = 0x57,
    },
};

static uint32_t peek(uint32_t a)
{
    return *phy_model_slot(a);
}

static bool baseband(void)
{
    return peek(BB) & 2 && !chip.in_reset && !(peek(POWER) >> 17 & 1);
}

/* The PHY lets a frame out. */
static bool released(void)
{
    return baseband() && !(peek(FORCE) >> 10 & 3) && (peek(MODE) & 0x14) == 0x14;
}

unsigned path_channel(void)
{
    unsigned mhz = 2400 + (peek(0x6000E170u) >> 17 & 0x7f);
    return mhz >= 2412 && mhz <= 2472 && (mhz - 2407) % 5 == 0 ? (mhz - 2407) / 5 : 0;
}

bool path_on(void)
{
    return baseband() && REG(0x084) >> 31;
}

static void look(void)
{
    hw.us = chip.cycles / MHZ;
    hw.channel = path_channel();
    /* wifi_tx_model.h asks for the next outcome as a frame is handed over. */
    hw.script_size = 1;
    hw.script_at = 0;
    unsigned next = chip.counts.attempts + 1;
    hw.script[0] = chip.keeps ? AIR_STUCK : chip.deaf || (chip.loss && next % chip.loss == 0) ? AIR_LOST : AIR_ACK;
}

/* An attempt is on the air. */
static void left(void)
{
    const on_air_t *a = &hw.air[(hw.sent - 1) % 64];
    RULE(released(), "a frame with the transmitter held off");
    RULE(chip.guard, "a frame without the watchdog");
    RULE(a->channel >= 1 && a->channel <= COVERED, "a frame on a channel without evidence");
    unsigned size = sizeof chip.last / sizeof *chip.last, i = chip.at++ % size;
    chip.last[i].at = hw.us;
    chip.last[i].air = wifi_tx_airtime(a->rate, a->size + 4);
    chip.counts.attempts++;
    chip.counts.lost += !a->arrived;
    unsigned n = 0, air = 0;
    for (unsigned k = 0; k < size && k < chip.at; k++)
        if (hw.us - chip.last[k].at < 990000) {
            n++;
            air += chip.last[k].air;
        }
    chip.counts.most = n > chip.counts.most ? n : chip.counts.most;
    chip.counts.most_air = air > chip.counts.most_air ? air : chip.counts.most_air;
    RULE(n <= WIFI_TX_PER_SECOND && air <= WIFI_TX_AIR_US, "more than a second may hold");
    chip.keeps = false;
    if (a->arrived)
        path_sent(a->bytes, a->size);
}

static void go_on(void)
{
    unsigned before = hw.sent;
    look();
    progress();
    if (hw.sent != before)
        left();
}

/* After a cut only phy_start may come back to these, power first. */
static bool dead(uint32_t a)
{
    bool cut = peek(POWER) >> 17 & 1;
    return cut && (a >> 12 == 0x60006 || a - WIFI_MAC_BASE < sizeof hw.regs);
}

static uint32_t chip_read(void *context, uint32_t a)
{
    (void)context;
    chip.cycles += ACCESS;
    RULE(!dead(a), "read without power");
    if (a == MAC_LOW)
        return chip.low;
    if (a == MAC_HIGH)
        return chip.high;
    if (a - WIFI_MAC_BASE < sizeof hw.regs) {
        go_on();
        return chip.in_reset ? 0 : reg_read(NULL, a - WIFI_MAC_BASE);
    }
    return phy_model_read(a);
}

static void reset_mac(void)
{
    memset(hw.regs, 0, sizeof hw.regs);
    REG(0x084) = 1u << 31;                 /* receiving on, to a stale place, */
    REG(0x064) = REG(0x024) = 0x1ffff;     /* and the filters open */
    REG(0x1314) = 0x004002c0;
    REG(0x12fc) = 0x11111111;
    hw.cur = hw.last = 0;
    hw.state = IDLE;
    hw.held = 0;
    hw.steps = 0;
}

static void chip_write(void *context, uint32_t a, uint32_t v)
{
    (void)context;
    chip.cycles += ACCESS;
    RULE(!dead(a), "written without power");
    uint32_t o = a - WIFI_MAC_BASE;
    if (o < sizeof hw.regs) {
        if (chip.in_reset)
            return;
        go_on();
        if (o == 0xd08 && v >> 30 == 3)
            RULE(released() && chip.guard, "a frame handed over that must not leave");
        if (o == 0x064 && v & 1u << 16)
            RULE(released() && chip.guard && hw.channel <= COVERED, "acknowledging without a vouched power");
        reg_write(NULL, o, v);
        if ((o >= 0x064 && o < 0x084) || (o >= 0x024 && o < 0x044))
            *phy_model_slot(a) = v;        /* the PHY's model looks as well */
        go_on();
        return;
    }
    if (a == 0x60008850u && v & ~peek(a) & 1u << 24) {
        chip.counts.warmed++;
        RULE(hw.state == IDLE || hw.state == TAKEN || !baseband(), "a temperature read under a frame");
    }
    bool was = peek(RST) & 4;
    if ((a == FORCE || a == MODE) && released())
        RULE(hw.outcome == AIR_STUCK || (hw.state != ON_AIR && hw.state != WAITING), "the path held off under a frame");
    phy_model_write(a, v);
    chip.in_reset = peek(RST) & 4;
    if (was && !chip.in_reset)
        reset_mac();
    chip.counts.writes++;
}

static uint32_t chip_cycles(void *context)
{
    (void)context;
    chip.cycles += 10;
    go_on();
    return (uint32_t)chip.cycles;
}

static uint32_t chip_address(void *context, const void *p)
{
    return to_device(context, p);
}

static bool chip_guarded(void *context)
{
    (void)context;
    return chip.guard;
}

bool s3_guard_on(void)
{
    return chip.guard;
}

void path_reset(void)
{
    unsigned broken = hw.broken;
    uint64_t cycles = chip.cycles;
    phy_model_reset();
    memset(&hw, 0, sizeof hw);
    memset(&chip, 0, sizeof chip);
    hw.broken = broken;
    hw.may_send = true;                    /* the rules above say when */
    chip.cycles = cycles;
    chip.guard = true;
    *phy_model_slot(0x600C0060u) = 1u << 10; /* from the PLL, 80 MHz */
    reset_mac();
    made_up.evidence.setting = phy_tx_setting(&made_up.cal);
}

s3_radio_port_t path_port(const uint8_t own[6])
{
    chip.high = (uint32_t)own[0] << 8 | own[1];
    chip.low = (uint32_t)own[2] << 24 | (uint32_t)own[3] << 16 | (uint32_t)own[4] << 8 | own[5];
    return (s3_radio_port_t){
        .read = chip_read, .write = chip_write, .cycles = chip_cycles, .address = chip_address,
        .guarded = chip_guarded, .data = chip.shipped ? NULL : &made_up,
    };
}

void path_step(uint32_t ms)
{
    static uint32_t last;
    static bool begun;
    if (!begun)
        last = ms;
    begun = true;
    static uint64_t time;
    time += (uint32_t)(ms - last) * (uint64_t)MHZ * 1000;
    last = ms;
    /* Frames may leave and be reported between two turns. */
    while (chip.cycles < time) {
        uint64_t next = chip.cycles + 100 * MHZ;
        if (time - chip.cycles > 100ull * 1000 * MHZ) /* a long pause */
            next = time - 50ull * 1000 * MHZ;
        chip.cycles = next < time ? next : time;
        go_on();
    }
}

void path_arrives(const uint8_t *frame, unsigned size, int rssi, unsigned channel)
{
    go_on();
    if (!path_on() || channel != path_channel() || size + 52 > RX_SIZE)
        return;
    bool ours = !memcmp(frame + 4, (const uint8_t[]){chip.high >> 8, chip.high, chip.low >> 24,
                                                     chip.low >> 16, chip.low >> 8, chip.low}, 6);
    bool ack = arrive(frame, size, rssi);
    RULE(!ack || (released() && chip.guard), "an acknowledgement that must not leave");
    chip.counts.acked += ack;
    chip.counts.missed += ours && !ack;
    chip.counts.dropped = hw.dropped;
}

void path_turn(unsigned knob, unsigned value)
{
    switch (knob) {
    case PATH_LOSS: chip.loss = value; break;
    case PATH_DEAF: chip.deaf = value; break;
    case PATH_KEEPS: chip.keeps = value; break;
    case PATH_GUARD: chip.guard = value; break;
    case PATH_DATA: chip.shipped = !value; break;
    default: phy_model_turn(knob, value);
    }
}

path_counts_t path_counts(void)
{
    path_counts_t c = chip.counts;
    chip.counts.attempts = chip.counts.lost = chip.counts.acked = chip.counts.missed = 0;
    chip.counts.warmed = 0;
    return c;
}

unsigned path_broken(void)
{
    return hw.broken + phy_model_loud();
}
