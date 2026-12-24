#include "radio.h"
#include "across.h"
#include "heap.h"
#include "kernel.h"
#include "osi.h"

#ifndef REG                         /* tests/test_vendor_radio.c has its own */
#define REG(address) (*(volatile uint32_t *)(address))
#endif

/* S3 TRM and the public headers of ESP-IDF 6.1.1, soc/esp32s3. */
enum {
    /* SYSCON_WIFI_CLK_EN. ESP-IDF opens all of them as it starts the chip
     * (clk.c), so nothing in its drivers says that they need more than the
     * common ones. A reset of the chip leaves some closed, and without them
     * the MAC takes no write: the library then waits for it for ever. */
    MODEM_CLOCKS_ALL = 0xfb9fcf,
    CLOSED_BY_RESET = 0x31fcf,
    MODEM_CLOCKS_COMMON = 0x78078f,     /* the PHY's, bit 22, among them */
    CLOCK_RANDOM = 1 << 15,             /* never off again: random numbers */
    MODEM_RESETS = 0x2a1f,              /* SYSCON_WIFI_RST_EN */
    MAC_RESET = 1 << 2,
    MODEM_OFF = 1 << 17,                /* RTC_CNTL_DIG_PWC */
    MODEM_ISOLATED = 1 << 28,           /* RTC_CNTL_DIG_ISO */
    CALIBRATION = 1904,                 /* bytes, esp_phy_calibration_data_t */
    CALIBRATE_ALL = 2,                  /* PHY_RF_CAL_FULL */
    KEPT = 21,                          /* words of phy_dig_reg_backup */
    TRACK_US = 1000000,
};
/* Leaves out the repair of the PHY for a changed temperature, once a second.
 * Only for a run that is over sooner. */
#ifndef VR_NO_TRACKING
#define VR_NO_TRACKING 0
#endif
#define CLOCKS 0x60026014u
#define RESETS 0x60026018u
#define DIG_PWC 0x60008090u
#define DIG_ISO 0x60008094u
/* Front end: bits 11:10 at 2 force the transmitter off, bits 2 and 4 of the
 * other open its amplifier (radio/phy/phy.c has the measurements). */
#define TX_FORCE 0x60006110u
#define TX_STEPS 0x6000610cu

/* libphy.a */
extern const uint8_t phy_init_data[128];
void phy_init_param_set(uint8_t combo);
void phy_bbpll_en_usb(bool on);
int register_chipv7_phy(const void *init, void *calibration, int mode);
void phy_wifi_enable_set(uint8_t on);
void phy_param_track_tot(bool wifi, bool bluetooth);
void phy_wakeup_init(void);
uint8_t phy_dig_reg_backup(bool store, uint32_t *to);
void phy_close_rf(void);
void phy_xpd_tsens(void);
void phy_wait_freq_hw_hop_done(void);
void esp_rom_delay_us(uint32_t us);

bool vr_receive_only, vr_bluetooth;
vr_facts_t vr_facts;
static vk_mutex_t lock;
static vk_timer_t track;
static uint32_t kept[KEPT];
static bool active, calibrated;
static uint8_t sar_bus_users, sar_users;
static bool adc_on, detector_on, sensor_on;

static void set(uint32_t at, uint32_t bits) { REG(at) |= bits; }
static void clear(uint32_t at, uint32_t bits) { REG(at) &= ~bits; }

/* ---- Supply */

static void no_supply(void)
{
    vr_facts.held = false;
    set(DIG_ISO, MODEM_ISOLATED);
    set(DIG_PWC, MODEM_OFF);
    clear(CLOCKS, CLOSED_BY_RESET);
}

/* The random source on CPU0 uses the word of the clocks too, hence the lock. */
void vr_supply(bool on)
{
    vx_bus_enter();
    if (on) {
        set(CLOCKS, MODEM_CLOCKS_ALL);
        clear(DIG_PWC, MODEM_OFF);
        esp_rom_delay_us(10);
        set(CLOCKS, MODEM_CLOCKS_COMMON);
        set(RESETS, MODEM_RESETS);
        clear(RESETS, MODEM_RESETS);
        clear(DIG_ISO, MODEM_ISOLATED);
        clear(CLOCKS, MODEM_CLOCKS_COMMON);
        vk_mutex_init(&lock);
        active = calibrated = false;
        sar_bus_users = sar_users = 0;  /* The last driver may have been cut off. */
        adc_on = detector_on = sensor_on = false;
    } else {
        no_supply();
    }
    vx_bus_leave();
}

void vr_hold(void)
{
    REG(TX_FORCE) = (REG(TX_FORCE) & ~(3u << 10)) | 2u << 10;
    clear(TX_STEPS, 1u << 2 | 1u << 4);
}

bool vr_transmitter_off(void)
{
    return (REG(TX_FORCE) >> 10 & 3) == 2 && !(REG(TX_STEPS) & (1u << 2 | 1u << 4));
}

/* The library closes both directions while it changes the channel, and opens
 * both again. --wrap in build.sh leads its calls here. */
void __real_force_txrx_off(bool off);
void __wrap_force_txrx_off(bool off);
void __wrap_force_txrx_off(bool off)
{
    if (off || !vr_facts.held) {
        __real_force_txrx_off(off);
        return;
    }
    REG(TX_FORCE) = (REG(TX_FORCE) & ~(15u << 8)) | 2u << 10 | 2u << 8;
    esp_rom_delay_us(1);
    REG(TX_FORCE) &= ~(3u << 8);        /* reception alone, on its own again */
    esp_rom_delay_us(1);
}

/* The MAC has no clock gate of its own on this chip. */
void vo_port_clock(bool on) { (void)on; }

void vo_port_reset_mac(void)
{
    vk_enter();
    set(RESETS, MAC_RESET);
    clear(RESETS, MAC_RESET);
    if (vr_receive_only)
        vr_hold();
    vk_leave();
}

/* ---- PHY */

static void follow(void *unused)
{
    (void)unused;
    vk_lock(&lock, VK_FOREVER);
    if (active)
        phy_param_track_tot(!vr_bluetooth, vr_bluetooth);
    vk_unlock(&lock);
}

static void calibrate(void)
{
    uint32_t *data = vk_calloc(1, CALIBRATION);
    if (!data) {
        vr_facts.failed = true;
        return;
    }
    vo_port_mac((uint8_t *)data + 4);   /* after four bytes of version */
    uint64_t from = vk_now();
    phy_init_param_set(1);
    phy_bbpll_en_usb(true);             /* or USB loses its clock */
    vr_facts.result = register_chipv7_phy(phy_init_data, data, CALIBRATE_ALL);
    vr_facts.calibration_us = (uint32_t)(vk_now() - from);
    ++vr_facts.calibrations;
    vk_free(data);                      /* the library keeps a copy */
    calibrated = true;
}

void vo_port_phy(bool on)
{
    vk_lock(&lock, VK_FOREVER);
    if (on && !active) {
        vr_facts.at = VR_CLOCKS;
        vx_radio(VX_RADIO_TURNS);
        vx_bus_enter();
        set(CLOCKS, MODEM_CLOCKS_COMMON | CLOCK_RANDOM);
        vx_bus_leave();
        vr_facts.at = VR_CALIBRATING;
        if (calibrated) {
            phy_wakeup_init();
            phy_dig_reg_backup(false, kept);
        } else {
            calibrate();
        }
        active = calibrated;
        ++vr_facts.starts;
        vk_timer_set(&track, follow, NULL);
        if (!VR_NO_TRACKING)
            vk_timer_arm(&track, TRACK_US, true);
        if (vr_receive_only) {
            vr_hold();
            vr_facts.held = true;
        }
        vr_facts.at = VR_ENABLING;
        if (!vr_bluetooth)
            phy_wifi_enable_set(1);
        vr_facts.at = VR_ON;
        vx_radio(active ? VX_RADIO_ON : VX_RADIO_OFF);
    } else if (!on && active) {
        vr_facts.held = false;          /* before the clocks go */
        vr_facts.at = VR_STOPPING;
        vx_radio(VX_RADIO_TURNS);
        vk_timer_stop(&track);
        if (!vr_bluetooth)
            phy_wifi_enable_set(0);
        phy_dig_reg_backup(true, kept);
        phy_close_rf();
        phy_xpd_tsens();
        phy_wait_freq_hw_hop_done();
        vx_bus_enter();
        clear(CLOCKS, MODEM_CLOCKS_COMMON);
        vx_bus_leave();
        vx_radio(VX_RADIO_OFF);
        active = false;
        vr_facts.at = VR_OFF;
        ++vr_facts.stops;
    }
    vk_unlock(&lock);
}

/* ---- What else the library asks of the chip */

uint32_t vo_port_random(void) { return REG(0x6003507c); }

/* The library counts on it in its sleep, which is off. The slow clock's
 * 136 kHz, not measured. */
uint32_t vo_port_slow_clock(void) { return (1000000u << 12) / 136000u; }

void vo_port_mac(uint8_t mac[6])
{
    uint32_t low = REG(0x60007044), high = REG(0x60007048);     /* read-only copies of the fuses */
    for (unsigned i = 0; i < 6; ++i)
        mac[5 - i] = (uint8_t)(i < 4 ? low >> 8 * i : high >> 8 * (i - 4));
}

/* ---- Called by libphy.a */

uint32_t phy_enter_critical(void);
uint32_t phy_enter_critical(void)
{
    vk_enter();
    return 0;
}

void phy_exit_critical(uint32_t old);
void phy_exit_critical(uint32_t old)
{
    (void)old;
    vk_leave();
}

void phy_i2c_enter_critical(void);
void phy_i2c_enter_critical(void) { vx_bus_enter(); }
void phy_i2c_exit_critical(void);
void phy_i2c_exit_critical(void) { vx_bus_leave(); }

/* The analog bus reaches the SAR converter's block only when told to. */
static void sar_bus(bool on)
{
    if (on && !sar_bus_users++) {
        clear(0x6000e044, 1u << 18);
        set(0x6000e048, 1u << 16);
    } else if (!on && sar_bus_users && !--sar_bus_users) {
        clear(0x6000e048, 1u << 16);
    }
}

static void sar_power(bool on)
{
    if (on) {
        sar_bus(true);
        if (!sar_users++) {
            set(0x60008904, 1u << 30);
            vx_converters(VX_PHY, true);
        }
    } else if (sar_users) {
        if (!--sar_users) {
            set(0x60008904, 1u << 30);
            vx_converters(VX_PHY, false);
        }
        sar_bus(false);
    }
}

static void sar_user(bool *mine, bool on)
{
    vx_bus_enter();
    if (*mine != on) {
        *mine = on;
        sar_power(on);
    }
    vx_bus_leave();
}

void set_xpd_sar(bool on);
void set_xpd_sar(bool on) { sar_user(&adc_on, on); }
void phy_set_pwdet_power(bool on);
void phy_set_pwdet_power(bool on) { sar_user(&detector_on, on); }

static void sensor(bool on)
{
    if (on && !sensor_on) {
        sar_bus(true);
        set(0x60008904, 1u << 29);
        set(0x60008908, 1u << 29);
        clear(0x60008908, 1u << 29);
        set(0x60008850, 1u << 23);
        REG(0x60008854) = (REG(0x60008854) & ~(3u << 12)) | 1u << 12;
        set(0x60008850, 1u << 22);
    } else if (!on && sensor_on) {
        clear(0x60008850, 1u << 23 | 1u << 22);
        clear(0x60008854, 3u << 12);
        clear(0x60008904, 1u << 29);
        sar_bus(false);
    }
    sensor_on = on;
}

void phy_set_tsens_power(bool on);
void phy_set_tsens_power(bool on)
{
    vx_bus_enter();                     /* vx_cpu1() has opened its bus clock */
    sensor(on);
    vx_bus_leave();
}

/* On CPU0 after vp_stop(). CPU1 is in its reset, which has freed the bus, and
 * nothing else on CPU0 is between a take and a give of the bus when this
 * runs. So it needs no lock, and those of the kernel are CPU1's. */
void vr_cut(void)
{
    no_supply();
    sensor(false);
    if (detector_on)
        sar_power(false);
    if (adc_on)
        sar_power(false);
    adc_on = detector_on = false;
    vr_bluetooth = false;
    vr_facts.at = VR_OFF;
}

/* esp_efuse's order: the lowest byte of the first word is the last. */
void esp_phy_efuse_get_mac(uint8_t *mac);
void esp_phy_efuse_get_mac(uint8_t *mac)
{
    uint32_t low = REG(0x60007044), high = REG(0x60007048);
    for (unsigned i = 0; i < 6; ++i)
        mac[i] = (uint8_t)(i < 4 ? low >> 8 * i : high >> 8 * (i - 4));
}

uint32_t esp_phy_efuse_get_chip_ver_pkg(void);
uint32_t esp_phy_efuse_get_chip_ver_pkg(void) { return REG(0x60007050) >> 21 & 7; }
