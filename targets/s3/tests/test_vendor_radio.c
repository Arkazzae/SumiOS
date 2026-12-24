/* The modem's supply and clocks around the closed PHY library (vendor/radio.c),
 * with registers that keep what is written. The library's functions are here
 * and look at the clocks they are called with. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "vendor_host.h"
#include "../../../tests/test.h"

static volatile uint32_t *cell(uint32_t at);
#define REG(address) (*cell(address))
#define BARRIER() ((void)0)
#include "../vendor/across.c"
#include "../vendor/radio.c"

enum {
    AFTER_RESET = 0xfffce030,   /* syscon_reg.h: the clocks after a reset of the chip */
    ESP_IDF = 0xfb9fcf,         /* clk.c: what ESP-IDF adds as it starts */
    FOR_THE_PHY = 0x788f8f,     /* phy_init_deps.h: its PHY start insists on them */
    COMMON = 0x78078f,
    /* bt.c starts the controller before the PHY, and without a word about
     * these: Bluetooth's baseband and link controller, and what they share. */
    FOR_BLUETOOTH = 1 << 11 | 1 << 16 | 1 << 17,
};

static struct {
    uint32_t at, value;
} cells[64];

static volatile uint32_t *cell(uint32_t at)
{
    for (unsigned i = 0; i < 64; ++i) {
        if (!cells[i].at)
            cells[i].at = at;
        if (cells[i].at == at)
            return &cells[i].value;
    }
    abort();
}

vp_fault_t vp_fault;
void vp_stop(void) { abort(); }

/* The words that CPU0 changes at any time, without a lock. */
static bool touched(uint32_t at)
{
    for (unsigned i = 0; i < 64; ++i)
        if (cells[i].at == at)
            return true;
    return false;
}

const uint8_t phy_init_data[128];
static unsigned calibrated_with_all, enabled_with_all, waked_with_all, closed, wifi_calls;
static unsigned tracked[2];

static bool hangs;

static bool all_open(uint32_t bits) { return (*cell(CLOCKS) & bits) == bits; }

/* The library takes the lock for each command on the analog bus, and nests
 * it. Its converters share their power with the battery's on CPU0. */
static void sensors(void)
{
    CHECK_EQ(x.bus, NOBODY);
    phy_i2c_enter_critical();
    CHECK(x.bus == CPU1 && vendor_host_masked());
    phy_i2c_enter_critical();
    phy_i2c_exit_critical();
    CHECK(x.bus == CPU1 && vendor_host_masked());
    phy_i2c_exit_critical();
    CHECK(x.bus == NOBODY && !vendor_host_masked());

    const uint32_t power = 3u << 29;
    CHECK_EQ(*cell(POWER) & power, 0);
    CHECK(vx_bus_try(0));               /* CPU0 begins a burst */
    vx_converters(VX_BATTERY, true);
    vx_bus_give();
    set_xpd_sar(true);
    phy_set_pwdet_power(true);
    phy_set_tsens_power(true);
    CHECK_EQ(*cell(POWER) & power, power);
    set_xpd_sar(false);
    phy_set_pwdet_power(false);
    phy_set_tsens_power(false);
    CHECK_EQ(*cell(POWER) & power, power);
    set_xpd_sar(true);
    CHECK(vx_bus_try(0));
    vx_converters(VX_BATTERY, false);
    vx_bus_give();
    CHECK_EQ(*cell(POWER) & power, power);
    set_xpd_sar(false);
    CHECK_EQ(*cell(POWER) & power, 0);
    CHECK_EQ(x.bus, NOBODY);
}

void phy_init_param_set(uint8_t combo) { CHECK_EQ(combo, 1); }
void phy_bbpll_en_usb(bool on) { CHECK(on); }
int register_chipv7_phy(const void *init, void *calibration, int mode)
{
    const uint8_t *mac = calibration;
    CHECK(init == phy_init_data && mode == 2);
    CHECK(!memcmp(mac + 4, "\x02\x11\x22\x33\x44\x55", 6));
    CHECK(!(*cell(DIG_PWC) & 1u << 17) && !(*cell(DIG_ISO) & 1u << 28));
    calibrated_with_all += all_open(FOR_THE_PHY) && all_open(ESP_IDF);
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_TURNS);
    if (hangs) {                /* in the middle, with all that it has switched on */
        set_xpd_sar(true);
        phy_set_pwdet_power(true);
        phy_set_tsens_power(true);
        CHECK_EQ(*cell(0x6000883c) >> 29 & 3, 3);
        CHECK(*cell(0x6000e048) & 1u << 16);
        CHECK(*cell(0x60008850) & 1u << 22);
        vendor_host_end();
    }
    sensors();
    *cell(TX_FORCE) = 0;        /* it leaves the transmitter on automatic */
    *cell(TX_STEPS) = 1u << 2 | 1u << 4;
    return 1;                   /* the data were empty */
}
void phy_wifi_enable_set(uint8_t on)
{
    ++wifi_calls;
    enabled_with_all += on && all_open(ESP_IDF);
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_TURNS);
}
void phy_param_track_tot(bool wifi, bool bluetooth)
{
    CHECK(wifi != bluetooth);
    ++tracked[bluetooth];
}
void phy_wakeup_init(void) { waked_with_all += all_open(ESP_IDF); }
uint8_t phy_dig_reg_backup(bool store, uint32_t *to) { (void)store, (void)to; return 0; }
void phy_close_rf(void)
{
    closed += all_open(COMMON);
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_TURNS);
}
void phy_xpd_tsens(void) {}
void phy_wait_freq_hw_hop_done(void) {}
void esp_rom_delay_us(uint32_t us) { (void)us; }
void __real_force_txrx_off(bool off) { if (!off) *cell(TX_FORCE) = 0; }

static void test(void *unused)
{
    (void)unused;
    *cell(CLOCKS) = AFTER_RESET;
    *cell(DIG_PWC) = *cell(DIG_ISO) = ~0u;
    *cell(0x60007044) = 0x22334455;
    *cell(0x60007048) = 0x0211;
    vr_receive_only = true;

    vr_supply(true);
    CHECK_EQ(*cell(RESETS) & 0x2a1f, 0);
    CHECK_EQ(vr_facts.at, VR_OFF);
    vo_port_phy(true);
    CHECK_EQ(calibrated_with_all, 1);
    CHECK_EQ(enabled_with_all, 1);
    CHECK(all_open(ESP_IDF));           /* and so they stay for the MAC */
    CHECK(vr_facts.held && vr_transmitter_off());
    CHECK_EQ(vr_facts.at, VR_ON);
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_ON);
    CHECK_EQ(vr_facts.result, 1);
    vo_port_phy(true);                  /* twice is once */
    CHECK_EQ(vr_facts.starts, 1);

    *cell(TX_FORCE) = 0;                /* what a reset of the MAC may do */
    vo_port_reset_mac();
    CHECK(vr_transmitter_off());
    CHECK_EQ(*cell(RESETS) & 1u << 2, 0);
    __wrap_force_txrx_off(true);        /* and a change of the channel */
    __wrap_force_txrx_off(false);
    CHECK(vr_transmitter_off());

    vo_port_phy(false);
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_OFF);
    CHECK_EQ(closed, 1);
    CHECK_EQ(*cell(CLOCKS) & COMMON, 0);
    CHECK(all_open(1u << 15));          /* the random numbers' */
    CHECK(!vr_facts.held);
    vo_port_phy(true);
    CHECK_EQ(waked_with_all, 1);
    CHECK_EQ(vr_facts.calibrations, 1);
    CHECK_EQ(enabled_with_all, 2);
    CHECK(vr_facts.held && vr_transmitter_off());
    vo_port_phy(false);
    vr_supply(false);
    CHECK(*cell(DIG_PWC) & 1u << 17 && *cell(DIG_ISO) & 1u << 28);
    CHECK_EQ(*cell(CLOCKS) & 0x31fcf, 0);   /* as after a reset of the chip */
    vr_supply(true);                    /* a new driver calibrates again */
    vo_port_phy(true);
    CHECK_EQ(calibrated_with_all, 2);
    CHECK_EQ(tracked[0] + tracked[1], 0);
    vk_sleep(1001);                     /* once a second it follows the temperature */
    CHECK_EQ(tracked[0], 1);
    vo_port_phy(false);
    vr_supply(false);

    /* The same for Bluetooth, from a chip that has just been reset. */
    CHECK_EQ(wifi_calls, 6);
    *cell(CLOCKS) = AFTER_RESET;
    vr_supply(true);
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_OFF);
    CHECK(all_open(FOR_BLUETOOTH));     /* the controller starts first */
    CHECK_EQ(*cell(CLOCKS) & COMMON, 0);
    vr_bluetooth = true;
    vo_port_phy(true);
    CHECK_EQ(calibrated_with_all, 3);
    CHECK(all_open(ESP_IDF));
    CHECK_EQ(vr_facts.at, VR_ON);
    CHECK(vr_facts.held && vr_transmitter_off());
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_ON);
    vk_sleep(1001);
    CHECK_EQ(tracked[1], 1);
    vo_port_phy(false);
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_OFF);
    vr_supply(false);
    CHECK_EQ(*cell(CLOCKS) & 0x31fcf, 0);
    CHECK_EQ(wifi_calls, 6);            /* Wi-Fi's part of the PHY is left alone */
    CHECK_EQ(tracked[0], 1);
    CHECK_EQ(x.bus, NOBODY);
    CHECK(!touched(0x600c0018) && !touched(0x600c0020));
    vendor_host_end();
}

static void hanging(void *unused)
{
    (void)unused;
    vr_supply(true);
    vr_bluetooth = true;
    vr_facts.held = true;               /* as a stop that hangs leaves it */
    hangs = true;
    vo_port_phy(true);
    CHECK(false);
}

static void after_a_hang(void *unused)
{
    (void)unused;
    uint32_t before = vr_facts.calibrations;
    vr_supply(true);
    CHECK(!(*cell(DIG_PWC) & 1u << 17) && !(*cell(DIG_ISO) & 1u << 28));
    vo_port_phy(true);                  /* its lock was held by a task that is gone */
    CHECK_EQ(vr_facts.calibrations, before + 1);
    CHECK_EQ(vr_facts.at, VR_ON);
    CHECK(vr_facts.held && vr_transmitter_off());
    set_xpd_sar(true);                  /* and this is the first to ask for it again */
    CHECK_EQ(*cell(0x6000883c) >> 29 & 3, 3);
    set_xpd_sar(false);
    CHECK_EQ(*cell(0x6000883c) >> 29 & 3, 0);
    vo_port_phy(false);
    vr_supply(false);
    vendor_host_end();
}

static void run(void (*task)(void *))
{
    static uint32_t room[4000];
    vendor_host_start(0);
    vk_heap_init();
    vk_heap_add(room, sizeof room);
    vk_init(VENDOR_MHZ, vk_malloc, vk_free);
    vk_task_start(task, "test", 4096, NULL, 5);
    vendor_host_run();
}

int main(void)
{
    run(test);

    /* CPU1 stops for good in the middle of a calibration. */
    run(hanging);
    hangs = false;
    CHECK_EQ(vr_facts.at, VR_CALIBRATING);
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_TURNS);
    vx_converters(VX_BATTERY, true);    /* a burst of the battery's goes on */
    vx_cpu1(false);                     /* vp_stop() */
    vr_cut();
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_OFF);
    CHECK_EQ(x.bus, NOBODY);
    CHECK_EQ(*cell(0x6000883c) >> 29 & 3, 3);
    vx_converters(VX_BATTERY, false);
    CHECK(*cell(DIG_PWC) & 1u << 17 && *cell(DIG_ISO) & 1u << 28);
    CHECK_EQ(*cell(CLOCKS) & 0x31fcf, 0);
    CHECK(all_open(1u << 15));          /* the random numbers' */
    CHECK_EQ(*cell(0x6000883c) >> 29 & 3, 0);           /* the converter's supply */
    CHECK_EQ(*cell(0x6000e048) & 1u << 16, 0);          /* its bus */
    CHECK_EQ(*cell(0x60008850) & 3u << 22, 0);          /* the temperature sensor */
    CHECK_EQ(*cell(0x60008904) & 1u << 29, 0);
    CHECK(!vr_facts.held && !vr_bluetooth);
    CHECK_EQ(vr_facts.at, VR_OFF);
    run(after_a_hang);
    TEST_END();
}
