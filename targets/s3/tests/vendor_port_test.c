/* Runs in tests/vendor_port.py, a model of CPU1, never on a device. Tasks
 * compute with everything a switch has to keep. The model raises line 0 after
 * any instruction it likes, and each time a higher task spoils every register. */
#include "../vendor/across.h"
#include "../vendor/heap.h"
#include "../vendor/kernel.h"
#include "../vendor/osi.h"
#include "../vendor/port_s3.h"

volatile uint32_t result[8], kept[56], finished, spoiled, spoiling;
vp_shot_t shot;
static vk_task_t *spoils;
static uint32_t memory[8000];
static vk_queue_t ready, items;
static vk_mutex_t mutex;

/* vendor_port_spoil.S */
void vendor_spoil(void);
void vendor_keep(volatile uint32_t out[56]);
uint32_t vendor_loop(uint32_t n);
uint32_t vendor_grows4(uint32_t n), vendor_grows12(uint32_t n);

/* For the model: whether the task that spoils is the one that was interrupted. */
void *__real_vk_switch(void *sp);
void *__wrap_vk_switch(void *sp)
{
    sp = __real_vk_switch(sp);
    spoiling = vk_task_self() == spoils;
    return sp;
}

static void spoiler(void *unused)
{
    (void)unused;
    for (;;) {
        vk_receive(&ready, NULL, VK_FOREVER);
        vendor_spoil();
        ++spoiled;
    }
}

/* Windows: deeper than the 64 registers reach. The compiler would make a loop
 * of it, but for the barrier. */
__attribute__((noinline)) static uint32_t deep(uint32_t n, uint32_t a, uint32_t b, uint32_t c)
{
    if (!n)
        return a ^ b ^ c;
    uint32_t d = a * 31 + n, e = b << (n & 31), f = c ^ d;
    uint32_t below = deep(n - 1, d, e, f);
    __asm__ volatile ("" : "+r"(below) :: "memory");
    return below + d + (e >> 3) - f;
}

/* An interrupt whose own calls go deeper than the registers reach, and that
 * walks past the end of a loop which a task may be in. */
static uint32_t line_wrong;

static void line(void *unused)
{
    (void)unused;
    *(volatile uint32_t *)0x60000000 = 1;       /* the model takes the request back */
    line_wrong |= vendor_loop(0) != 1;
    line_wrong |= deep(10, 1, 2, 3) != result[7];
    vk_send(&ready, NULL, VK_BACK, 0);
}

/* MOVSP: a stack that grows by what the caller says, when no caller is left in
 * the registers. The compiler knows only one kind of call, a library written
 * in assembly may have the other two. */
__attribute__((noinline)) uint32_t vendor_grows(uint32_t n)
{
    uint32_t sum = deep(8, n, 1, 2);
    volatile uint8_t *p = __builtin_alloca(n);
    for (uint32_t i = 0; i < n; ++i)
        p[i] = (uint8_t)(i * 7);
    sum ^= deep(3, n, 5, 7);
    for (uint32_t i = 0; i < n; ++i)
        sum = sum * 33 + p[i];
    return sum;
}

/* The FPU, SAR and the zero-overhead loop. */
__attribute__((noinline)) static uint32_t mixes(const float *in, unsigned n)
{
    float a = 1, b = 2, c = 3, d = 4;
    uint64_t s = 0x123456789abcdef0u;
    for (unsigned i = 0; i < n; ++i) {
        a = a * in[i] + b;
        b = b + c * in[n - 1 - i];
        c = c - d;
        d = d * 0.5f + a;
        s = s >> (i & 63) | s << ((64 - (i & 63)) & 63);
        s += (uint32_t)(int32_t)a;
    }
    union { float f; uint32_t u; } x = {a + b}, y = {c + d};
    return x.u ^ y.u ^ (uint32_t)s ^ (uint32_t)(s >> 32);
}

static const float IN[8] = {0.5f, 1.25f, -0.75f, 2.0f, 0.125f, -1.5f, 1.0f, 0.25f};

static void consumer(void *unused)
{
    (void)unused;
    uint32_t sum = 0, item;
    for (unsigned i = 0; i < 6; ++i) {
        vk_receive(&items, &item, VK_FOREVER);
        vk_lock(&mutex, VK_FOREVER);
        sum = sum * 31 + deep(5, item, i, 1);
        vk_unlock(&mutex);
    }
    result[3] = sum;
    vk_send(&ready, NULL, VK_BACK, 0);  /* once more, as this task ends */
}

static void worker(void *unused)
{
    (void)unused;
    result[7] = deep(10, 1, 2, 3);
    vo_port_handler(0, line, NULL);
    vo_port_route(0, 0);
    vo_port_interrupts(1, 0);
    vendor_keep(kept);
    result[0] = deep(14, 1, 2, 3);
    result[1] = (vendor_grows(40) * 31 + vendor_grows4(24)) * 31 + vendor_grows12(56);
    result[2] = mixes(IN, 8);
    line_wrong |= vendor_loop(30) != 30;
    vk_task_start(consumer, "consumer", 2048, NULL, 5);
    for (uint32_t i = 0; i < 6; ++i) {
        uint32_t item = i * 1000;
        vk_lock(&mutex, VK_FOREVER);
        vk_send(&items, &item, VK_BACK, VK_FOREVER);
        vx_bus_enter();                 /* CPU0 may have it, and ask meanwhile */
        result[4] += deep(2, i, i, i);
        vx_bus_leave();
        vk_unlock(&mutex);
    }
    for (uint32_t i = 0; i < 60; ++i) {
        vx_bus_enter();
        line_wrong |= deep(1, i, i, i) != deep(1, i, i, i);
        vx_bus_leave();
    }
    vk_yield();
    uint64_t t = vk_now();
    vk_sleep(2);
    result[5] = vk_now() - t >= 2000;
    vo_port_interrupts(0, 1);
    vk_sleep(1);
    result[6] = vk_heap_check();
    vk_facts_t f;
    vk_facts(&f);
    result[7] = f.misused + (f.broken != NULL) + line_wrong;
    finished = 1;
    for (;;)
        vk_sleep(1000);
}

static uint32_t room[2];

void vendor_test_main(void)
{
    vk_heap_init();
    vk_heap_add(memory, sizeof memory);
    vk_init(80, vk_malloc, vk_free);
    vk_queue_init(&ready, NULL, 0, 1, 0);
    vk_queue_init(&items, room, sizeof room[0], 2, 0);
    vk_mutex_init(&mutex);
    spoils = vk_task_start(spoiler, "spoiler", 2048, NULL, 20);
    vk_task_start(worker, "worker", 4096, NULL, 5);
    vk_run();
}

void vendor_test_start(void) { vp_start(vendor_test_main); }
