#include "watch.h"
#include "bluetooth.h"
#include "data.h"
#include "heap.h"
#include "kernel.h"
#include "port_s3.h"
#include "radio.h"
#include <string.h>

void esp_rom_set_cpu_ticks_per_us(uint32_t cycles);

vw_facts_t vw_facts;
void (*vw_last_look)(void);
static struct {
    vh_t *adapter;
    ble_host_t *host;
    uint8_t *memory;
    size_t size, taken;         /* and what of it vb_open() took */
    uint32_t mhz, since;
} s;

/* On CPU1. */
static void island(void)
{
    vd_load();                  /* not earlier: the ROM's start of CPU1 had its stack there */
    esp_rom_set_cpu_ticks_per_us(s.mhz);        /* the libraries wait by the ROM's scale */
    vk_heap_init();
    vk_heap_add(s.memory + s.taken, s.size - s.taken);
    vk_init(s.mhz, vk_malloc, vk_free);
    if (!vk_task_start(vb_task, "bluetooth", 4096, NULL, 2)) {
        vb_facts.error = VB_NO_HEAP;
        vb_facts.state = VB_FAILED;
    }
    vk_run();
}

static void end(vw_reason_t why)
{
    vw_facts.reason = (uint8_t)why;
    vw_facts.during = vw_facts.state;
    vw_facts.step = vb_facts.step;
    vw_facts.error = vb_facts.error;
    vw_facts.cuts += why != VW_FINE;
    if (vw_last_look)
        vw_last_look();
    vp_stop();
    vr_cut();                   /* the core writes into the memory until then */
    vh_end(s.adapter);
    memset(s.memory, 0, s.size);
    vd_load();
    vw_facts.state = VW_OFF;
}

void vw_start(vh_t *adapter, ble_host_t *host, void *memory, size_t size, uint32_t cycles_per_us, uint32_t now)
{
    if (vw_facts.state != VW_OFF)
        return;
    vh_end(adapter);
    s.adapter = adapter;
    s.host = host;
    s.memory = memory;
    s.size = size;
    s.mhz = cycles_per_us;
    s.since = now;
    vw_facts.state = VW_STARTING;
    s.taken = vb_open(memory);
    vp_start(island);
}

void vw_stop(uint32_t now)
{
    if (vw_facts.state != VW_STARTING && vw_facts.state != VW_ON)
        return;
    vw_facts.state = VW_STOPPING;
    s.since = now;
    vb_close();
}

void vw_cut(void)
{
    if (vw_facts.state != VW_OFF)
        end(VW_FINE);
}

/* The adapter has limits of its own, and they count from here. */
static uint32_t talk(uint32_t now)
{
    if (s.adapter->facts.state == VH_OFF)
        vh_start(s.adapter, s.host, &vb_to, &vb_from, vb_kick, now);
    uint32_t wait = vh_poll(s.adapter, now);
    if (s.adapter->facts.state == VH_BROKEN)
        end(VW_BROKEN);
    else if (s.adapter->facts.state == VH_READY)
        vw_facts.state = VW_ON;
    return wait;
}

bool vw_waits(void)
{
    return vw_facts.state != VW_OFF && (vp_fault.kind || vh_waiting(&vb_from));
}

uint32_t vw_poll(uint32_t now)
{
    uint32_t wait = VW_LOOK_MS;
    if (vw_facts.state == VW_OFF)
        return UINT32_MAX;
    if (vp_fault.kind) {
        end(VW_FAULT);
    } else if (vb_facts.state == VB_FAILED) {
        end(VW_FAILED);
    } else if (vw_facts.state == VW_STOPPING ? vb_facts.state == VB_OFF : vb_facts.state == VB_ON) {
        if (vw_facts.state == VW_STOPPING)
            end(VW_FINE);
        else
            wait = talk(now);
    } else if (now - s.since > VW_LIMIT_MS) {
        end(VW_LATE);
    }
    if (vw_facts.state == VW_OFF)
        return UINT32_MAX;
    return wait < VW_LOOK_MS ? wait : VW_LOOK_MS;
}
