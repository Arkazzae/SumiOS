/* The closed Bluetooth library's table of functions (vendor/ble_osi.c), used
 * the way the library uses it: through the table alone, from tasks and
 * interrupts. Below it is the real kernel. */
#include "vendor_host.h"
#include "../vendor/ble_osi.h"
#include "../vendor/heap.h"
#include "../vendor/osi.h"
#include "../../../tests/test.h"
#include <string.h>

static uint8_t memory[60000];
static char trace[128];
static unsigned traced;
static const ba_osi_t *const o = &vb_osi;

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

/* ---- The chip: which lines are on, what comes on them, who hears it */

static uint32_t enabled, source_of[32];
static struct {
    void (*fn)(void *);
    void *arg;
} handler[32];
static uint32_t delayed;

bool vo_port_route(uint32_t source, uint32_t number)
{
    if (number >= 19 || source > 98)
        return false;
    CHECK(!(enabled >> number & 1));    /* never open while it still leads elsewhere */
    source_of[number] = source;
    return true;
}

bool vo_port_handler(uint32_t number, void (*fn)(void *), void *arg)
{
    CHECK(!(enabled >> number & 1));    /* nor without its handler */
    handler[number].fn = fn;
    handler[number].arg = arg;
    return true;
}

void vo_port_interrupts(uint32_t on, uint32_t off) { enabled = (enabled | on) & ~off; }
uint32_t vo_port_random(void) { return 0x80000001; }
void vo_port_mac(uint8_t mac[6]) { memcpy(mac, "\x02\0\0\0\0\xff", 6); }
void esp_rom_delay_us(uint32_t us);
void esp_rom_delay_us(uint32_t us) { delayed += us; }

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
    memset(&vb_osi_facts, 0, sizeof vb_osi_facts);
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

/* No hole in the table but those of ESP-IDF's own. */
static void complete(void)
{
    static const size_t holes[] = {
        offsetof(ba_osi_t, interrupt_handler_set), offsetof(ba_osi_t, software_interrupt),
        offsetof(ba_osi_t, sleep_exit_1), offsetof(ba_osi_t, sleep_exit_2), offsetof(ba_osi_t, coex_dynamic_priority),
    };
    unsigned empty = 0;
    for (size_t at = offsetof(ba_osi_t, interrupt_alloc); at < sizeof(ba_osi_t); at += sizeof(void *)) {
        void *fn;
        memcpy(&fn, (const uint8_t *)o + at, sizeof fn);
        bool hole = false;
        for (unsigned i = 0; i < 5; ++i)
            hole |= holes[i] == at;
        CHECK(!fn == hole);
        empty += !fn;
    }
    CHECK_EQ(empty, 5);
    CHECK_EQ(o->magic, 0xfadebead);
    CHECK_EQ(o->version, 0x0001000b);
}

static void *sem, *lock, *queue, *task;

static void takes(void *name)
{
    CHECK_EQ(o->semphr_take(sem, UINT32_MAX), 1);
    mark(*(const char *)name);
}

static void gives_inside(void *s)
{
    int32_t woken = 5;
    CHECK(o->is_in_isr());
    CHECK_EQ(o->semphr_give_from_isr(s, &woken), 1);
    CHECK_EQ(woken, 0);                 /* the switch comes by itself */
    CHECK_EQ(o->semphr_give_from_isr(s, NULL), 1);
    o->task_yield_from_isr();
    mark('i');
}

static void semaphores(void)
{
    CHECK(!o->semphr_create(0, 0));
    CHECK(!o->semphr_create(1, 2));
    sem = o->semphr_create(2, 1);
    CHECK_EQ(o->semphr_take(sem, 0), 1);
    CHECK_EQ(o->semphr_take(sem, 0), 0);
    int64_t t = o->time_us();
    CHECK_EQ(o->semphr_take(sem, 30), 0);
    CHECK_EQ(o->time_us() - t, 30000);  /* ms, as ESP-IDF's function makes of it */
    CHECK_EQ(o->semphr_give(sem), 1);
    CHECK_EQ(o->semphr_give(sem), 1);
    CHECK_EQ(o->semphr_give(sem), 0);
    CHECK_EQ(o->semphr_take_from_isr(sem, NULL), 1);
    int32_t woken = 5;
    CHECK_EQ(o->semphr_take_from_isr(sem, &woken), 1);
    CHECK_EQ(woken, 0);
    CHECK_EQ(o->semphr_take_from_isr(sem, NULL), 0);
    CHECK_EQ(o->task_create(takes, "a", 2048, "a", 12, &task, 1), 1);
    CHECK(task);
    CHECK_EQ(o->task_create(takes, "b", 2048, "b", 13, NULL, 0), 1);
    vendor_host_raise(gives_inside, sem);
    TRACE("iba");
    o->semphr_delete(sem);
    o->semphr_delete(NULL);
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
    lock = o->mutex_create();
    CHECK_EQ(o->mutex_lock(lock), 1);
    o->task_create(locked, "m", 2048, NULL, 12, &task, 1);
    TRACE("");
    CHECK_EQ(o->mutex_unlock(lock), 1);
    TRACE("m");
    o->mutex_lock(lock);
    o->mutex_delete(lock);
    CHECK(!vk_task_self()->held);
    o->mutex_delete(NULL);
}

static void moves_inside(void *q)
{
    uint8_t item[12] = "from inside";
    CHECK_EQ(o->queue_send_from_isr(q, item, NULL), 1);
    int32_t woken = 5;
    CHECK_EQ(o->queue_send_from_isr(q, item, &woken), 1);
    CHECK_EQ(woken, 0);
    CHECK_EQ(o->queue_send_from_isr(q, item, NULL), 0);
    memset(item, 0, sizeof item);
    woken = 5;
    CHECK_EQ(o->queue_recv_from_isr(q, item, &woken), 1);
    CHECK_EQ(woken, 0);
    CHECK(!strcmp((char *)item, "from inside"));
}

static void waits(void *unused)
{
    (void)unused;
    uint8_t item[12];
    CHECK_EQ(o->queue_recv(queue, item, UINT32_MAX), 0);
    mark('w');
}

static void queues(void)
{
    uint8_t item[12] = "from a task";
    CHECK(!o->queue_create(0, 8));
    CHECK(!o->queue_create(1 << 20, 1 << 20));
    CHECK(!o->queue_create(0x10000001, 16));    /* 32 bits of it would be enough */
    CHECK(!o->queue_create(1000, 1000));
    queue = o->queue_create(2, sizeof item);
    int64_t t = o->time_us();
    CHECK_EQ(o->queue_recv(queue, item, 7), 0);
    CHECK_EQ(o->time_us() - t, 7000);
    vendor_host_raise(moves_inside, queue);
    CHECK_EQ(o->queue_send(queue, item, 0), 1);
    CHECK_EQ(o->queue_send(queue, item, 3), 0);
    CHECK_EQ(o->queue_recv(queue, item, UINT32_MAX), 1);
    CHECK(!strcmp((char *)item, "from inside"));
    CHECK_EQ(o->queue_recv(queue, item, 0), 1);
    CHECK(!strcmp((char *)item, "from a task"));
    CHECK_EQ(o->task_create(waits, "w", 2048, NULL, 12, NULL, 1), 1);
    TRACE("");
    o->queue_delete(queue);             /* whoever waits there goes on, with nothing */
    TRACE("w");
    o->queue_delete(NULL);
}

static void lives(void *unused)
{
    (void)unused;
    CHECK(task && task == vk_task_self());      /* written before it runs */
    mark('l');
    o->task_delete(NULL);
    mark('x');
}

static void sleeps(void *unused)
{
    (void)unused;
    vk_sleep(VK_FOREVER);
    mark('x');
}

static void tasks(void)
{
    task = NULL;
    CHECK_EQ(o->task_create(lives, "l", 3072, NULL, 23, &task, 0), 1);
    TRACE("l");
    CHECK_EQ(o->task_create(sleeps, "s", 3072, NULL, 23, &task, 1), 1);
    o->task_delete(task);
    CHECK_EQ(o->task_create(lives, "l", 500000, NULL, 23, &task, 1), 0);
    CHECK_EQ(o->task_create(lives, "l", 3072, NULL, 25, &task, 1), 0);
    TRACE("");
}

static void critical(void)
{
    CHECK(!o->is_in_isr());
    o->interrupts_off();
    o->interrupts_off();
    CHECK(vendor_host_masked() && o->is_in_isr());
    o->interrupts_back();
    CHECK(vendor_host_masked());
    o->interrupts_back();
    CHECK(!vendor_host_masked() && !o->is_in_isr());
}

static void came(void *c) { mark(*(char *)c); }

static void ring(unsigned source)
{
    for (unsigned i = 0; i < 32; ++i)
        if (enabled >> i & 1 && source_of[i] == source)
            handler[i].fn(handler[i].arg);
}

static void interrupts(void)
{
    void *core = NULL, *band = NULL, *none = NULL;
    CHECK_EQ(o->interrupt_alloc(1, 8, came, "c", &core), 0);
    CHECK_EQ(o->interrupt_alloc(0, 5, came, "b", &band), 0);
    CHECK(core && band && core != band);
    ring(8);
    ring(5);
    TRACE("cb");
    CHECK_EQ(o->interrupt_disable(core), 0);
    ring(8);
    ring(5);
    TRACE("b");
    CHECK_EQ(o->interrupt_enable(core), 0);
    ring(8);
    TRACE("c");
    CHECK_EQ(vb_osi_facts.interrupts, 0);
    CHECK(o->interrupt_alloc(1, 7, came, "n", &none) != 0);     /* no third */
    CHECK(!none);
    CHECK_EQ(vb_osi_facts.interrupts, 1);
    CHECK_EQ(o->interrupt_free(core), 0);
    ring(8);
    CHECK(o->interrupt_alloc(1, -1, came, "n", &none) != 0);    /* the source of a software interrupt */
    CHECK(o->interrupt_alloc(1, 99, came, "n", &none) != 0);
    CHECK_EQ(vb_osi_facts.interrupts, 3);
    CHECK_EQ(o->interrupt_alloc(1, 9, came, "d", NULL), 0);
    ring(9);
    ring(5);
    TRACE("db");
    /* A start that failed half way. */
    vb_osi_clear();
    CHECK_EQ(enabled, 0);
    CHECK_EQ(o->interrupt_alloc(1, 8, came, "c", &core) | o->interrupt_alloc(1, 5, came, "b", &band), 0);
    vb_osi_clear();
    vb_osi_clear();
    TRACE("");
}

static void the_rest(void)
{
    uint8_t mac[6];
    CHECK_EQ(o->read_mac(mac), 0);
    CHECK(!memcmp(mac, "\x02\0\0\0\0\x01", 6));         /* only the last byte counts up */
    o->srand(1);
    CHECK_EQ((uint32_t)o->rand(), 0x80000001);
    CHECK_EQ(o->half_us_to_cycles(625), 312);
    CHECK_EQ(o->cycles_to_half_us(312, NULL), 624);
    int32_t slots = 100;
    CHECK(!o->sleep_check(&slots));
    o->delay_us(3);
    CHECK_EQ(delayed, 3);
    CHECK_EQ(vb_osi_facts.asleep, 0);
    o->sleep_enter_1(1);
    o->sleep_enter_2();
    o->sleep_exit_3();
    o->power_down();
    o->power_up();
    o->backup_copy(0, 0, 0, true);
    CHECK_EQ(vb_osi_facts.asleep, 6);
    o->coex_wifi_sleep(true);
    o->coex_bits_set(0, 1);
    o->coex_bits_clear(0, 1);
    CHECK_EQ(o->coex_callback(NULL) | (int)o->coex_interval() | o->coex_period(), 0);
    CHECK(!o->coex_phase() && !o->wakeup_request());
    o->wakeup_request_end();
    o->table_ready();
    o->task_yield();
    CHECK_EQ(vb_osi_facts.failed, 0);
    o->failed();
    CHECK_EQ(vb_osi_facts.failed, 1);
    CHECK(vb_osi_facts.failed_at);
}

/* Every kind of memory has the one limit, and nothing is lost at it. */
static void limits(void)
{
    void *a = o->malloc(20000), *b = o->malloc_internal(10000), *c = o->malloc_retention(5000);
    CHECK(a && b && c && !((uintptr_t)a & 3));
    CHECK(!o->malloc(30000) && !o->malloc_internal(30000) && !o->malloc_retention(30000));
    void *rest[2000];
    unsigned n = 0;
    while (n < 2000 && (rest[n] = o->malloc(12)))
        ++n;
    CHECK(n > 0 && n < 2000);
    CHECK(!o->semphr_create(1, 0) && !o->mutex_create() && !o->queue_create(2, 8));
    CHECK_EQ(o->task_create(lives, "l", 2048, NULL, 12, &task, 1), 0);
    while (n)
        o->free(rest[--n]);
    o->free(a);
    o->free(b);
    o->free(c);
    o->free(NULL);
}

int main(void)
{
    run(complete);
    run(semaphores);
    run(mutexes);
    run(queues);
    run(tasks);
    run(critical);
    run(interrupts);
    run(the_rest);
    run(limits);
    TEST_END();
}
