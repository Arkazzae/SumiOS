#include "bluetooth.h"
#include "ble_osi.h"
#include "heap.h"
#include "kernel.h"
#include "osi.h"
#include "radio.h"

#ifndef REG                         /* tests/test_vendor_bluetooth.c has its own */
#define REG(address) (*(volatile uint32_t *)(address))
#endif
#define CLOCKS 0x60026014u              /* SYSCON_WIFI_CLK_EN */
#define RESETS 0x60026018u              /* SYSCON_WIFI_RST_EN */
#define BELL 0x600c0038u                /* SYSTEM_CPU_INTR_FROM_CPU_2 */

enum {
    /* All that ESP-IDF opens as it starts the chip (clk.c), long before its
     * drivers. A reset closes some of them, those of Bluetooth's baseband and
     * link controller, 11, 16 and 17, among them. */
    MODEM_CLOCKS = 0xfb9fcf,
    CLOSED_BY_RESET = 0x31fcf,
    PHY_CLOCKS = 0x78078f,              /* closed until the PHY starts */
    /* Baseband, MAC and low-power part, each with its registers. */
    BLUETOOTH_RESETS = 1 << 3 | 1 << 9 | 1 << 10 | 1 << 11 | 1 << 12 | 1 << 13,
    CRYSTAL_MHZ = 40,
    BELL_SOURCE = 81, BELL_LINE = 12,
};

vb_facts_t vb_facts;
vh_ring_t vb_to, vb_from;
static uint8_t to_data[VB_RING], from_data[VB_RING];
static vk_queue_t work;
static volatile bool closing;

/* ---- CPU0 */

void vb_open(void)
{
    vh_ring_init(&vb_to, to_data, sizeof to_data);
    vh_ring_init(&vb_from, from_data, sizeof from_data);
    vk_queue_init(&work, NULL, 0, 1, 0);
    closing = false;
    vb_facts = (vb_facts_t){.state = VB_STARTING};
}

void vb_kick(void) { REG(BELL) = 1; }

void vb_close(void)
{
    closing = true;
    vb_kick();
}

/* ---- HCI, on CPU1 */

static void bell(void *unused)
{
    (void)unused;
    REG(BELL) = 0;
    vk_send(&work, NULL, VK_BACK, 0);
}

static void room(void) {}               /* the call below waits by itself */

/* In the controller's task. A packet that does not fit is counted in the ring,
 * and the host's side gives up on the controller. */
static int receive(uint8_t *data, uint16_t size)
{
    vh_push(&vb_from, data, size, NULL, 0);
    return 0;
}

static void run(void)
{
    static uint8_t packet[VH_PACKET];   /* the library copies it */
    vo_port_handler(BELL_LINE, bell, NULL);
    vo_port_route(BELL_SOURCE, BELL_LINE);
    vo_port_interrupts(1u << BELL_LINE, 0);
    while (!closing) {
        for (unsigned n; !closing && (n = vh_pop(&vb_to, packet));)
            API_vhci_host_send_packet(packet, (uint16_t)n);
        vk_receive(&work, NULL, VK_FOREVER);
    }
    vo_port_interrupts(0, 1u << BELL_LINE);
}

/* ---- Start and stop */

static void set(uint32_t at, uint32_t bits) { REG(at) |= bits; }
static void clear(uint32_t at, uint32_t bits) { REG(at) &= ~bits; }

static void supply(bool on)
{
    if (on)
        vr_supply(true);
    vk_enter();
    if (on) {
        set(CLOCKS, MODEM_CLOCKS & ~PHY_CLOCKS);
        set(RESETS, BLUETOOTH_RESETS);
        clear(RESETS, BLUETOOTH_RESETS);
    } else {
        clear(CLOCKS, CLOSED_BY_RESET);
    }
    vk_leave();
    if (!on)
        vr_supply(false);
}

/* ESP-IDF's defaults, except where it says so. */
static const ba_config_t CONFIG = {
    .magic = BA_CONFIG_MAGIC,
    .version = BA_CONFIG_VERSION,
    .controller_task_stack_size = 4096,
    .controller_task_prio = VK_PRIORITIES - 2,
    .controller_task_run_cpu = 1,       /* here there is no other */
    .bluetooth_mode = BA_MODE_BLE,
    .ble_max_act = 2,                   /* 6: we have one link and one advertiser */
    .hci_tl_type = BA_HCI_CALLS,
    .txpwr_dft = BA_POWER_9_DBM,
    .cfg_mask = 1,
    .ble_adv_dup_filt_max = 1,          /* 30, and the next two 100: for scanning */
    .normal_adv_size = 10,
    .mesh_adv_size = 10,
    .hw_target_code = BA_TARGET_S3,
    .slave_ce_len_min = 5,
    .cca_thresh = 75,
    .ble_chan_ass_en = 1,
    .ble_ping_en = 1,
    .run_in_flash = true,               /* false: this archive has no other code */
    .enc_en = true,
    .connect_en = true,
    .adv_en = true,
};

static bool step(vb_step_t next, int32_t error)
{
    vb_facts.error = error;
    if (!error)
        vb_facts.step = (uint8_t)next;
    return !error;
}

/* The order is ESP-IDF's, bt.c. */
static bool start(void)
{
    static const ba_hci_t calls = {room, receive};
    ba_config_t config = CONFIG;        /* the library takes what it needs out of it */
    if (!step(VB_SUPPLY, vk_heap_free() < VB_HEAP ? VB_NO_HEAP : 0))
        return false;
    supply(true);
    btdm_controller_rom_data_init();
    if (!step(VB_CLOCK, btdm_osi_funcs_register((void *)(uintptr_t)&vb_osi)))
        return false;
    /* 1 MHz for the timer of a sleep that never comes. */
    btdm_lpclk_select_src(BA_CLOCK_XTAL);
    btdm_lpclk_set_div(CRYSTAL_MHZ);
    vb_facts.step = VB_INIT;
    if (!step(VB_PHY, btdm_controller_init(&config)))
        return false;
    vr_bluetooth = true;
    vo_port_phy(true);
    vk_enter();
    set(CLOCKS, MODEM_CLOCKS);
    vk_leave();
    if (!step(VB_ENABLE, vr_facts.failed))
        return false;
    sdk_config_extend_set_pll_track(false);     /* radio.c follows the temperature */
    if (!step(VB_CALLS, btdm_controller_enable(BA_MODE_BLE)))
        return false;
    coex_pti_v2();
    return step(VB_RUNS, API_vhci_host_register_callback(&calls));
}

/* From wherever the start got to. */
static void stop(void)
{
    uint8_t reached = vb_facts.step;
    vb_facts.step = VB_DISABLE;
    if (reached >= VB_CALLS)
        btdm_controller_disable();
    if (reached >= VB_PHY)
        vo_port_phy(false);
    vb_facts.step = VB_DEINIT;
    if (reached >= VB_PHY)
        btdm_controller_deinit();
    btdm_lpclk_select_src(BA_CLOCK_SLOW);
    btdm_lpclk_set_div(0);
    vr_bluetooth = false;
    supply(false);
    vb_osi_clear();
    vb_facts.step = VB_DONE;
}

void vb_task(void *unused)
{
    (void)unused;
    bool good = start();
    if (good) {
        vb_facts.state = VB_ON;
        run();
        vb_facts.state = VB_STOPPING;
    }
    vb_step_t failed = vb_facts.step;
    int32_t error = vb_facts.error;
    stop();
    if (good) {
        vb_facts.state = VB_OFF;
        return;
    }
    vb_facts.step = (uint8_t)failed;
    vb_facts.error = error;
    vb_facts.state = VB_FAILED;
}
