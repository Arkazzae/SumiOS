#include "ble_radio.h"
#include "bluetooth.h"
#include "kernel.h"
#include "log.h"
#include "port_s3.h"
#include "power.h"
#include "tell.h"
#include "watch.h"
#include "../clock.h"
#include "../vault.h"
#include "../wifi/system.h"
#include <string.h>

enum {
    ALIGN = 16,
    REPORT_MS = 60000,              /* between two of a link that works */
};
_Static_assert((int)S3_BLE_LOOK == (int)VW_LOOK_MS, "one look for both");

static struct {
    s3_ble_memory_t *m;             /* from a start to its stop, else NULL */
    vh_t *adapter;                  /* at the start of the lent memory */
    uint32_t now, since, starts;
    bool running;
    /* What the log has of the link. */
    uint32_t reported, linked, links, ends, refusals;
    uint16_t interval, latency, timeout;
    uint8_t bonds;
    bool advertising, window, encrypted;
} r;

static void note(vl_step_t step, int32_t a, int32_t b, int32_t c) { vl_add(r.now, VL_BLE | step, a, b, c); }

static void report(void)
{
    const vh_facts_t *f = &r.adapter->facts;
    r.reported = r.now;
    note(VL_PACKETS, (int32_t)f->packets_in, (int32_t)f->packets_out, (int32_t)f->commands);
    note(VL_HEAP, (int32_t)vb_facts.free, (int32_t)vb_facts.least, (int32_t)vb_facts.refused);
    note(VL_STACK, (int32_t)vb_facts.stack, (int32_t)vp_unheard, (int32_t)vb_facts.task);
    vt_across(r.now, VL_BLE);
}

/* What has changed since the last look. */
static void look(void)
{
    const ble_host_t *h = &r.m->host;
    const vh_facts_t *f = &r.adapter->facts;
    if (f->ends != r.ends) {
        r.ends = f->ends;
        r.interval = 0;
        r.encrypted = false;
        note(VL_ENDED, f->end, (int32_t)((r.now - r.linked) / 1000), 0);
        report();
    }
    if (f->links != r.links) {
        r.links = f->links;
        r.linked = r.reported = r.now;
        note(VL_LINKED, (int32_t)f->links, h->link.bond >= 0, 0);
    }
    if (h->advertising != r.advertising || (h->advertising && h->pairing != r.window)) {
        r.advertising = h->advertising;
        r.window = h->pairing;
        if (h->advertising)
            note(VL_ADVERTISES, h->pairing, h->count, 0);
    }
    if (h->refusals != r.refusals) {
        r.refusals = h->refusals;
        note(VL_REFUSED, h->refusal, h->theirs, 0);
    }
    if (h->count != r.bonds) {
        note(VL_BONDS, h->count, r.bonds, 0);
        r.bonds = h->count;
    }
    if (!h->link.up)
        return;
    if (h->link.interval != r.interval || h->link.latency != r.latency || h->link.timeout != r.timeout) {
        r.interval = h->link.interval;
        r.latency = h->link.latency;
        r.timeout = h->link.timeout;
        note(VL_TIMING, r.interval, r.latency, r.timeout);
    }
    if (h->link.encrypted && !r.encrypted)
        note(VL_SECURED, h->link.key_size, h->link.pairing_key, 0);
    r.encrypted = h->link.encrypted;
    if (r.now - r.reported >= REPORT_MS)
        report();
}

/* The controller is off, and what it left behind still tells why. */
static void ended(void)
{
    const vh_facts_t *f = &r.adapter->facts;
    if (vw_facts.reason == VW_FINE) {
        note(VL_OFF, (int32_t)(r.now - r.since), 0, 0);
    } else {
        note(VL_CUT, vw_facts.reason, vw_facts.during, vw_facts.step);
        note(VL_ERROR, vw_facts.error, (int32_t)vw_facts.cuts, 0);
        if (f->reason)
            note(VL_HCI, f->reason, f->opcode, f->status);
        vt_fault(r.now, VL_BLE);
    }
    report();
    vault_wipe(r.adapter, sizeof *r.adapter);
    r.m = NULL;
}

int s3_ble_radio_start(s3_ble_memory_t *m, uint32_t now)
{
    r.now = now;
    if (!r.m) {
        size_t size, head = (sizeof *r.adapter + ALIGN - 1) & ~(size_t)(ALIGN - 1);
        uint8_t *memory = s3_wifi_driver_memory(&size);
        if (!memory)
            return -1;
        uint32_t starts = r.starts + 1;
        memset(&r, 0, sizeof r);
        r.m = m;
        r.adapter = (vh_t *)(void *)memory;
        memset(memory, 0, head);        /* the gap behind it too: the end wipes the rest */
        r.now = r.since = now;
        r.starts = starts;
        r.bonds = m->host.count;
        r.refusals = m->host.refusals;
        note(VL_STARTS, (int32_t)starts, 0, 0);
        vw_start(r.adapter, &m->host, memory + head, size - head, s3_ticks_us, now);
    }
    vw_poll(now);
    if (vw_facts.state == VW_OFF) {
        ended();
        return -1;
    }
    if (vw_facts.state != VW_ON)
        return 0;
    r.running = true;
    m->controller = r.adapter->controller;
    note(VL_RUNS, (int32_t)(now - r.since), 0, 0);
    note(VL_POWER, 4 * r.adapter->facts.power, 4 * VENDOR_BLE_DBM, 0);
    return 1;
}

uint32_t s3_ble_radio_poll(uint32_t now)
{
    if (!r.m)
        return UINT32_MAX;
    r.now = now;
    uint32_t wait = vw_poll(now);
    look();
    return wait;
}

bool s3_ble_radio_told(void) { return r.m && vw_waits(); }

void s3_ble_radio_rest(void)
{
    if (!r.m || vw_facts.state != VW_ON || !r.m->host.link.up)
        return;
    uint32_t ms = r.m->host.link.interval * 5u / 4 + S3_BLE_REST;
    if (ms > S3_BLE_REST_MOST)
        ms = S3_BLE_REST_MOST;
    for (uint32_t from = vk_port_cycles(); vk_port_cycles() - from < ms * 1000 * s3_ticks_us;) {}
}

bool s3_ble_radio_broken(void) { return r.m && r.running && vw_facts.state == VW_OFF; }

static void stopping(void)
{
    if (r.running)
        note(VL_STOPS, vw_facts.state, 0, 0);
    r.running = false;
    r.since = r.now;
}

bool s3_ble_radio_end(uint32_t now)
{
    if (!r.m)
        return true;
    r.now = now;
    if (vw_facts.state == VW_ON) {
        stopping();
        vw_stop(now);
    }
    return vw_facts.state == VW_OFF;
}

void s3_ble_radio_stop(void)
{
    if (!r.m)
        return;
    if (vw_facts.state != VW_OFF) {
        stopping();
        vw_cut();
    }
    ended();
}
