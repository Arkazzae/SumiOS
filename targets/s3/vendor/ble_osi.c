#include "ble_osi.h"
#include "heap.h"
#include "kernel.h"
#include "osi.h"
#include "port_s3.h"

void esp_rom_delay_us(uint32_t us);

vb_osi_facts_t vb_osi_facts;

/* ---- Interrupts: lines of CPU1 that nobody else asks for. The core has one,
 * the baseband a second when the library wants it. Both have level 1: their
 * handlers lie in flash, and CPU1 stands at that level while it changes. */

static const uint8_t LINE[] = {8, 9};
enum { LINES = sizeof LINE };
_Static_assert((VP_LINES & (1u << 8 | 1u << 9)) == (1u << 8 | 1u << 9), "the port has a use for one of them");
static bool taken[LINES];

static uint32_t bit(const void *handle) { return 1u << *(const uint8_t *)handle; }

static int interrupt_alloc(int cpu, int source, void (*fn)(void *), void *arg, void **handle)
{
    (void)cpu;                  /* there is one for the library */
    for (unsigned i = 0; i < LINES; ++i) {
        if (taken[i])
            continue;
        if (source < 0 || !vo_port_handler(LINE[i], fn, arg) || !vo_port_route((uint32_t)source, LINE[i]))
            break;
        taken[i] = true;
        if (handle)
            *handle = (void *)(uintptr_t)&LINE[i];
        vo_port_interrupts(1u << LINE[i], 0);
        return 0;
    }
    ++vb_osi_facts.interrupts;
    return -1;
}

static int interrupt_enable(void *handle)
{
    vo_port_interrupts(bit(handle), 0);
    return 0;
}

static int interrupt_disable(void *handle)
{
    vo_port_interrupts(0, bit(handle));
    return 0;
}

static int interrupt_free(void *handle)
{
    interrupt_disable(handle);
    vo_port_handler(*(const uint8_t *)handle, NULL, NULL);
    taken[(const uint8_t *)handle - LINE] = false;
    return 0;
}

void vb_osi_clear(void)
{
    for (unsigned i = 0; i < LINES; ++i)
        if (taken[i])
            interrupt_free((void *)(uintptr_t)&LINE[i]);
}

static bool is_in_isr(void) { return !vk_may_wait(); }

/* The kernel switches by itself when an interrupt ends. */
static void nothing(void) {}

/* ---- Semaphores, mutexes, queues */

static void *queue_create(uint32_t room, uint32_t item)
{
    size_t data;
    if (!room || __builtin_mul_overflow((size_t)room, (size_t)item, &data) ||
        data > INT32_MAX - sizeof(vk_queue_t))
        return NULL;
    vk_queue_t *q = vk_malloc(sizeof *q + data);
    if (q)
        vk_queue_init(q, q + 1, item, room, 0);
    return q;
}

static void queue_delete(void *q)
{
    if (!q)
        return;
    vk_drop(q);
    vk_free(q);
}

static int queue_send(void *q, void *item, uint32_t ms) { return vk_send(q, item, VK_BACK, ms); }
static int queue_receive(void *q, void *item, uint32_t ms) { return vk_receive(q, item, ms); }

static int queue_send_from_isr(void *q, void *item, void *woken)
{
    if (woken)
        *(int32_t *)woken = 0;
    return vk_send(q, item, VK_BACK, 0);
}

static int queue_receive_from_isr(void *q, void *item, void *woken)
{
    if (woken)
        *(int32_t *)woken = 0;
    return vk_receive(q, item, 0);
}

static void *semphr_create(uint32_t max, uint32_t init)
{
    vk_queue_t *q = init <= max ? queue_create(max, 0) : NULL;
    if (q)
        q->count = init;
    return q;
}

static int semphr_take(void *s, uint32_t ms) { return vk_receive(s, NULL, ms); }
static int semphr_give(void *s) { return vk_send(s, NULL, VK_BACK, 0); }
static int semphr_take_from_isr(void *s, void *woken) { return queue_receive_from_isr(s, NULL, woken); }
static int semphr_give_from_isr(void *s, void *woken) { return queue_send_from_isr(s, NULL, woken); }

static void *mutex_create(void)
{
    vk_mutex_t *m = vk_malloc(sizeof *m);
    if (m)
        vk_mutex_init(m);
    return m;
}

static void mutex_delete(void *m)
{
    if (!m)
        return;
    vk_mutex_drop(m);
    vk_free(m);
}

static int mutex_lock(void *m) { return vk_lock(m, VK_FOREVER); }
static int mutex_unlock(void *m) { return vk_unlock(m); }

/* ---- Tasks and time */

static int task_create(void *fn, const char *name, uint32_t stack, void *arg, uint32_t priority,
                       void *handle, uint32_t core)
{
    (void)core;
    vk_task_t *unused;
    return vk_task_start_as(handle ? handle : &unused, (void (*)(void *))(uintptr_t)fn, name, stack,
                            arg, priority);
}

static void task_delete(void *task) { vk_task_end(task); }
static int64_t time_us(void) { return (int64_t)vk_now(); }

/* ---- Memory, all of it one heap that the radio reaches */

static void *allocate(size_t size) { return vk_malloc(size); }

/* ---- Numbers */

static int read_mac(uint8_t mac[6])
{
    vo_port_mac(mac);
    mac[5] = (uint8_t)(mac[5] + 2);     /* Bluetooth's is the third of the chip */
    return 0;
}

static void seed(unsigned value) { (void)value; }
static int random_word(void) { return (int)vo_port_random(); }

/* ---- The modem's sleep is off. Its clock runs at 1 MHz (bluetooth.c). */

static uint32_t cycles_to_half_us(uint32_t cycles, uint32_t *rest)
{
    (void)rest;                 /* nothing is lost */
    return 2 * cycles;
}

static uint32_t half_us_to_cycles(uint32_t half_us) { return half_us / 2; }
static bool sleep_check(int32_t *half_slots) { (void)half_slots; return false; }
static void asleep(void) { ++vb_osi_facts.asleep; }
static void sleep_enter(uint32_t cycles) { (void)cycles; asleep(); }

static void backup_copy(uint32_t reg, uint32_t memory, uint32_t n, bool to_memory)
{
    (void)reg; (void)memory; (void)n; (void)to_memory;
    asleep();
}

/* ---- Coexistence with Wi-Fi: one radio at a time, so nothing to share.
 * These are the answers of ESP-IDF without its coexistence. */

static void coex_sleep(bool sleep) { (void)sleep; }
static int coex_callback(void *fn) { (void)fn; return 0; }
static void coex_bits(uint32_t type, uint32_t status) { (void)type; (void)status; }
static uint32_t coex_interval(void) { return 0; }
static uint8_t coex_period(void) { return 0; }
static void *coex_phase(void) { return NULL; }
static bool coex_wakeup(void) { return false; }

/* ---- Trouble */

static void failed(void)
{
    ++vb_osi_facts.failed;
    vb_osi_facts.failed_at = __builtin_extract_return_addr(__builtin_return_address(0));
}

/* Empty where ESP-IDF's table is. */
const ba_osi_t vb_osi = {
    .magic = BA_OSI_MAGIC,
    .version = BA_OSI_VERSION,
    .interrupt_alloc = interrupt_alloc,
    .interrupt_free = interrupt_free,
    .interrupts_off = vk_enter,
    .interrupts_back = vk_leave,
    .task_yield = vk_yield,
    .task_yield_from_isr = nothing,
    .semphr_create = semphr_create,
    .semphr_delete = queue_delete,
    .semphr_take_from_isr = semphr_take_from_isr,
    .semphr_give_from_isr = semphr_give_from_isr,
    .semphr_take = semphr_take,
    .semphr_give = semphr_give,
    .mutex_create = mutex_create,
    .mutex_delete = mutex_delete,
    .mutex_lock = mutex_lock,
    .mutex_unlock = mutex_unlock,
    .queue_create = queue_create,
    .queue_delete = queue_delete,
    .queue_send = queue_send,
    .queue_send_from_isr = queue_send_from_isr,
    .queue_recv = queue_receive,
    .queue_recv_from_isr = queue_receive_from_isr,
    .task_create = task_create,
    .task_delete = task_delete,
    .is_in_isr = is_in_isr,
    .malloc = allocate,
    .malloc_internal = allocate,
    .free = vk_free,
    .read_mac = read_mac,
    .srand = seed,
    .rand = random_word,
    .cycles_to_half_us = cycles_to_half_us,
    .half_us_to_cycles = half_us_to_cycles,
    .sleep_check = sleep_check,
    .sleep_enter_1 = sleep_enter,
    .sleep_enter_2 = asleep,
    .sleep_exit_3 = asleep,
    .coex_wifi_sleep = coex_sleep,
    .coex_callback = coex_callback,
    .coex_bits_set = coex_bits,
    .coex_bits_clear = coex_bits,
    .coex_interval = coex_interval,
    .coex_period = coex_period,
    .coex_phase = coex_phase,
    .interrupt_enable = interrupt_enable,
    .interrupt_disable = interrupt_disable,
    .power_down = asleep,
    .power_up = asleep,
    .backup_copy = backup_copy,
    .malloc_retention = allocate,
    .delay_us = esp_rom_delay_us,
    .table_ready = nothing,
    .wakeup_request = coex_wakeup,
    .wakeup_request_end = nothing,
    .time_us = time_us,
    .failed = failed,
};
