/* The chip of wifi_path.h with the closed driver on its second CPU: the kernel,
 * osi.c, station.c, network.c, the supplicant and the model of the library run
 * there, beside the caller, and air.c here. One millisecond of CPU0 is one of
 * CPU1, after it. Checked on the way:
 * - the modem is without supply before the lent memory belongs to somebody else;
 * - the library is started and stopped in order, and finds its static data new;
 * - every received frame is given back once, and nobody writes past a block of
 *   the driver's heap or gives one back twice. */
#include "wifi_path.h"
#include "vendor_host.h"
#include "vendor_model.h"
#include "../vendor/across.h"
#include "../vendor/cut.h"
#include "../vendor/data.h"
#include "../vendor/heap.h"
#include "../vendor/osi.h"
#include "../vendor/port_s3.h"
#include "../vendor/radio.h"
#include "../clock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    MAC_LOW = 0x60007044, MAC_HIGH = 0x60007048,
    ISO = 0x60008094, POWER = 0x60008090, CLOCKS = 0x60026014, BELL = 0x600c0038,
    BELL_SOURCE = 81, AIR = 64, CATCH_UP = 100, /* ms */
};

_Alignas(16) uint8_t s3_wifi_model_memory[90112];
unsigned s3_ticks_us = VENDOR_MHZ;
model_counts_t model_counts;
bool model_jam, model_unsaid;
vp_fault_t vp_fault;
uint32_t vp_unheard;
vx_facts_t vx_facts;

static uint32_t iso, power, clocks, bell;
static struct {
    uint32_t low, high, ms;
    bool runs;                          /* CPU1 is out of its reset */
    bool begins;                        /* it is in the function of vp_start() */
    bool rung, heard;                   /* interrupts that wait for it */
    unsigned channel, wrong;
    struct { void (*fn)(void *); void *arg; uint32_t source; } line[32];
    uint32_t enabled;
    unsigned point, how, after;
    model_frame_t air[AIR];
    unsigned head, count;
    path_counts_t counts;
} chip;

void model_wrong(const char *what)
{
    fprintf(stderr, "vendor_path: %s\n", what);
    exit(1);
}

/* ---- Registers */

uint32_t *path_register(uint32_t address);
uint32_t *path_register(uint32_t address)
{
    switch (address) {
    case ISO: return &iso;
    case POWER: return &power;
    case CLOCKS: return &clocks;
    case BELL: return &bell;
    default: model_wrong("a register that is not in this model");
    }
}

static uint32_t read_fuse(void *context, uint32_t address)
{
    (void)context;
    return address == MAC_LOW ? chip.low : address == MAC_HIGH ? chip.high : 0;
}

s3_radio_port_t path_port(const uint8_t mac[6])
{
    chip.high = (uint32_t)mac[0] << 8 | mac[1];
    chip.low = (uint32_t)mac[2] << 24 | (uint32_t)mac[3] << 16 | (uint32_t)mac[4] << 8 | mac[5];
    return (s3_radio_port_t){.read = read_fuse};
}

/* As the first and last lines of radio.c's have it. */
void vr_supply(bool on)
{
    if (on) {
        power &= ~(1u << 17);
        iso &= ~(1u << 28);
        clocks |= 0x31fcf;
    } else {
        vr_cut();
    }
}

bool model_supplied(void) { return !(power >> 17 & 1) && !(iso >> 28 & 1) && (clocks & 0x31fcf) == 0x31fcf; }

/* ---- CPU1's port */

static void spoil(void);

static uint32_t us;                     /* the ROM's microsecond, in cycles */
void esp_rom_set_cpu_ticks_per_us(uint32_t cycles);
void esp_rom_set_cpu_ticks_per_us(uint32_t cycles) { us = cycles; }

void vp_start(void (*fn)(void))
{
    if (chip.runs)
        model_wrong("CPU1 is started while it runs");
    if (model_supplied())
        model_wrong("a start with the modem on");
    vp_fault = (vp_fault_t){0};
    memset(chip.line, 0, sizeof chip.line);
    chip.enabled = 0;
    bell = 0;
    chip.runs = true;
    chip.rung = chip.heard = false;
    vendor_host_start(vk_port_cycles());
    spoil();
    chip.begins = true;
    us = 20;                            /* as the ROM leaves it */
    fn();
    chip.begins = false;
    if (us != s3_ticks_us)
        model_wrong("the ROM's delays have the wrong length");
}

void vp_stop(void)
{
    vendor_host_off();
    chip.runs = false;
    chip.channel = 0;
}

bool vo_port_route(uint32_t source, uint32_t number)
{
    if (number > 31 || !(VP_LINES >> number & 1))
        model_wrong("an interrupt that CPU1 does not have");
    chip.line[number].source = source;
    return true;
}

bool vo_port_handler(uint32_t number, void (*fn)(void *), void *arg)
{
    chip.line[number].fn = fn;
    chip.line[number].arg = arg;
    return true;
}

void vo_port_interrupts(uint32_t on, uint32_t off) { chip.enabled = (chip.enabled | on) & ~off; }

/* An interrupt that is raised again before CPU1 has taken it is one. */
static void rings(void *unused)
{
    (void)unused;
    chip.rung = false;
    for (unsigned i = 0; i < 32; ++i)
        if (bell && chip.enabled >> i & 1 && chip.line[i].source == BELL_SOURCE)
            chip.line[i].fn(chip.line[i].arg);
}

static void hears(void *unused)
{
    chip.heard = false;
    library_interrupt(unused);
}

/* SplitMix64 (Steele, Lea and Flood, 2014). Never for real keys. */
uint32_t vo_port_random(void)
{
    static uint64_t state = 7;
    uint64_t z = state += 0x9e3779b97f4a7c15u;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9u;
    z = (z ^ z >> 27) * 0x94d049bb133111ebu;
    return (uint32_t)(z ^ z >> 31);
}

void vo_port_mac(uint8_t mac[6])
{
    for (unsigned i = 0; i < 6; ++i)
        mac[i] = (uint8_t)(i < 2 ? chip.high >> (8 - 8 * i) : chip.low >> (40 - 8 * i));
}

uint32_t vo_port_slow_clock(void) { return 1; }
void vo_port_phy(bool on) { (void)on; }
void vo_port_clock(bool on) { (void)on; }
void vo_port_reset_mac(void) {}

/* ---- The heap. vendor/heap.c aligns to 4, which is too little for the
 * pointers of this machine. */

enum { BLOCK_FREE = 0x46524545, BLOCK_USED = 0x55534544, BLOCK = 16, AFTER = 8 };
typedef struct {
    uint32_t size, state, asked, unused;        /* size: of the whole block */
} block_t;
_Static_assert(sizeof(block_t) == BLOCK, "aligned");
static uint8_t *heap, *heap_end;

void vk_heap_init(void)
{
    heap = heap_end = NULL;
    chip.counts.heap = 0;
}

bool vk_heap_add(void *base, size_t size)
{
    if (heap || (uintptr_t)base % BLOCK)
        model_wrong("the driver's memory");
    heap = base;
    heap_end = heap + size / BLOCK * BLOCK;
    *(block_t *)(void *)heap = (block_t){.size = (uint32_t)(heap_end - heap), .state = BLOCK_FREE};
    return true;
}

static block_t *next_block(block_t *b)
{
    uint8_t *p = (uint8_t *)b + b->size;
    if (b->size < BLOCK || p > heap_end || (b->state != BLOCK_FREE && b->state != BLOCK_USED))
        model_wrong("the driver's heap is damaged");
    return p == heap_end ? NULL : (block_t *)(void *)p;
}

void *vk_malloc(size_t size)
{
    size_t want = (size + BLOCK + AFTER + BLOCK - 1) / BLOCK * BLOCK;
    block_t *best = NULL;
    for (block_t *b = (void *)heap; b; b = next_block(b))
        if (b->state == BLOCK_FREE && b->size >= want && (!best || b->size < best->size))
            best = b;
    if (!best)
        return NULL;
    if (best->size > want) {
        *(block_t *)(void *)((uint8_t *)best + want) = (block_t){.size = best->size - (uint32_t)want, .state = BLOCK_FREE};
        best->size = (uint32_t)want;
    }
    best->state = BLOCK_USED;
    best->asked = (uint32_t)size;
    memset(best + 1, 0xa5, best->size - BLOCK);
    chip.counts.heap += best->size;
    if (chip.counts.heap > chip.counts.heap_most)
        chip.counts.heap_most = chip.counts.heap;
    return best + 1;
}

void vk_free(void *p)
{
    if (!p)
        return;
    block_t *b = (block_t *)p - 1;
    if ((uint8_t *)p < heap || (uint8_t *)p >= heap_end || b->state != BLOCK_USED)
        model_wrong("something is given back that is no block of the heap");
    for (uint8_t *q = (uint8_t *)p + b->asked; q < (uint8_t *)b + b->size; ++q)
        if (*q != 0xa5)
            model_wrong("somebody wrote past the end of a block");
    chip.counts.heap -= b->size;
    b->state = BLOCK_FREE;
    memset(p, 0xdd, b->size - BLOCK);
    for (b = (void *)heap; b;) {
        block_t *n = next_block(b);
        if (n && b->state == BLOCK_FREE && n->state == BLOCK_FREE)
            b->size += n->size;
        else
            b = n;
    }
}

void *vk_calloc(size_t n, size_t size)
{
    void *p = vk_malloc(n * size);
    if (p)
        memset(p, 0, n * size);
    return p;
}

void *vk_realloc(void *p, size_t size)
{
    void *q = vk_malloc(size);
    if (p && q) {
        size_t old = ((block_t *)p - 1)->asked;
        memcpy(q, p, old < size ? old : size);
        vk_free(p);
    }
    return q;
}

void vk_heap_facts(vk_heap_facts_t *out)
{
    *out = (vk_heap_facts_t){.size = (uint32_t)(heap_end - heap), .used = chip.counts.heap, .peak = chip.counts.heap_most};
}

uint32_t vk_heap_free(void) { return (uint32_t)(heap_end - heap) - chip.counts.heap; }

/* ---- The static data of vendor_region.h */

#ifdef __clang__
#ifdef __APPLE__
#define EDGE(name, at) extern uint8_t name[] __asm("section$" at)
EDGE(bss_from, "start$__VENDOR$__bss");
EDGE(bss_to, "end$__VENDOR$__bss");
EDGE(data_from, "start$__VENDOR$__data");
EDGE(data_to, "end$__VENDOR$__data");
EDGE(rest_from, "start$__VENDOR_REST$__bss");
EDGE(rest_to, "end$__VENDOR_REST$__bss");
#else
#define bss_from __start_vendor_bss
#define bss_to __stop_vendor_bss
#define data_from __start_vendor_data
#define data_to __stop_vendor_data
#define rest_from __start_vendor_rest
#define rest_to __stop_vendor_rest
extern uint8_t bss_from[], bss_to[], data_from[], data_to[], rest_from[], rest_to[];
#endif
static const bool renews = true;

/* Between the data are places that the address sanitizer watches. */
__attribute__((no_sanitize("address"))) static void renew(bool keep)
{
    static uint8_t *made;
    size_t size = (size_t)(data_to - data_from);
    if (keep) {
        made = malloc(size + 1);
        for (size_t i = 0; i < size; ++i)
            made[i] = ((volatile uint8_t *)data_from)[i];
        return;
    }
    for (size_t i = 0; i < size; ++i)
        ((volatile uint8_t *)data_from)[i] = made[i];
    for (volatile uint8_t *p = bss_from; p < (volatile uint8_t *)bss_to; ++p)
        *p = 0;
}

/* What the ROM does with them while CPU1 starts, or whoever had the memory. */
__attribute__((no_sanitize("address"))) static void spoil(void)
{
    for (volatile uint8_t *p = data_from; p < (volatile uint8_t *)data_to; ++p)
        *p = 0xa5;
    for (volatile uint8_t *p = bss_from; p < (volatile uint8_t *)bss_to; ++p)
        *p = 0xa5;
}

__attribute__((no_sanitize("address"))) static unsigned holds(const uint8_t *from, const uint8_t *to, const uint8_t *bytes, unsigned size)
{
    unsigned n = 0;
    for (const volatile uint8_t *p = from; p + size <= to; ++p) {
        unsigned same = 0;
        while (same < size && p[same] == bytes[same])
            ++same;
        n += same == size;
    }
    return n;
}
/* vendor_region.h and vendor_rest.h */
unsigned path_holds(const uint8_t *bytes, unsigned size)
{
    return holds(bss_from, bss_to, bytes, size) + holds(rest_from, rest_to, bytes, size);
}
#else
static const bool renews = false;
static void renew(bool keep) { (void)keep; }
static void spoil(void) {}
unsigned path_holds(const uint8_t *bytes, unsigned size) { (void)bytes, (void)size; return 0; }
#endif

void vd_load(void)
{
    if (chip.runs && !chip.begins)
        model_wrong("CPU1 runs while its data are renewed");
    renew(false);
}

/* ---- What goes wrong */

bool model_trouble(unsigned point)
{
    if (!chip.how || point != chip.point || (chip.after && chip.after--))
        return false;
    unsigned how = chip.how & 15;
    if (!(chip.how & EVERY_TIME))
        chip.how = GOES_WELL;
    ++chip.counts.troubles;
    if (how == FAILS)
        return true;
    if (how == UNSAID) {
        model_unsaid = true;
        return false;
    }
    if (how == LATE) {
        vk_sleep(50);
        return false;
    }
    if (how == FAULTS) {
        vk_port_mask();
        vp_fault.pc = 0x42001234;
        vp_fault.address = 0x656d6f48;      /* "Home" */
        vp_fault.kind = VP_EXCEPTION;
    }
    for (;;)
        if (how == SLEEPS)
            vk_sleep(1000);
        else
            vendor_host_spend(1000);
}

void path_turn(unsigned knob, unsigned value)
{
    switch (knob) {
    case PATH_POINT: chip.point = value; break;
    case PATH_AFTER: chip.after = value; break;
    case PATH_HOW: chip.how = value; break;
    case PATH_JAM: model_jam = value; break;
    default: model_wrong("an unknown knob");
    }
}

/* ---- The air */

void model_tunes(unsigned channel) { chip.channel = channel; }

void model_sends(const uint8_t *frame, size_t size)
{
    if (!model_supplied() || !chip.channel)
        model_wrong("a frame without a radio");
    path_sent(frame, (unsigned)size);
}

const model_frame_t *model_hears(void)
{
    if (!chip.count)
        return NULL;
    --chip.count;
    chip.head = (chip.head + 1) % AIR;
    return &chip.air[(chip.head + AIR - 1) % AIR];
}

uint8_t *model_copy(const uint8_t *frame, unsigned size)
{
    static uint8_t *copy;
    free(copy);
    copy = size ? malloc(size) : NULL;
    if (copy)
        memcpy(copy, frame, size);
    return copy;
}

void path_arrives(const uint8_t *frame, unsigned size, int rssi, unsigned channel)
{
    if (!path_on() || chip.count == AIR || size > sizeof chip.air[0].data)
        return;
    model_frame_t *f = &chip.air[(chip.head + chip.count++) % AIR];
    memcpy(f->data, frame, size);
    f->size = size;
    f->rssi = rssi;
    f->channel = channel;
}

/* ---- For the bridge */

void path_reset(void)
{
    iso = 1u << 28;
    power = 1u << 17;
    renew(true);
    vendor_host_beside();
}

bool path_on(void) { return chip.runs && chip.channel; }
unsigned path_channel(void) { return chip.channel; }

void path_step(uint32_t ms)
{
    uint32_t passed = ms - chip.ms;
    chip.ms = ms;
    if (!chip.runs && model_supplied())
        ++chip.wrong;
    if (!path_on())
        chip.count = 0;
    if (chip.runs && bell && !chip.rung) {
        chip.rung = true;
        vendor_host_at(0, rings, NULL);
    }
    if (chip.count && !chip.heard) {
        chip.heard = true;
        vendor_host_at(0, hears, NULL);
    }
    vendor_host_pass((passed < CATCH_UP ? passed : CATCH_UP) * 1000);
}

path_counts_t path_counts(void)
{
    path_counts_t *c = &chip.counts;
    c->starts = model_counts.starts;
    c->searches = model_counts.searches;
    c->joins = model_counts.joins;
    c->delivered = model_counts.delivered;
    c->freed = model_counts.freed;
    c->no_buffer = model_counts.no_buffer;
    c->taken = model_counts.taken;
    c->full = model_counts.full;
    c->most_held = model_counts.most_held;
    c->runs = chip.runs;
    c->renews = renews;
    return *c;
}

unsigned path_broken(void)
{
    if (chip.wrong)
        fprintf(stderr, "vendor_path: the modem had its supply without CPU1\n");
    return chip.wrong + vendor_host_broken;
}
