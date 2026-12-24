/* CPU1, the closed Bluetooth library and the modem for tests of what stands
 * above them on CPU0: vendor/watch.c with the real adapter and rings. The library
 * is the controller written from the specification (hci_model.c). It stops
 * wherever the test says, and refuses a start that finds something of the last
 * one. */
#pragma once
#include "../vendor/watch.h"
#include "../vendor/bluetooth.h"
#include "../vendor/data.h"
#include "../vendor/kernel.h"
#include "../vendor/heap.h"
#include "../vendor/port_s3.h"
#include "../vendor/radio.h"
#include "hci_model.h"
#include "../../../tests/test.h"
#include <string.h>

enum { TAKES = 41 };                    /* ms for a start */

static hci_model_t m;
static uint32_t now = 0xfffffc00;       /* the clock runs over soon */

/* What the test breaks. */
static enum { NOWHERE, AT_START, RUNNING, AT_STOP } hangs;
static enum { STARTS, REFUSES, NO_MEMORY } starts;

static struct {
    bool in_reset, supplied, closing;
    bool spoilt;                        /* the static data of the library: somebody used them */
    uint32_t since;
    unsigned looks, begun;
    uint8_t *lent;                      /* with the rings in front */
    size_t heap;
    uint32_t us;                        /* the ROM's microsecond, in cycles */
} chip = {.in_reset = true, .spoilt = true};

vb_facts_t vb_facts;
vh_ring_t vb_to, vb_from;
vp_fault_t vp_fault;

void esp_rom_set_cpu_ticks_per_us(uint32_t cycles);
void esp_rom_set_cpu_ticks_per_us(uint32_t cycles) { chip.us = cycles; }
void vk_heap_init(void)
{
    CHECK(!chip.spoilt);                /* CPU1 renews them before all else */
    chip.heap = 0;
}
bool vk_heap_add(void *base, size_t size)
{
    CHECK(base == chip.lent + 2 * VB_RING);
    chip.heap = size;
    return true;
}
void *vk_malloc(size_t size) { (void)size; return NULL; }
void vk_free(void *p) { (void)p; }
void vk_init(uint32_t mhz, void *(*take)(size_t), void (*give)(void *))
{
    CHECK_EQ(chip.us, mhz);             /* or every delay of the libraries is too short */
    CHECK(mhz && take == vk_malloc && give == vk_free);
}
vk_task_t *vk_task_start(void (*fn)(void *), const char *name, uint32_t size, void *arg, unsigned priority)
{
    CHECK(fn == vb_task && name && size == 4096 && !arg && priority < 23);
    return starts == NO_MEMORY ? NULL : (vk_task_t *)(void *)chip.lent;
}
void vk_run(void) { CHECK(chip.heap); }
void vb_task(void *unused) { (void)unused; }

size_t vb_open(uint8_t *memory)
{
    CHECK(chip.in_reset && memory);
    chip.lent = memory;
    vh_ring_init(&vb_to, memory, VB_RING);
    vh_ring_init(&vb_from, memory + VB_RING, VB_RING);
    chip.closing = false;
    vb_facts = (vb_facts_t){.state = VB_STARTING};
    return 2 * VB_RING;
}
void vb_kick(void) {}
void vb_close(void) { chip.closing = true; }

void vd_load(void)
{
    CHECK(!chip.in_reset || !chip.supplied);    /* CPU1 at its start, or CPU0 after the end */
    chip.spoilt = false;
}

void vp_start(void (*main)(void))
{
    CHECK(chip.in_reset && !chip.supplied);
    memset(&vp_fault, 0, sizeof vp_fault);
    chip.in_reset = false;
    chip.us = 20;                       /* as the ROM leaves it */
    chip.supplied = chip.spoilt = true;         /* the ROM has its stack there */
    chip.since = now;
    ++chip.begun;
    model_init(&m, &vb_to, &vb_from);
    main();
    chip.spoilt = true;
}
void vp_stop(void) { chip.in_reset = true; }
void vr_cut(void)
{
    CHECK(chip.in_reset);
    memset(chip.lent, 0x5a, 2 * VB_RING + chip.heap);   /* the core writes there until now */
    chip.supplied = false;
}

/* One look of CPU1. */
static void other_cpu(void)
{
    if (chip.in_reset || vp_fault.kind)
        return;
    switch (vb_facts.state) {
    case VB_STARTING:
        vb_facts.step = VB_ENABLE;
        if (hangs == AT_START || now - chip.since < TAKES)
            return;
        if (starts == REFUSES) {
            vb_facts.error = -7;
            vb_facts.state = VB_FAILED;
            return;
        }
        vb_facts.step = VB_RUNS;
        vb_facts.state = VB_ON;
        break;
    case VB_ON:
        if (hangs == RUNNING)
            return;
        model_run(&m);
        if (chip.closing) {
            vb_facts.step = VB_DISABLE;
            vb_facts.state = VB_STOPPING;
        }
        break;
    case VB_STOPPING:
        if (hangs == AT_STOP)
            return;
        vb_facts.step = VB_DONE;
        vb_facts.state = VB_OFF;
        break;
    default:
        break;
    }
}
