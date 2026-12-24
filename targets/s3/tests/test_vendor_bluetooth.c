/* The start and the stop of the closed Bluetooth controller
 * (vendor/bluetooth.c), and its end of the rings, on the real kernel. The
 * library is a stand-in here that notes the order of the calls: the real one
 * runs in the lab's CPU model. */
#include "vendor_host.h"
#include <stdint.h>
static volatile uint32_t *reg(uint32_t address);
#define REG(address) (*reg(address))
#include "../vendor/bluetooth.c"
#include "../../../tests/test.h"
#include <string.h>

static uint8_t memory[90000], rings[2 * VB_RING];
static char trace[256];

static void mark(const char *s)
{
    if (strlen(trace) + strlen(s) + 2 < sizeof trace) {
        strcat(trace, s);
        strcat(trace, " ");
    }
}

#define TRACE(want)                                                     \
    do {                                                                \
        if (strcmp(trace, want))                                        \
            printf("%s:%d: %s\n   want %s\n", __FILE__, __LINE__, trace, want), ++test_failures; \
        trace[0] = 0;                                                   \
    } while (0)

/* ---- The chip */

static struct {
    uint32_t at;
    volatile uint32_t value;
} registers[8];

static volatile uint32_t *reg(uint32_t address)
{
    for (unsigned i = 0; i < 8; ++i)
        if (registers[i].at == address || !registers[i].at) {
            registers[i].at = address;
            return &registers[i].value;
        }
    CHECK(false);
    return &registers[0].value;
}

static uint32_t enabled;
static void (*handler)(void *);

bool vo_port_route(uint32_t source, uint32_t number)
{
    CHECK_EQ(source, 81);
    CHECK_EQ(number, 12);
    return true;
}
bool vo_port_handler(uint32_t number, void (*fn)(void *), void *arg)
{
    CHECK(number == 12 && !arg);
    handler = fn;
    return true;
}
void vo_port_interrupts(uint32_t on, uint32_t off) { enabled = (enabled | on) & ~off; }

static void came(void *unused)
{
    if (handler && enabled >> 12 & 1 && REG(BELL))
        handler(unused);
}

/* CPU0's doorbell */
static void kicked(void *unused)
{
    vb_kick();
    came(unused);
}

/* ---- The rest of the folder */

bool vr_receive_only, vr_bluetooth;
vr_facts_t vr_facts;
static bool no_memory;
static uint32_t resets_then;            /* as the library started */

/* The clocks are its work, and test_vendor_radio.c looks at them. */
void vr_supply(bool on) { mark(on ? "supply" : "off"); }
void vo_port_phy(bool on)
{
    mark(on ? "phy" : "phy-off");
    CHECK(vr_bluetooth);
    vr_facts.failed = on && no_memory;
}
void vb_osi_clear(void) { mark("clear"); }
const ba_osi_t vb_osi;

/* ---- The library */

static int fails_at, step_now;
static const ba_hci_t *calls;
static uint8_t sent[8][VH_PACKET];
static unsigned sent_count, sent_size[8];
static void *kept;

static int answer(const char *name)
{
    mark(name);
    return ++step_now == fails_at ? -7 : 0;
}

void btdm_controller_rom_data_init(void) { mark("rom"); }
int btdm_osi_funcs_register(void *table)
{
    CHECK(table == &vb_osi);
    return answer("table");
}
bool btdm_lpclk_select_src(uint32_t source) { mark(source == BA_CLOCK_XTAL ? "crystal" : "slow"); return true; }
bool btdm_lpclk_set_div(uint32_t divider) { CHECK(divider == 40 || !divider); return true; }
int btdm_controller_init(ba_config_t *config)
{
    CHECK_EQ(config->magic, BA_CONFIG_MAGIC);
    CHECK_EQ(config->version, BA_CONFIG_VERSION);
    CHECK_EQ(config->bluetooth_mode, BA_MODE_BLE);
    CHECK_EQ(config->sleep_mode, 0);
    CHECK_EQ(config->ble_max_act, 2);
    CHECK_EQ(config->controller_task_prio, 23);
    CHECK_EQ(-24 + 3 * config->txpwr_dft, VENDOR_BLE_DBM);      /* ESP_PWR_LVL_N24 is 0 */
    resets_then = REG(RESETS);
    int error = answer("init");         /* which leaves nothing behind when it fails */
    if (!error)
        kept = vk_malloc(5000);
    return error;
}
void btdm_controller_deinit(void) { mark("deinit"); vk_free(kept); kept = NULL; }
void sdk_config_extend_set_pll_track(bool enable) { CHECK(!enable); }
int btdm_controller_enable(unsigned mode)
{
    CHECK_EQ(mode, BA_MODE_BLE);
    return answer("enable");
}
void btdm_controller_disable(void) { mark("disable"); }
void coex_pti_v2(void) { mark("pti"); }
int API_vhci_host_register_callback(const ba_hci_t *c) { calls = c; return answer("calls"); }
void API_vhci_host_send_packet(uint8_t *data, uint16_t size)
{
    CHECK(vk_may_wait());
    vk_sleep(1);                        /* until the controller has taken the last one */
    if (sent_count < 8) {
        memcpy(sent[sent_count], data, size);
        sent_size[sent_count] = size;
    }
    ++sent_count;
}

/* ---- */

static void (*subject)(void);

static uint32_t used(void)
{
    vk_heap_facts_t f;
    vk_heap_facts(&f);
    return f.used;
}

static void main_task(void *unused)
{
    (void)unused;
    uint32_t before = used();
    subject();
    vk_sleep(1);
    CHECK_EQ(used(), before);
    vendor_host_end();
}

static void run_test(void (*test)(void), int fails)
{
    vendor_host_start(1000);
    vk_heap_init();
    CHECK(vk_heap_add(memory, sizeof memory));
    vk_init(VENDOR_MHZ, vk_malloc, vk_free);
    memset(registers, 0, sizeof registers);
    REG(RESETS) = 0xffffffff;
    vr_bluetooth = no_memory = false;
    fails_at = fails;
    step_now = 0;
    sent_count = enabled = 0;
    handler = NULL;
    trace[0] = 0;
    subject = test;
    CHECK_EQ(vb_open(rings), sizeof rings);
    CHECK_EQ(vb_facts.state, VB_STARTING);
    CHECK(vk_task_start(main_task, "test", 4096, NULL, 10));
    vendor_host_run();
    vk_facts_t f;
    vk_facts(&f);
    CHECK_EQ(f.misused, 0);
}

static void begin(void) { CHECK(vk_task_start(vb_task, "bluetooth", 4096, NULL, 2)); }

static void good(void)
{
    /* A command that was there before the controller. */
    CHECK(vh_push(&vb_to, "\1\3\x0c\0", 4, NULL, 0));
    vb_kick();
    begin();
    vk_sleep(10);
    TRACE("clear supply rom table crystal init phy enable pti calls ");
    CHECK_EQ(vb_facts.state, VB_ON);
    CHECK_EQ(vb_facts.step, VB_RUNS);
    CHECK_EQ(vb_facts.error, 0);
    uint32_t stood = vb_facts.free;
    CHECK(stood && vb_facts.least && vb_facts.least <= stood && vb_facts.stack && !vb_facts.refused);
    /* This model has no stacks to measure but its own; the waiting task's never counts. */
    CHECK(vb_facts.task);
    CHECK_EQ(resets_then & BLUETOOTH_RESETS, 0);
    CHECK_EQ(resets_then | BLUETOOTH_RESETS, 0xffffffff);       /* and nobody else's */
    CHECK_EQ(sent_count, 1);
    CHECK(sent_size[0] == 4 && !memcmp(sent[0], "\1\3\x0c\0", 4));

    CHECK(vh_push(&vb_to, "\1a", 2, NULL, 0) && vh_push(&vb_to, "\2bc", 3, NULL, 0));
    vendor_host_raise(kicked, NULL);
    vk_sleep(1);
    CHECK(vh_push(&vb_to, "\1d", 2, NULL, 0));  /* while it waits for the first */
    vendor_host_raise(kicked, NULL);
    vk_sleep(10);
    CHECK_EQ(REG(BELL), 0);
    CHECK_EQ(sent_count, 4);
    CHECK(sent[1][1] == 'a' && sent[2][1] == 'b' && sent[3][1] == 'd' && sent_size[2] == 3);

    uint8_t packet[VH_PACKET];
    CHECK_EQ(calls->notify_host_recv((uint8_t *)"\4event", 6), 0);
    calls->notify_host_send_available();
    CHECK_EQ(vh_pop(&vb_from, packet), 6);
    CHECK(!memcmp(packet, "\4event", 6));
    static uint8_t much[VH_PACKET];
    for (unsigned i = 0; i < 20; ++i)
        calls->notify_host_recv(much, sizeof much);
    CHECK(vh_refused(&vb_from) > 0);

    CHECK(!vk_malloc(sizeof memory));   /* what the heap does is told once a second */
    void *more = vk_malloc(1000);
    vk_sleep(VB_COUNT_MS + 10);
    CHECK(vb_facts.free <= stood - 1000 && vb_facts.least <= vb_facts.free);
    CHECK_EQ(vb_facts.refused, 1);
    vk_free(more);

    vb_close();
    vendor_host_raise(came, NULL);
    vk_sleep(10);
    TRACE("disable phy-off deinit slow off clear ");
    CHECK_EQ(vb_facts.state, VB_OFF);
    CHECK_EQ(vb_facts.step, VB_DONE);
    CHECK_EQ(enabled, 0);
    CHECK(!vr_bluetooth);               /* Wi-Fi may be next */
}

static void closed_early(void)
{
    vb_close();
    begin();
    vk_sleep(10);
    TRACE("clear supply rom table crystal init phy enable pti calls disable phy-off deinit slow off clear ");
    CHECK_EQ(vb_facts.state, VB_OFF);
}

static int32_t want_error;
static uint8_t want_step;
static const char *want_trace;

static void check_failure(void)
{
    vk_sleep(10);
    TRACE(want_trace);
    CHECK_EQ(vb_facts.state, VB_FAILED);
    CHECK_EQ(vb_facts.step, want_step);
    CHECK_EQ(vb_facts.error, want_error);
}

static void fails(void)
{
    begin();
    check_failure();
}

static void failure(int at, vb_step_t step, const char *order)
{
    want_error = -7;
    want_step = (uint8_t)step;
    want_trace = order;
    run_test(fails, at);
}

static void fails_without_calibration(void)
{
    no_memory = true;
    want_error = 1;
    want_step = VB_PHY;
    want_trace = "clear supply rom table crystal init phy phy-off deinit slow off clear ";
    fails();
}

static void without_heap(void)
{
    begin();                            /* it runs when this task sleeps */
    void *p = vk_malloc(vk_heap_free() - VB_HEAP);
    CHECK(p && vk_heap_free() < VB_HEAP);
    want_error = VB_NO_HEAP;
    want_step = VB_SUPPLY;
    want_trace = "clear slow off clear ";
    check_failure();
    vk_free(p);
}

int main(void)
{
    run_test(good, 0);
    run_test(good, 0);                  /* and again: nothing is left from the first */
    run_test(closed_early, 0);
    failure(1, VB_SUPPLY, "clear supply rom table slow off clear ");
    failure(2, VB_INIT, "clear supply rom table crystal init slow off clear ");
    failure(3, VB_ENABLE, "clear supply rom table crystal init phy enable phy-off deinit slow off clear ");
    failure(4, VB_CALLS, "clear supply rom table crystal init phy enable pti calls disable phy-off deinit slow off clear ");
    run_test(fails_without_calibration, 0);
    run_test(without_heap, 0);
    TEST_END();
}
