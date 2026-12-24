/* The closed Wi-Fi library's table of functions (vendor/osi.c), used the way
 * the library uses it: through the table alone, from tasks and interrupts. */
#include "vendor_host.h"
#include "../vendor/heap.h"
#include "../vendor/osi.h"
#include "../../../tests/test.h"
#include <string.h>

static uint8_t memory[120000];
static char trace[128];
static unsigned traced;
static wa_osi_t *const o = &vo_osi;

static void mark(char c)
{
    if (traced < sizeof trace - 1)
        trace[traced++] = c;
    trace[traced] = 0;
}

#define TRACE(want)                                                     \
    do {                                                                \
        if (strcmp(trace, want))                                        \
            printf("%s:%d: %s, want %s\n", __FILE__, __LINE__, trace, want), ++test_failures; \
        traced = 0;                                                     \
        trace[0] = 0;                                                   \
    } while (0)

/* ---- The chip */

static uint32_t enabled, routed, numbers = 7;
static bool phy, supplied;
static unsigned resets;
static uint32_t word = 0x04030201;

bool vo_port_route(uint32_t source, uint32_t number)
{
    if (!(numbers >> number & 1))
        return false;
    routed = source << 8 | number;
    return true;
}

static void (*handler)(void *);
static void *handler_arg;
bool vo_port_handler(uint32_t number, void (*fn)(void *), void *arg)
{
    if (!(numbers >> number & 1))
        return false;
    handler = fn;
    handler_arg = arg;
    return true;
}

void vo_port_interrupts(uint32_t on, uint32_t off) { enabled = (enabled | on) & ~off; }
uint32_t vo_port_random(void) { return word; }
uint32_t vo_port_slow_clock(void) { return 30118; }
void vo_port_mac(uint8_t mac[6]) { memcpy(mac, "\x02\0\0\0\0\x10", 6); }
void vo_port_phy(bool on) { phy = on; }
void vo_port_clock(bool on) { supplied = on; }
void vo_port_reset_mac(void) { ++resets; }

/* ---- One task that runs a test */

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
    CHECK(vk_heap_check());
    vendor_host_end();
}

static void run(void (*test)(void))
{
    vendor_host_start(1000);
    vk_heap_init();
    CHECK(vk_heap_add(memory, sizeof memory));
    vk_init(VENDOR_MHZ, vk_malloc, vk_free);
    memset(&vo_facts, 0, sizeof vo_facts);
    subject = test;
    traced = 0;
    trace[0] = 0;
    CHECK(vk_task_start(main_task, "test", 4096, NULL, 10));
    vendor_host_run();
    vk_facts_t f;
    vk_facts(&f);
    CHECK_EQ(f.misused, 0);
    CHECK(!vendor_host_masked());
}

/* ---- Tests */

static void complete(void)
{
    /* No hole in the table: the library calls what it finds. */
    const uint8_t *p = (const uint8_t *)&vo_osi + offsetof(wa_osi_t, env_is_chip);
    const uint8_t *end = (const uint8_t *)&vo_osi + offsetof(wa_osi_t, magic);
    for (; p < end; p += sizeof(void *)) {
        void *fn;
        memcpy(&fn, p, sizeof fn);
        CHECK(fn);
    }
    CHECK_EQ(o->version, 9);
    CHECK_EQ(o->magic, (int32_t)0xdeadbeaf);
    CHECK(o->env_is_chip());
    CHECK_EQ(o->task_ms_to_tick(250), 250);
    CHECK_EQ(o->task_get_max_priority(), 25);
    CHECK_EQ(o->coex_schm_flexible_period_get(), 1);
    CHECK_EQ(o->coex_init() | o->coex_enable() | o->coex_wifi_request(1, 2, 3), 0);
    CHECK_EQ(o->slowclk_cal_get(), 30118);
}

static void *sem, *lock, *queue, *group;

static void takes(void *name)
{
    CHECK_EQ(o->semphr_take(sem, UINT32_MAX), 1);
    mark(*(const char *)name);
}

static void gives_inside(void *s) { CHECK_EQ(o->semphr_give(s), 1); }

static void semaphores(void)
{
    CHECK(!o->semphr_create(0, 0));
    CHECK(!o->semphr_create(1, 2));
    sem = o->semphr_create(2, 1);
    CHECK(sem);
    CHECK_EQ(o->semphr_take(sem, 0), 1);
    CHECK_EQ(o->semphr_take(sem, 0), 0);
    int64_t t = o->esp_timer_get_time();
    CHECK_EQ(o->semphr_take(sem, 30), 0);
    CHECK_EQ(o->esp_timer_get_time() - t, 30000);
    CHECK_EQ(o->semphr_give(sem), 1);
    CHECK_EQ(o->semphr_give(sem), 1);
    CHECK_EQ(o->semphr_give(sem), 0);
    o->semphr_take(sem, 0);
    o->semphr_take(sem, 0);
    void *task = NULL;
    CHECK_EQ(o->task_create(takes, "a", 2048, "a", 12, &task), 1);
    CHECK(task);
    CHECK_EQ(o->task_create(takes, "b", 2048, "b", 13, NULL), 1);
    vendor_host_raise(gives_inside, sem);
    TRACE("b");
    o->semphr_give(sem);
    TRACE("a");
    o->semphr_delete(sem);
    o->semphr_delete(NULL);
}

/* The handle is there when the new task takes over at once. */
static void *handle;
static void looks(void *unused)
{
    (void)unused;
    CHECK(handle && handle == o->task_get_current_task());
    mark('l');
    void *mine = o->wifi_thread_semphr_get();
    CHECK(mine && mine == o->wifi_thread_semphr_get());
    CHECK_EQ(o->semphr_take(mine, 0), 0);
    CHECK_EQ(o->semphr_give(mine), 1);
    CHECK_EQ(o->semphr_give(mine), 0);
    CHECK_EQ(o->semphr_take(mine, 0), 1);
    sem = mine;
    o->task_delay(5);
    mark('d');
    o->task_delete(NULL);
    mark('x');
}

static void tasks(void)
{
    handle = NULL;
    CHECK_EQ(o->task_create_pinned_to_core(looks, "l", 3072, NULL, 23, &handle, 0), 1);
    TRACE("l");
    CHECK(sem != o->wifi_thread_semphr_get());
    o->task_delay(6);
    TRACE("d");
    CHECK_EQ(o->task_create(looks, "l", 500000, NULL, 23, &handle), 0);
    CHECK_EQ(o->task_create(looks, "l", 3072, NULL, 25, &handle), 0);
    TRACE("");
}

static void locked(void *unused)
{
    (void)unused;
    CHECK_EQ(o->mutex_lock(lock), 1);
    mark('m');
    CHECK_EQ(o->mutex_unlock(lock), 1);
}

static void mutexes(void)
{
    for (int kind = 0; kind < 2; ++kind) {
        lock = kind ? o->recursive_mutex_create() : o->mutex_create();
        CHECK_EQ(o->mutex_lock(lock), 1);
        CHECK_EQ(o->mutex_lock(lock), 1);
        o->task_create(locked, "m", 2048, NULL, 12, &handle);
        CHECK_EQ(o->mutex_unlock(lock), 1);
        TRACE("");
        CHECK_EQ(o->mutex_unlock(lock), 1);
        TRACE("m");
        o->mutex_delete(lock);
    }
    lock = o->mutex_create();
    o->mutex_lock(lock);
    o->mutex_delete(lock);      /* still ours: the kernel must forget it */
    CHECK(!vk_task_self()->held);
    o->mutex_delete(NULL);
}

static void sends_inside(void *q)
{
    uint64_t v = 0x1122334455667788;
    int32_t woken = 5;
    CHECK(o->is_from_isr());
    CHECK_EQ(o->queue_send_from_isr(q, &v, &woken), 1);
    CHECK_EQ(woken, 0);
    CHECK_EQ(o->queue_send_from_isr(q, &v, NULL), 1);
    CHECK_EQ(o->queue_send_from_isr(q, &v, NULL), 0);
}

static void queues(void)
{
    uint64_t v;
    CHECK(!o->queue_create(0, 8));
    CHECK(!o->queue_create(1 << 20, 1 << 20));
    CHECK(!o->queue_create(1000, 1000));        /* no memory */
    queue = o->queue_create(2, sizeof v);
    CHECK_EQ(o->queue_recv(queue, &v, 0), 0);
    CHECK(!o->is_from_isr());
    vendor_host_raise(sends_inside, queue);
    CHECK_EQ(o->queue_msg_waiting(queue), 2);
    CHECK_EQ(o->queue_send(queue, &v, 3), 0);
    CHECK_EQ(o->queue_recv(queue, &v, UINT32_MAX), 1);
    CHECK(v == 0x1122334455667788);
    v = 7;
    CHECK_EQ(o->queue_send_to_front(queue, &v, 0), 1);
    CHECK_EQ(o->queue_recv(queue, &v, 0), 1);
    CHECK_EQ(v, 7);
    v = 8;
    CHECK_EQ(o->queue_send_to_back(queue, &v, 0), 1);
    o->queue_recv(queue, &v, 0);
    CHECK_EQ(o->queue_recv(queue, &v, 0), 1);
    CHECK_EQ(v, 8);
    o->queue_delete(queue);
    o->queue_delete(NULL);

    void **box = o->wifi_create_queue(4, 8);
    CHECK(box && box[0] && !box[1]);
    CHECK_EQ(o->queue_send(box[0], &v, 0), 1);
    CHECK_EQ(o->queue_msg_waiting(box[0]), 1);
    o->wifi_delete_queue(box);
    CHECK(!o->wifi_create_queue(0, 8) && !o->wifi_create_queue(-1, 8));
    CHECK(!o->wifi_create_queue(1000, 1000));   /* and gives the box back */
    o->wifi_delete_queue(NULL);
}

static void critical(void)
{
    void *mux = o->spin_lock_create();
    CHECK(mux && !o->is_from_isr());
    uint32_t a = o->wifi_int_disable(mux);
    uint32_t b = o->wifi_int_disable(mux);
    CHECK(vendor_host_masked() && o->is_from_isr());
    o->wifi_int_restore(mux, a);
    CHECK(vendor_host_masked());
    o->wifi_int_restore(mux, b);
    CHECK(!vendor_host_masked() && !o->is_from_isr());
    o->spin_lock_delete(mux);

    o->set_intr(0, 5, 1, 1);
    CHECK_EQ(routed, 5 << 8 | 1);
    o->set_isr(1, sends_inside, &word);
    CHECK(handler == sends_inside && handler_arg == &word);
    o->ints_on(3);
    o->ints_off(1);
    CHECK_EQ(enabled, 2);
    CHECK_EQ(vo_facts.interrupts, 0);
    o->set_intr(0, 5, 23, 1);
    o->set_isr(23, sends_inside, &word);
    CHECK_EQ(vo_facts.interrupts, 2);
    o->clear_intr(5, 1);
}

static void waits_for_bits(void *unused)
{
    (void)unused;
    CHECK_EQ(o->event_group_wait_bits(group, 3, 1, 1, UINT32_MAX), 3);
    mark('g');
}

static void event_groups(void)
{
    group = o->event_group_create();
    o->task_create(waits_for_bits, "g", 2048, NULL, 12, &handle);
    CHECK_EQ(o->event_group_set_bits(group, 1), 1);
    TRACE("");
    CHECK_EQ(o->event_group_set_bits(group, 2), 0);
    TRACE("g");
    CHECK_EQ(o->event_group_wait_bits(group, 4, 0, 0, 2), 0);
    o->event_group_set_bits(group, 12);
    CHECK_EQ(o->event_group_clear_bits(group, 8), 12);
    CHECK_EQ(o->event_group_wait_bits(group, 12, 0, 0, 0), 4);
    o->event_group_delete(group);
    o->event_group_delete(NULL);
}

static void tick(void *c)
{
    mark(*(const char *)c);
}

static void timers(void)
{
    vk_timer_t t[2];
    memset(t, 0xff, sizeof t);
    o->timer_setfn(&t[0], tick, "a");
    o->timer_setfn(&t[1], tick, "b");
    o->timer_arm(&t[0], 3, false);
    o->timer_arm_us(&t[1], 1500, true);
    o->task_delay(4);
    TRACE("bab");               /* b at 1.5 and 3.0, and a was armed for that first */
    o->timer_disarm(&t[1]);
    o->task_delay(4);
    TRACE("");
    o->timer_arm(&t[0], 1, true);
    o->timer_done(&t[0]);
    o->timer_arm(&t[0], 1, true);               /* nothing left to call */
    o->task_delay(4);
    TRACE("");
    struct { uint64_t s; long us; } time;
    o->task_delay(2000);
    CHECK_EQ(o->get_time(&time), 0);
    CHECK(time.s == 2 && time.us == 12000);
    CHECK_EQ(o->log_timestamp(), 2012);
}

static int32_t last_id;
static int last_data;
static void event(int32_t id, const void *data, size_t size)
{
    last_id = id;
    if (size == sizeof last_data)
        memcpy(&last_data, data, size);
}

static void the_rest(void)
{
    vo_on_event(NULL);
    CHECK_EQ(o->event_post("WIFI_EVENT", 1, NULL, 0, 0), 0);
    vo_on_event(event);
    CHECK_EQ(o->event_post("WIFI_EVENT", 2, &(int){41}, sizeof(int), UINT32_MAX), 0);
    CHECK_EQ(last_id, 2);
    CHECK_EQ(last_data, 41);
    CHECK_EQ(vo_facts.events, 2);

    uint8_t bytes[8] = {0};
    CHECK_EQ(o->get_random(bytes, 7), 0);
    CHECK(!memcmp(bytes, "\1\2\3\4\1\2\3\0", 8));
    CHECK_EQ(o->rand(), word);
    CHECK_EQ(o->random(), word);
    CHECK_EQ(o->read_mac(bytes, 0), 0);
    CHECK_EQ(bytes[5], 0x10);
    CHECK_EQ(o->read_mac(bytes, 2), 0);
    CHECK_EQ(bytes[5], 0x12);
    CHECK(o->read_mac(bytes, 4) != 0);
    CHECK(o->read_mac(NULL, 0) != 0);

    uint32_t h = 5;
    size_t n = 8;
    int8_t i8;
    CHECK(o->nvs_open("x", 1, &h) != 0);
    CHECK(o->nvs_get_i8(0, "x", &i8) && o->nvs_set_u16(0, "x", 1) && o->nvs_get_blob(0, "x", bytes, &n));
    CHECK(o->nvs_set_blob(0, "x", bytes, 8) && o->nvs_commit(0) && o->nvs_erase_key(0, "x"));

    o->log_write(1, "wifi", "a name %s", "x");
    CHECK_EQ(vo_facts.log_lines, 1);
    o->phy_enable();
    o->wifi_clock_enable();
    CHECK(phy && supplied);
    o->phy_disable();
    o->wifi_clock_disable();
    CHECK(!phy && !supplied);
    o->wifi_reset_mac();
    CHECK_EQ(resets, 1);
    CHECK_EQ(o->phy_update_country_info("01"), 0);
}

/* Every kind of memory has the one limit, and nothing is lost at it. */
static void limits(void)
{
    uint32_t before = o->get_free_heap_size();
    CHECK(before > 100000);
    uint8_t *p = o->wifi_zalloc(64);
    for (int i = 0; i < 64; ++i)
        CHECK_EQ(p[i], 0);
    memset(p, 3, 64);
    p = o->wifi_realloc(p, 5000);
    CHECK(p[63] == 3);
    CHECK(o->get_free_heap_size() < before - 5000);
    CHECK(!o->realloc_internal(p, 200000));     /* the old one stays */
    CHECK(p[63] == 3);
    o->free(p);
    p = o->calloc_internal(3, 5);
    CHECK(p && !p[14]);
    o->free(p);
    CHECK(!o->wifi_calloc(SIZE_MAX / 2, 3));
    CHECK_EQ(o->get_free_heap_size(), before);

    /* Until nothing is left: each refuses, and none half made. */
    enum { N = 40 };
    void *piece[N];
    unsigned n = 0;
    while (n < N && (piece[n] = o->malloc(4000)))
        ++n;
    CHECK(n > 20 && n < N);
    void *rest[400];
    unsigned m = 0;
    while (m < 400 && (rest[m] = o->malloc_internal(12)))
        ++m;
    CHECK(m > 0 && m < 400);
    uint32_t full = used();
    CHECK(!o->semphr_create(1, 0) && !o->mutex_create() && !o->recursive_mutex_create());
    CHECK(!o->queue_create(2, 8) && !o->wifi_create_queue(2, 8) && !o->event_group_create());
    CHECK(!o->spin_lock_create());
    CHECK_EQ(o->task_create(looks, "l", 2048, NULL, 12, &handle), 0);
    o->free(rest[--m]);                         /* room for the box, none for the queue */
    CHECK(!o->wifi_create_queue(2, 8));
    CHECK(used() < full);
    while (m)
        o->free(rest[--m]);
    while (n)
        o->free(piece[--n]);
    CHECK_EQ(o->get_free_heap_size(), before);
    vk_heap_facts_t f;
    vk_heap_facts(&f);
    CHECK(f.refused > 8 && f.damaged == 0);
}

int main(void)
{
    run(complete);
    run(semaphores);
    run(tasks);
    run(mutexes);
    run(queues);
    run(critical);
    run(event_groups);
    run(timers);
    run(the_rest);
    run(limits);
    TEST_END();
}
