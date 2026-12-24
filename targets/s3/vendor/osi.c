#include "osi.h"
#include "heap.h"
#include "kernel.h"
#include <string.h>

vo_facts_t vo_facts;
static void (*heard)(int32_t id, const void *data, size_t size);
static void (*moved)(const char *to, unsigned code);

void vo_on_event(void (*fn)(int32_t id, const void *data, size_t size))
{
    heard = fn;
}

void vo_on_state(void (*fn)(const char *to, unsigned code)) { moved = fn; }

static void nothing(void) {}
static int zero(void) { return 0; }

/* ---- Interrupts and masks */

static bool is_chip(void) { return true; }

static void set_intr(int32_t cpu, uint32_t source, uint32_t number, int32_t priority)
{
    (void)cpu;                  /* there is one for the library */
    (void)priority;             /* and one level that calls C */
    if (!vo_port_route(source, number))
        ++vo_facts.interrupts;
}

static void clear_intr(uint32_t source, uint32_t number)
{
    (void)source;
    (void)number;
}

static void set_isr(int32_t number, void *fn, void *arg)
{
    if (!vo_port_handler((uint32_t)number, (void (*)(void *))(uintptr_t)fn, arg))
        ++vo_facts.interrupts;
}

static void ints_on(uint32_t mask) { vo_port_interrupts(mask, 0); }
static void ints_off(uint32_t mask) { vo_port_interrupts(0, mask); }
static bool is_from_isr(void) { return !vk_may_wait(); }

/* One CPU, so a spin lock is the mask alone. The library wants an address. */
static void *spin_lock_create(void) { return vk_calloc(1, 8); }

static uint32_t int_disable(void *mux)
{
    (void)mux;
    vk_enter();
    return 0;
}

static void int_restore(void *mux, uint32_t old)
{
    (void)mux;
    (void)old;
    vk_leave();
}

/* ---- Semaphores, mutexes, queues, event groups */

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

static void *semphr_create(uint32_t max, uint32_t init)
{
    vk_queue_t *q = init <= max ? queue_create(max, 0) : NULL;
    if (q)
        q->count = init;
    return q;
}

static int32_t semphr_take(void *s, uint32_t ticks) { return vk_receive(s, NULL, ticks); }
static int32_t semphr_give(void *s) { return vk_send(s, NULL, VK_BACK, 0); }
static void *thread_semphr(void) { return vk_task_signal(); }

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

static int32_t mutex_lock(void *m) { return vk_lock(m, VK_FOREVER); }
static int32_t mutex_unlock(void *m) { return vk_unlock(m); }

static int32_t queue_send(void *q, void *item, uint32_t ticks)
{
    return vk_send(q, item, VK_BACK, ticks);
}

static int32_t queue_send_from_isr(void *q, void *item, void *woken)
{
    /* The kernel switches by itself when the interrupt ends. */
    if (woken)
        *(int32_t *)woken = 0;
    return vk_send(q, item, VK_BACK, 0);
}

static int32_t queue_send_front(void *q, void *item, uint32_t ticks)
{
    return vk_send(q, item, VK_FRONT, ticks);
}

static int32_t queue_receive(void *q, void *item, uint32_t ticks)
{
    return vk_receive(q, item, ticks);
}

static uint32_t queue_waiting(void *q) { return vk_waiting(q); }

/* The library looks into this one: its first word is the queue. */
typedef struct {
    void *queue, *storage;
} library_queue_t;

static void *library_queue_create(int room, int item)
{
    library_queue_t *q = room > 0 && item >= 0 ? vk_malloc(sizeof *q) : NULL;
    if (!q)
        return NULL;
    q->storage = NULL;
    q->queue = queue_create((uint32_t)room, (uint32_t)item);
    if (!q->queue) {
        vk_free(q);
        return NULL;
    }
    return q;
}

static void library_queue_delete(void *queue)
{
    library_queue_t *q = queue;
    if (!q)
        return;
    queue_delete(q->queue);
    vk_free(q);
}

static void *events_create(void) { return vk_calloc(1, sizeof(vk_events_t)); }

static void events_delete(void *e)
{
    if (!e)
        return;
    vk_drop(e);
    vk_free(e);
}

static uint32_t events_set(void *e, uint32_t bits) { return vk_events_set(e, bits); }
static uint32_t events_clear(void *e, uint32_t bits) { return vk_events_clear(e, bits); }

static uint32_t events_wait(void *e, uint32_t bits, int clear, int all, uint32_t ticks)
{
    return vk_events_wait(e, bits, clear != 0, all != 0, ticks);
}

/* ---- Tasks and time */

static int32_t task_create(void *fn, const char *name, uint32_t stack, void *arg,
                           uint32_t priority, void *handle)
{
    vk_task_t *unused;
    /* The library's highest is one below the number of priorities. */
    return vk_task_start_as(handle ? handle : &unused, (void (*)(void *))(uintptr_t)fn, name, stack,
                            arg, priority);
}

static int32_t task_create_on(void *fn, const char *name, uint32_t stack, void *arg,
                              uint32_t priority, void *handle, uint32_t core)
{
    (void)core;
    return task_create(fn, name, stack, arg, priority, handle);
}

static void task_delete(void *task) { vk_task_end(task); }
static int32_t ms_to_tick(uint32_t ms) { return (int32_t)ms; }
static void *task_current(void) { return vk_task_self(); }
static int32_t priorities(void) { return VK_PRIORITIES; }
static int64_t time_us(void) { return (int64_t)vk_now(); }
static uint32_t time_ms(void) { return (uint32_t)(vk_now() / 1000); }

static int get_time(void *to)
{
    struct { uint64_t s; long us; } *t = to;
    uint64_t us = vk_now();
    t->s = us / 1000000;
    t->us = (long)(us % 1000000);
    return 0;
}

static void timer_set(void *t, void *fn, void *arg)
{
    vk_timer_set(t, (void (*)(void *))(uintptr_t)fn, arg);
}

static void timer_arm(void *t, uint32_t ms, bool repeat)
{
    vk_timer_arm(t, (uint64_t)ms * 1000, repeat);
}

static void timer_arm_us(void *t, uint32_t us, bool repeat) { vk_timer_arm(t, us, repeat); }
static void timer_stop(void *t) { vk_timer_stop(t); }

static void timer_done(void *t) { vk_timer_set(t, NULL, NULL); }

/* ---- Memory, all of it one heap that the DMA reaches */

static void *allocate(size_t size) { return vk_malloc(size); }
static void *zeroed(size_t size) { return vk_calloc(1, size); }

/* ---- Events, numbers, logs, storage */

static int32_t event_post(const char *base, int32_t id, void *data, size_t size, uint32_t ticks)
{
    (void)base;                 /* the library has one base */
    (void)ticks;
    ++vo_facts.events;
    if (heard)
        heard(id, data, size);
    return WA_OK;
}

static uint32_t random_word(void) { return vo_port_random(); }
static unsigned long random_long(void) { return vo_port_random(); }

static int get_random(uint8_t *to, size_t n)
{
    while (n) {
        uint32_t word = vo_port_random();
        size_t part = n < sizeof word ? n : sizeof word;
        memcpy(to, &word, part);
        to += part;
        n -= part;
    }
    return 0;
}

/* 0 is the station, 1 the access point, 2 Bluetooth, 3 the cable. */
static int read_mac(uint8_t *mac, unsigned type)
{
    if (!mac || type > 3)
        return WA_BAD_ARGUMENT;
    vo_port_mac(mac);
    mac[5] = (uint8_t)(mac[5] + type);
    return WA_OK;
}

static void log_line(unsigned level, const char *tag, const char *format, ...)
{
    (void)level;
    (void)tag;
    (void)format;
    ++vo_facts.log_lines;
}

/* The pinned library has this line, see vendor/libs.json. */
static void log_list(unsigned level, const char *tag, const char *format, va_list args)
{
    log_line(level, tag, format);
    if (moved && !strcmp(format, "state: %s -> %s (0x%x)")) {
        va_arg(args, const char *);
        const char *to = va_arg(args, const char *);
        moved(to, va_arg(args, unsigned));
    }
}

static int nvs_open(const char *name, unsigned mode, uint32_t *h)
{
    (void)name;
    (void)mode;
    *h = 0;
    return WA_NVS_CLOSED;
}

static void nvs_close(uint32_t h) { (void)h; }
static int nvs_commit(uint32_t h) { (void)h; return WA_NVS_CLOSED; }
static int nvs_erase(uint32_t h, const char *key) { (void)h; (void)key; return WA_NVS_CLOSED; }

#define NO_NVS(type, name)                                                              \
    static int nvs_set_##name(uint32_t h, const char *key, type v)                      \
    { (void)h; (void)key; (void)v; return WA_NVS_CLOSED; }                              \
    static int nvs_get_##name(uint32_t h, const char *key, type *v)                     \
    { (void)h; (void)key; (void)v; return WA_NVS_CLOSED; }
NO_NVS(int8_t, i8)
NO_NVS(uint8_t, u8)
NO_NVS(uint16_t, u16)

static int nvs_set_blob(uint32_t h, const char *key, const void *v, size_t n)
{
    (void)h; (void)key; (void)v; (void)n;
    return WA_NVS_CLOSED;
}

static int nvs_get_blob(uint32_t h, const char *key, void *v, size_t *n)
{
    (void)h; (void)key; (void)v; (void)n;
    return WA_NVS_CLOSED;
}

/* ---- The radio's supply */

static void phy_on(void) { vo_port_phy(true); }
static void phy_off(void) { vo_port_phy(false); }
static void clock_on(void) { vo_port_clock(true); }
static void clock_off(void) { vo_port_clock(false); }
static int country(const char *code) { (void)code; return WA_OK; }

/* ---- Coexistence with Bluetooth: one radio at a time, so nothing to share.
 * These are the answers of ESP-IDF without its coexistence. */

static void coex_condition(uint32_t type, bool dissatisfy) { (void)type; (void)dissatisfy; }
static int coex_request(uint32_t e, uint32_t l, uint32_t d) { (void)e; (void)l; (void)d; return 0; }
static int coex_release(uint32_t e) { (void)e; return 0; }
static int coex_channel(uint8_t a, uint8_t b) { (void)a; (void)b; return 0; }
static int coex_duration(uint32_t e, uint32_t *d) { (void)e; (void)d; return 0; }
static int coex_pti(uint32_t e, uint8_t *p) { (void)e; (void)p; return 0; }
static void coex_bits(uint32_t type, uint32_t status) { (void)type; (void)status; }
static int coex_interval(uint32_t i) { (void)i; return 0; }
static uint32_t coex_none(void) { return 0; }
static uint8_t coex_period(void) { return 0; }
static void *coex_phase(void) { return NULL; }
static int coex_callback(int type, int (*cb)(int)) { (void)type; (void)cb; return 0; }
static int coex_start_callback(int (*cb)(void)) { (void)cb; return 0; }
static int coex_flexible_set(uint8_t p) { (void)p; return 0; }
static uint8_t coex_flexible(void) { return 1; }
static void *coex_phase_at(int i) { (void)i; return NULL; }

wa_osi_t vo_osi = {
    .version = WA_OSI_VERSION,
    .env_is_chip = is_chip,
    .set_intr = set_intr,
    .clear_intr = clear_intr,
    .set_isr = set_isr,
    .ints_on = ints_on,
    .ints_off = ints_off,
    .is_from_isr = is_from_isr,
    .spin_lock_create = spin_lock_create,
    .spin_lock_delete = vk_free,
    .wifi_int_disable = int_disable,
    .wifi_int_restore = int_restore,
    .task_yield_from_isr = nothing,
    .semphr_create = semphr_create,
    .semphr_delete = queue_delete,
    .semphr_take = semphr_take,
    .semphr_give = semphr_give,
    .wifi_thread_semphr_get = thread_semphr,
    .mutex_create = mutex_create,
    .recursive_mutex_create = mutex_create,
    .mutex_delete = mutex_delete,
    .mutex_lock = mutex_lock,
    .mutex_unlock = mutex_unlock,
    .queue_create = queue_create,
    .queue_delete = queue_delete,
    .queue_send = queue_send,
    .queue_send_from_isr = queue_send_from_isr,
    .queue_send_to_back = queue_send,
    .queue_send_to_front = queue_send_front,
    .queue_recv = queue_receive,
    .queue_msg_waiting = queue_waiting,
    .event_group_create = events_create,
    .event_group_delete = events_delete,
    .event_group_set_bits = events_set,
    .event_group_clear_bits = events_clear,
    .event_group_wait_bits = events_wait,
    .task_create_pinned_to_core = task_create_on,
    .task_create = task_create,
    .task_delete = task_delete,
    .task_delay = vk_sleep,
    .task_ms_to_tick = ms_to_tick,
    .task_get_current_task = task_current,
    .task_get_max_priority = priorities,
    .malloc = allocate,
    .free = vk_free,
    .event_post = event_post,
    .get_free_heap_size = vk_heap_free,
    .rand = random_word,
    .dport_stall_start = nothing,
    .dport_stall_end = nothing,
    .pm_sleep_lock_acquire = nothing,
    .pm_sleep_lock_release = nothing,
    .phy_disable = phy_off,
    .phy_enable = phy_on,
    .phy_update_country_info = country,
    .read_mac = read_mac,
    .timer_arm = timer_arm,
    .timer_disarm = timer_stop,
    .timer_done = timer_done,
    .timer_setfn = timer_set,
    .timer_arm_us = timer_arm_us,
    .wifi_reset_mac = vo_port_reset_mac,
    .wifi_clock_enable = clock_on,
    .wifi_clock_disable = clock_off,
    .wifi_rtc_enable_iso = nothing,
    .wifi_rtc_disable_iso = nothing,
    .esp_timer_get_time = time_us,
    .nvs_set_i8 = nvs_set_i8,
    .nvs_get_i8 = nvs_get_i8,
    .nvs_set_u8 = nvs_set_u8,
    .nvs_get_u8 = nvs_get_u8,
    .nvs_set_u16 = nvs_set_u16,
    .nvs_get_u16 = nvs_get_u16,
    .nvs_open = nvs_open,
    .nvs_close = nvs_close,
    .nvs_commit = nvs_commit,
    .nvs_set_blob = nvs_set_blob,
    .nvs_get_blob = nvs_get_blob,
    .nvs_erase_key = nvs_erase,
    .get_random = get_random,
    .get_time = get_time,
    .random = random_long,
    .slowclk_cal_get = vo_port_slow_clock,
    .log_write = log_line,
    .log_writev = log_list,
    .log_timestamp = time_ms,
    .malloc_internal = allocate,
    .realloc_internal = vk_realloc,
    .calloc_internal = vk_calloc,
    .zalloc_internal = zeroed,
    .wifi_malloc = allocate,
    .wifi_realloc = vk_realloc,
    .wifi_calloc = vk_calloc,
    .wifi_zalloc = zeroed,
    .wifi_create_queue = library_queue_create,
    .wifi_delete_queue = library_queue_delete,
    .coex_init = zero,
    .coex_deinit = nothing,
    .coex_enable = zero,
    .coex_disable = nothing,
    .coex_status_get = coex_none,
    .coex_condition_set = coex_condition,
    .coex_wifi_request = coex_request,
    .coex_wifi_release = coex_release,
    .coex_wifi_channel_set = coex_channel,
    .coex_event_duration_get = coex_duration,
    .coex_pti_get = coex_pti,
    .coex_schm_status_bit_clear = coex_bits,
    .coex_schm_status_bit_set = coex_bits,
    .coex_schm_interval_set = coex_interval,
    .coex_schm_interval_get = coex_none,
    .coex_schm_curr_period_get = coex_period,
    .coex_schm_curr_phase_get = coex_phase,
    .coex_schm_process_restart = zero,
    .coex_schm_register_cb = coex_callback,
    .coex_register_start_cb = coex_start_callback,
    .coex_schm_flexible_period_set = coex_flexible_set,
    .coex_schm_flexible_period_get = coex_flexible,
    .coex_schm_get_phase_by_idx = coex_phase_at,
    .magic = WA_OSI_MAGIC,
};
