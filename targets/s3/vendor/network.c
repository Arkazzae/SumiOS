#include "network.h"
#include "heap.h"
#include "kernel.h"
#include "osi.h"
#include "station.h"
#include <string.h>

#ifndef REG                         /* the tests have their own */
#define REG(address) (*(volatile uint32_t *)(address))
#endif
#define BELL 0x600c0038u                /* SYSTEM_CPU_INTR_FROM_CPU_2 */

/* The library: libnet80211.a, and the last one libpp.a. */
typedef int (*receive_t)(void *data, uint16_t size, void *buffer);
int esp_wifi_internal_reg_rxcb(int interface, receive_t fn);
int esp_wifi_internal_tx(int interface, void *data, uint16_t size);
int esp_wifi_sta_get_rssi(int *rssi);
void esp_wifi_internal_free_rx_buffer(void *buffer);

enum {
    BELL_SOURCE = 81, BELL_LINE = 12,
    STATION = 0,                        /* its interface */
    DWELL = 120,                        /* ms a search listens on each channel */
    LOOK_MS = (DWELL + 100) * 14 + 1000,    /* it takes no longer */
    LEAVE_MS = 1000,                    /* then the link counts as gone */
    TAKEN_MS = 100,                     /* a frame waits so long for the library's buffers */
    HEARD_MS = 5,                       /* between two looks for room in the ring */
    MEASURE_MS = 1000,
    COUNT_MS = 2000,
};

vn_facts_t vn_facts;
vh_ring_t vn_to, vn_from;
uint32_t vn_busy[VN_SLOTS];
static uint8_t *slots;
static vk_queue_t work;
static volatile bool closing;

/* ---- CPU0 */

size_t vn_open(uint8_t *memory)
{
    slots = memory;
    memory += VN_SLOTS * VN_SLOT;
    vh_ring_init(&vn_to, memory, VN_RING);
    vh_ring_init(&vn_from, memory + VN_RING, VN_RING);
    vk_queue_init(&work, NULL, 0, 1, 0);
    memset(vn_busy, 0, sizeof vn_busy);
    closing = false;
    vn_facts = (vn_facts_t){.state = VN_STARTING};
    return VN_SLOTS * VN_SLOT + 2 * VN_RING;
}

uint8_t *vn_slot(unsigned slot) { return slots + slot * VN_SLOT; }
void vn_kick(void) { REG(BELL) = 1; }

void vn_close(void)
{
    closing = true;
    vn_kick();
}

/* ---- From here on CPU1. Some of it runs in the library's task, the rest in
 * vn_task. */

static struct {
    bool open;                  /* received frames may go to CPU0 */
    uint8_t held;               /* and so many are there */
    uint8_t turn;               /* of the link */
    uint8_t look, looking;      /* the search asked for, and the one under way, or 0 */
    bool leave, join;           /* what to do with the link, the last wish alone */
    uint16_t joined, ended;     /* of vs_link, as last told */
    uint64_t since, looked, measured;   /* when leaving and looking began, and the strength was read, us */
    uint64_t counted;           /* and the memory */
    vn_join_t wish;
} n;

static void wipe(void *p, size_t size)
{
    memset(p, 0, size);
    __asm__ volatile ("" :: "r"(p) : "memory");
}

static void wake(void) { vk_send(&work, NULL, VK_BACK, 0); }

static void bell(void *unused)
{
    (void)unused;
    REG(BELL) = 0;
    wake();
}

static bool tell(const void *record, unsigned size)
{
    vk_enter();                 /* one side of a ring is one task at a time */
    bool ok = vh_push(&vn_from, record, size, NULL, 0);
    vk_leave();
    return ok;
}

static uint32_t room(void)
{
    return vn_from.size - (vn_from.head - __atomic_load_n(&vn_from.tail, __ATOMIC_ACQUIRE));
}

/* In the library's task. */
static int came(void *data, uint16_t size, void *buffer)
{
    const vn_frame_t f = {.kind = VN_CAME, .size = size, .data = data, .buffer = buffer};
    vk_enter();
    bool ok = n.open && n.held < VN_HELD && size && size <= VN_FRAME && vh_push(&vn_from, &f, sizeof f, NULL, 0);
    n.held += ok;
    vn_facts.dropped += !ok;
    vk_leave();
    if (!ok)
        esp_wifi_internal_free_rx_buffer(buffer);
    return WA_OK;
}

/* Likewise, so the word of a link stands before its first frame. */
static void told(void)
{
    if (vs_link.joined != n.joined || vs_link.ended != n.ended) {
        vn_link_t l = {.kind = VN_LINK, .turn = n.turn, .up = vs_link.joined != n.joined, .wpa3 = vs_link.wpa3,
                       .only = vs_link.only, .why = vs_link.why, .reason = vs_link.reason, .channel = vs_link.channel};
        n.joined = vs_link.joined;
        n.ended = vs_link.ended;
        memcpy(l.bssid, vs_link.bssid, sizeof l.bssid);
        tell(&l, sizeof l);
    }
    wake();
}

/* ---- What CPU0 asked for */

static void send(const vn_send_t *s)
{
    int error = WA_FAIL;
    if (s->slot >= VN_SLOTS)
        return;
    /* Its buffers empty as the air takes them. */
    for (unsigned ms = 0; vs_link.state == VS_JOINED && ms <= TAKEN_MS && !closing; ms += 2) {
        error = esp_wifi_internal_tx(STATION, vn_slot(s->slot), s->size);
        if (error != WA_NO_MEMORY)
            break;
        vk_sleep(2);
        ++vn_facts.beat;
    }
    vn_facts.unsent += error != WA_OK;
    __atomic_store_n(&vn_busy[s->slot], 0, __ATOMIC_RELEASE);
}

static _Alignas(8) uint8_t packet[VH_PACKET];   /* too large for the task's stack */

static void take(void)
{
    for (unsigned size; (size = vh_pop(&vn_to, packet));) {
        const vn_ask_t *ask = (const void *)packet;
        switch (ask->kind) {
        case VN_SEND:
            send((const void *)packet);
            break;
        case VN_BACK:
            esp_wifi_internal_free_rx_buffer(((const vn_frame_t *)(const void *)packet)->buffer);
            vk_enter();
            --n.held;
            vk_leave();
            break;
        case VN_LOOK:
            n.look = ask->turn;
            break;
        case VN_JOIN:
            memcpy(&n.wish, packet, sizeof n.wish);
            n.join = true;
            n.leave = false;
            break;
        case VN_LEAVE:
            n.join = false;
            n.leave = true;
            wipe(&n.wish, sizeof n.wish);
            break;
        }
        wipe(packet, size);
    }
}

static bool passed(uint64_t since, uint32_t ms) { return vk_now() - since >= ms * 1000ull; }

static void looked(bool whole)
{
    const vn_looked_t l = {.kind = VN_LOOKED, .turn = n.looking, .whole = whole};
    vs_look_stop();
    n.looking = 0;
    tell(&l, sizeof l);
}

/* Hands out what a search has heard. CPU0 empties the ring at its own pace, and
 * may want something else meanwhile. */
static void hand_out(void)
{
    wa_ap_t ap;
    while (vs_next(&ap)) {
        vn_heard_t h = {.kind = VN_HEARD, .turn = n.looking, .channel = ap.channel, .rssi = ap.rssi,
                        .auth = (uint8_t)ap.auth, .pairwise = (uint8_t)ap.pairwise, .group = (uint8_t)ap.group};
        while (h.size < sizeof h.name && ap.ssid[h.size]) {
            h.name[h.size] = ap.ssid[h.size];
            ++h.size;
        }
        memcpy(h.bssid, ap.bssid, sizeof h.bssid);
        memcpy(h.country, ap.country, sizeof h.country);
        while (room() < VN_ROOM + sizeof h && !closing) {
            vk_sleep(HEARD_MS);
            ++vn_facts.beat;
            take();
            if (passed(n.looked, 2 * LOOK_MS)) {
                looked(false);
                return;
            }
        }
        tell(&h, sizeof h);
    }
    looked(true);
}

static void failed(unsigned why)
{
    const vn_link_t l = {.kind = VN_LINK, .turn = n.turn, .why = (uint8_t)why};
    tell(&l, sizeof l);
}

/* The next step towards the last wish. Every event of the library leads back
 * here, so nothing waits. */
static void act(void)
{
    unsigned link = vs_link.state;
    if (link == VS_LEAVING && passed(n.since, LEAVE_MS))
        vs_link.state = link = VS_APART;        /* What it says later has an old turn. */
    if ((n.join || n.leave) && (link == VS_JOINED || link == VS_JOINING)) {
        n.since = vk_now();
        vs_leave();
        link = vs_link.state;
    }
    if (link == VS_APART) {
        n.leave = false;
        if (n.join && n.looking)
            looked(false);              /* it does not join while it looks */
        if (n.join) {
            n.join = false;
            n.turn = n.wish.turn;
            if (!vs_join(n.wish.name, n.wish.size, n.wish.password, n.wish.least, n.wish.channel))
                failed(VS_NO_LUCK);
            wipe(&n.wish, sizeof n.wish);
            link = vs_link.state;
        }
    }
    if (n.looking && (vs_looked() || passed(n.looked, LOOK_MS))) {
        if (vs_looked())
            hand_out();
        else
            looked(false);
    }
    if (n.look && !n.looking && (link == VS_APART || link == VS_JOINED)) {
        n.looking = n.look;
        n.look = 0;
        n.looked = vk_now();
        if (!vs_look(DWELL, true))
            looked(false);
    }
}

/* ---- The task */

static void strength(void)
{
    int rssi;
    if (vs_link.state != VS_JOINED)
        vn_facts.rssi = 0;
    if (vs_link.state != VS_JOINED || (vn_facts.rssi && !passed(n.measured, MEASURE_MS)))
        return;
    n.measured = vk_now();
    if (esp_wifi_sta_get_rssi(&rssi) == WA_OK)
        vn_facts.rssi = (int8_t)(rssi < -127 ? -127 : rssi > -1 ? -1 : rssi);
}

/* The heap and the kernel answer on this CPU only. */
static void count(void)
{
    vk_heap_facts_t h;
    vk_look_t t, fullest = {.free = UINT32_MAX};
    n.counted = vk_now();
    vk_heap_facts(&h);
    for (unsigned i = 0; vk_look(i, &t); ++i)
        if (t.priority && t.free < fullest.free)
            fullest = t;                /* Priority 0 only waits, always as deep. */
    vn_facts.free = h.size - h.used;
    vn_facts.least = h.size - h.peak;
    vn_facts.refused = h.refused;
    vn_facts.stack = fullest.free;
    vn_facts.task = fullest.priority;
}

static void serve(void)
{
    vo_port_handler(BELL_LINE, bell, NULL);
    vo_port_route(BELL_SOURCE, BELL_LINE);
    vo_port_interrupts(1u << BELL_LINE, 0);
    count();
    vn_facts.state = VN_ON;
    while (!closing) {
        take();
        act();
        strength();
        if (passed(n.counted, COUNT_MS))
            count();
        vk_receive(&work, NULL, VN_BEAT_MS);
        ++vn_facts.beat;
    }
    vn_facts.state = VN_STOPPING;
}

/* Says goodbye, and waits for the frames that CPU0 still reads. */
static void part(void)
{
    vk_enter();
    n.open = false;
    vk_leave();
    if (n.looking)
        vs_look_stop();
    if (vs_link.state == VS_JOINED || vs_link.state == VS_JOINING)
        vs_leave();
    vs_settled(VN_GOODBYE_MS);
    for (unsigned ms = 0; n.held && ms < VN_GOODBYE_MS; ms += 10) {
        vk_receive(&work, NULL, 10);
        take();
    }
    esp_wifi_internal_reg_rxcb(STATION, NULL);
    vo_port_interrupts(0, 1u << BELL_LINE);
}

void vn_task(void *unused)
{
    (void)unused;
    memset(&n, 0, sizeof n);
    vs_told = told;
    bool good = vs_start();
    if (good) {
        n.open = true;
        good = esp_wifi_internal_reg_rxcb(STATION, came) == WA_OK;
    }
    ++vn_facts.beat;
    if (good) {
        serve();
        part();
    }
    vs_stop();
    wipe(&n, sizeof n);
    vn_facts.state = good ? VN_OFF : VN_FAILED;
}
