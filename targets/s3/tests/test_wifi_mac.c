/* The receive-only MAC driver against a model of the MAC: a register
 * file that logs every write, and a DMA engine that walks the
 * descriptor chain the way the notes describe. The model refuses any
 * write to a TX register and any write that enables an address filter. */
#include "test.h"
#include "../wifi/mac.h"
#include "../wifi/frame.h"
#include <string.h>

enum { COUNT = 4, SIZE = 256, DEVICE = 0x3fca0000u };

/* Everything the driver hands to the hardware lives in one arena, so a
 * device address is an offset from DEVICE. */
static struct {
    wifi_mac_desc_t desc[COUNT];
    uint8_t buffers[WIFI_MAC_BUFFERS(COUNT, SIZE)] __attribute__((aligned(4)));
} arena;

static struct {
    uint32_t regs[0x1000 / 4];
    unsigned writes, forbidden;
    bool ready_never, reload_resumes, stuck_reload;
    uint32_t cur, last; /* hardware's next and last descriptor */
    unsigned dropped;   /* frames the hardware had no buffer for */
} hw;

static void *pointer(uint32_t device)
{
    return (uint8_t *)&arena + (device - DEVICE);
}

static uint32_t to_device(void *context, const void *p)
{
    (void)context;
    return DEVICE + (uint32_t)((const uint8_t *)p - (const uint8_t *)&arena);
}

static bool tx_register(unsigned offset)
{
    if (offset >= 0x400 && offset < 0x450)
        return true;  /* ACK and response rates */
    if (offset >= 0x1000)
        return true;  /* PLCP and key table */
    if (offset >= 0x800 && offset < 0x844)
        return true;  /* cipher engine */
    if (offset >= 0x040 && offset < 0x084 && offset != 0x080 &&
        !(offset >= 0x064 && (offset - 0x064) % 8 == 0))
        return true;  /* own addresses and their masks */
    if (offset == 0xc50 || offset == 0xca4 || offset == 0xcac)
        return true;  /* medium hold, queue state */
    for (unsigned q = 0; q < 10; q++)
        if (offset == 0xd04 - 8 * q || offset == 0xd08 - 8 * q)
            return true;
    return false;
}

static uint32_t reg_read(void *context, unsigned offset)
{
    (void)context;
    if (offset == 0x08c)
        return hw.cur;
    return hw.regs[offset / 4];
}

static void reg_write(void *context, unsigned offset, uint32_t value)
{
    (void)context;
    hw.writes++;
    if (tx_register(offset) || offset >= sizeof hw.regs)
        hw.forbidden++;
    if (offset == 0x084 || offset == 0xca0 || offset == 0xd14) /* RX, sleep, ready */
        for (unsigned i = 0; i < 4; i++)
            hw.forbidden += hw.regs[(0x064 + 8 * i) / 4] >> 16 & 1;
    if (offset >= 0x064 && offset < 0x084 && (offset - 0x064) % 8 == 0 && (value & 1u << 16))
        hw.forbidden++;
    if (offset == 0xc34 && value)
        hw.forbidden++;  /* an interrupt nobody serves */
    if (offset == 0x088)
        hw.cur = value;
    if (offset == 0xd14 && (value & 2) && !hw.ready_never)
        value |= 1;
    if (offset == 0x084 && (value & 1)) {
        if (!hw.stuck_reload)
            value &= ~1u;
        if (hw.reload_resumes && hw.cur == 0 && hw.last)
            hw.cur = ((wifi_mac_desc_t *)pointer(hw.last))->next;
    }
    hw.regs[offset / 4] = value;
}

static const wifi_mac_io_t io = {reg_read, reg_write};

/* The hardware receives one frame: header, frame and FCS into the next
 * descriptor, or nothing if it has none. */
static void air(const uint8_t *frame, unsigned size, int rssi, uint32_t state, bool eof,
                bool overrun)
{
    if (!(hw.regs[0x084 / 4] & 1u << 31) || hw.cur == 0) {
        hw.dropped++;
        return;
    }
    wifi_mac_desc_t *d = pointer(hw.cur);
    if (d->word & 1u << 30) {
        hw.dropped++;  /* model only: never refill a finished buffer */
        return;
    }
    uint8_t *b = pointer(d->buffer);
    unsigned room = d->word & 0xfff;
    memset(b, 0, WIFI_MAC_META);
    b[0] = (uint8_t)rssi;
    uint32_t info = (size + 4) | state << 24;
    memcpy(b + 44, &info, 4);
    unsigned n = WIFI_MAC_META + size + 4;
    unsigned copy = n > room ? room : n;
    if (copy > WIFI_MAC_META)
        memcpy(b + WIFI_MAC_META, frame, copy - WIFI_MAC_META < size ? copy - WIFI_MAC_META : size);
    if (overrun)
        memset(b + room, 0, 4);
    /* Like the hardware: length and EOF written, owner left set. */
    d->word = 1u << 31 | (uint32_t)copy << 12 | room | (eof ? 1u << 30 : 0);
    hw.last = hw.cur;
    hw.cur = d->next;
}

static struct {
    unsigned count, size, channel;
    int rssi;
    uint8_t first[32];
} got;

static void receive(void *sink, const wifi_mac_rx_t *rx)
{
    CHECK(sink == &got);
    got.count++;
    got.size = rx->size;
    got.rssi = rx->rssi;
    got.channel = rx->channel;
    memcpy(got.first, rx->frame, rx->size < 32 ? rx->size : 32);
}

static unsigned resets;
static void mac_reset(void *context)
{
    (void)context;
    resets++;
    /* Out of reset the MAC receives at once, into a stale base. */
    hw.regs[0x084 / 4] = 1u << 31;
    hw.regs[0x088 / 4] = 0x000c8000u;
}

static unsigned tuned;
static void tune(void *context, unsigned channel)
{
    (void)context;
    tuned = channel;
}

static wifi_mac_config_t config(void)
{
    return (wifi_mac_config_t){.io = &io, .address = to_device, .tune = tune, .reset = mac_reset,
                               .receive = receive, .sink = &got};
}

static void reset(void)
{
    memset(&hw, 0, sizeof hw);
    memset(&got, 0, sizeof got);
    memset(&arena, 0x55, sizeof arena);
    hw.reload_resumes = true;
    /* Pretend every filter slot comes out of reset enabled. */
    for (unsigned i = 0; i < 4; i++) {
        hw.regs[(0x064 + 8 * i) / 4] = 0xffffu | 1u << 16;
        hw.regs[(0x024 + 8 * i) / 4] = 0xffffu | 1u << 16;
    }
    hw.regs[0xca0 / 4] = 0x1000;
    hw.regs[0x0e4 / 4] = 0xf;
}

static unsigned beacon(uint8_t *f, uint8_t tag)
{
    static const uint8_t head[] = {0x80, 0, 0, 0, 255, 255, 255, 255, 255, 255};
    memcpy(f, head, sizeof head);
    for (unsigned k = 0; k < 6; k++)
        f[10 + k] = f[16 + k] = (uint8_t)(0x02 + k + tag);
    unsigned at = 22;
    f[at++] = 0;
    f[at++] = 0;
    memset(f + at, 0, 12);
    f[at + 8] = 100;
    f[at + 10] = 0x01;
    at += 12;
    f[at++] = 0;
    f[at++] = 4;
    memcpy(f + at, "Sumi", 4);
    at += 4;
    f[at++] = 3;
    f[at++] = 1;
    f[at++] = tag % 13 + 1;
    return at;
}

static void bring_up(void)
{
    reset();
    wifi_mac_t m;
    wifi_mac_config_t c = config();
    resets = 0;
    CHECK_EQ(wifi_mac_start(&m, &c, arena.desc, arena.buffers, COUNT, SIZE), WIFI_MAC_OK);
    CHECK_EQ(resets, 1);
    CHECK_EQ(hw.forbidden, 0);
    CHECK(wifi_mac_quiet(&m));
    for (unsigned i = 0; i < 4; i++) {
        CHECK_EQ(hw.regs[(0x064 + 8 * i) / 4], 0xffff);
        CHECK_EQ(hw.regs[(0x024 + 8 * i) / 4], 0xffff);
    }
    CHECK(hw.regs[0x084 / 4] & 1u << 31);
    CHECK_EQ(hw.regs[0xca0 / 4] & 0x1000, 0);
    CHECK_EQ(hw.regs[0xc34 / 4], 0);
    CHECK_EQ(hw.regs[0x0e4 / 4] & 0x80ef, 0x80e0);
    CHECK_EQ(hw.regs[0xc64 / 4] >> 20, 0x3fc);
    CHECK_EQ(hw.cur, to_device(NULL, &arena.desc[0]));
    /* A linked chain with the last next NULL, every buffer armed. */
    for (unsigned i = 0; i < COUNT; i++) {
        CHECK_EQ(arena.desc[i].word, 1u << 31 | SIZE << 12 | SIZE);
        CHECK_EQ(arena.desc[i].next, i + 1 < COUNT ? to_device(NULL, &arena.desc[i + 1]) : 0);
        const uint8_t *b = pointer(arena.desc[i].buffer);
        uint32_t lead, tail;
        memcpy(&lead, b, 4);
        memcpy(&tail, b + SIZE, 4);
        CHECK_EQ(lead, WIFI_MAC_CANARY);
        CHECK_EQ(tail, WIFI_MAC_CANARY);
    }
    wifi_mac_stop(&m);
    CHECK_EQ(hw.regs[0x084 / 4] & 1u << 31, 0);
    CHECK_EQ(hw.regs[0x0e4 / 4] & 0x80ef, 0x000f);
    CHECK_EQ(hw.forbidden, 0);

    /* Bad arguments and a MAC that never reports ready. */
    CHECK_EQ(wifi_mac_start(&m, &c, arena.desc, arena.buffers, 1, SIZE), WIFI_MAC_BAD_ARGS);
    CHECK_EQ(wifi_mac_start(&m, &c, arena.desc, arena.buffers, COUNT, 30), WIFI_MAC_BAD_ARGS);
    CHECK_EQ(wifi_mac_start(&m, &c, arena.desc, arena.buffers, COUNT, 4094), WIFI_MAC_BAD_ARGS);
    CHECK_EQ(wifi_mac_start(&m, &c, arena.desc, arena.buffers + 1, COUNT, SIZE), WIFI_MAC_BAD_ARGS);
    reset();
    hw.ready_never = true;
    CHECK_EQ(wifi_mac_start(&m, &c, arena.desc, arena.buffers, COUNT, SIZE), WIFI_MAC_NO_READY);
    CHECK_EQ(hw.regs[0x084 / 4] & 1u << 31, 0);
}

static void laps(bool reload_resumes)
{
    reset();
    hw.reload_resumes = reload_resumes;
    wifi_mac_t m;
    wifi_mac_config_t c = config();
    CHECK_EQ(wifi_mac_start(&m, &c, arena.desc, arena.buffers, COUNT, SIZE), WIFI_MAC_OK);
    wifi_mac_channel(&m, 6);
    CHECK_EQ(tuned, 6);
    uint8_t f[64];
    for (unsigned n = 0; n < 1000; n++) {
        unsigned size = beacon(f, (uint8_t)n);
        air(f, size, -40 - (int)(n % 50), 0, true, false);
        CHECK_EQ(wifi_mac_poll(&m, 8), 1);
        CHECK_EQ(got.count, n + 1);
        CHECK_EQ(got.size, size);
        CHECK_EQ(got.rssi, -40 - (int)(n % 50));
        CHECK_EQ(got.channel, 6);
        CHECK(!memcmp(got.first, f, 32));
    }
    CHECK_EQ(m.stats.frames, 1000);
    CHECK_EQ(m.stats.laps, 1000 / COUNT);
    CHECK_EQ(hw.dropped, 0);
    unsigned stray;
    CHECK_EQ(wifi_mac_ready(&m, &stray), 0);
    CHECK_EQ(stray, 0);

    /* Overrun: the hardware fills every buffer and runs out. */
    for (unsigned n = 0; n < COUNT + 3; n++)
        air(f, beacon(f, 1), -50, 0, true, false);
    CHECK_EQ(hw.dropped, 3);
    CHECK_EQ(hw.cur, 0);
    CHECK_EQ(wifi_mac_ready(&m, &stray), COUNT);
    CHECK_EQ(wifi_mac_poll(&m, 2), 2);
    CHECK_EQ(wifi_mac_poll(&m, 100), COUNT - 2);
    CHECK(hw.cur != 0);
    CHECK_EQ(m.stats.refills, reload_resumes ? 0 : 1);
    /* Receiving resumes and keeps going round. */
    for (unsigned n = 0; n < 3 * COUNT; n++) {
        air(f, beacon(f, 2), -50, 0, true, false);
        CHECK_EQ(wifi_mac_poll(&m, 8), 1);
    }
    CHECK_EQ(m.stats.frames, 1000 + 4 * COUNT);
    CHECK_EQ(m.stats.timeouts, 0);
    CHECK_EQ(hw.forbidden, 0);
}

static void rejects(void)
{
    reset();
    wifi_mac_t m;
    wifi_mac_config_t c = config();
    CHECK_EQ(wifi_mac_start(&m, &c, arena.desc, arena.buffers, COUNT, SIZE), WIFI_MAC_OK);
    uint8_t f[SIZE * 2];
    unsigned size = beacon(f, 3);

    air(f, size, -50, 1, true, false);         /* rx_state not 0 */
    air(f, size, -50, 0, true, true);          /* trailing canary hit */
    air(f, size, -50, 0, false, false);        /* first part of a long frame */
    air(f, size, -50, 0, true, false);         /* its end */
    CHECK_EQ(wifi_mac_poll(&m, 100), 4);
    air(f, 4, -50, 0, true, false);            /* too short */
    air(f, SIZE, -50, 0, true, false);         /* longer than the buffer */
    CHECK_EQ(wifi_mac_poll(&m, 100), 2);
    CHECK_EQ(got.count, 0);
    CHECK_EQ(m.stats.bad_state, 1);
    CHECK_EQ(m.stats.canary, 1);
    CHECK_EQ(m.stats.split, 1);
    CHECK_EQ(m.stats.bad_size, 2);

    /* Software BSSID filter. */
    uint8_t other[6] = {9, 9, 9, 9, 9, 9};
    wifi_mac_filter(&m, other);
    air(f, size, -50, 0, true, false);
    CHECK_EQ(wifi_mac_poll(&m, 100), 1);
    CHECK_EQ(m.stats.filtered, 1);
    wifi_mac_filter(&m, f + 16);
    air(f, size, -50, 0, true, false);
    wifi_mac_filter(&m, NULL);
    air(f, size, -50, 0, true, false);
    CHECK_EQ(wifi_mac_poll(&m, 100), 2);
    CHECK_EQ(got.count, 2);

    /* A reload that never finishes is counted, not waited on forever. */
    hw.stuck_reload = true;
    air(f, size, -50, 0, true, false);
    CHECK_EQ(wifi_mac_poll(&m, 100), 1);
    CHECK_EQ(m.stats.timeouts, 1);

    /* A finished descriptor behind an unfinished one is out of order. */
    arena.desc[(m.head + 2) % COUNT].word |= 1u << 30;
    unsigned stray;
    CHECK_EQ(wifi_mac_ready(&m, &stray), 0);
    CHECK_EQ(stray, 1);
    CHECK_EQ(hw.forbidden, 0);
}

/* Random frame sizes and states, also larger than a buffer, under the
 * sanitizers. Every frame is either delivered whole or counted. */
static void random_frames(void)
{
    reset();
    wifi_mac_t m;
    wifi_mac_config_t c = config();
    CHECK_EQ(wifi_mac_start(&m, &c, arena.desc, arena.buffers, COUNT, SIZE), WIFI_MAC_OK);
    uint32_t seed = 1;
    uint8_t f[600];
    unsigned sent = 0, handled = 0;
    for (unsigned n = 0; n < 20000; n++) {
        seed = seed * 1103515245u + 12345u;
        unsigned size = seed >> 8 & 511;
        for (unsigned k = 0; k < size; k++)
            f[k] = (uint8_t)(seed >> (k % 24));
        unsigned before = hw.dropped;
        air(f, size, -(int)(seed >> 26), (seed >> 7 & 15) == 0, (seed >> 3 & 7) != 0,
            (seed >> 11 & 31) == 0);
        sent += hw.dropped == before;
        if (seed >> 13 & 1)
            handled += wifi_mac_poll(&m, 1 + (seed >> 14 & 3));
        if (got.count) {
            CHECK(got.size + 4 + WIFI_MAC_META <= SIZE);
            got.count = 0;
        }
    }
    unsigned more;
    while ((more = wifi_mac_poll(&m, 100)))
        handled += more;
    /* Every descriptor the hardware filled came back exactly once. */
    CHECK_EQ(handled, sent);
    wifi_mac_stats_t *s = &m.stats;
    CHECK(s->frames > 1000 && s->bad_state && s->bad_size && s->canary && s->split);
    CHECK(s->frames + s->bad_state + s->bad_size + s->canary + s->split <= sent);
    CHECK_EQ(s->timeouts, 0);
    CHECK_EQ(hw.forbidden, 0);
    unsigned stray;
    wifi_mac_ready(&m, &stray);
    CHECK_EQ(stray, 0);
}

static void driver(void)
{
    reset();
    wifi_mac_t m;
    wifi_mac_config_t c = config();
    CHECK_EQ(wifi_mac_start(&m, &c, arena.desc, arena.buffers, COUNT, SIZE), WIFI_MAC_OK);
    wifi_driver_t d;
    wifi_mac_driver(&m, &d);
    uint8_t f[64];
    unsigned size = beacon(f, 4);
    unsigned writes = hw.writes;
    CHECK(!d.send(d.context, f, size, false));
    CHECK(!d.send(d.context, f, size, true));
    CHECK_EQ(hw.writes, writes);
    CHECK(d.install_key == NULL);
    d.set_channel(d.context, 11);
    CHECK_EQ(tuned, 11);
    CHECK_EQ(m.channel, 11);
    d.set_channel(d.context, 14);
    CHECK_EQ(m.channel, 11);
    uint8_t mac[6] = {2, 0, 0, 0, 0, 1};
    d.set_filter(d.context, mac, f + 16);
    CHECK(m.have_bssid);
    d.set_filter(d.context, mac, NULL);
    CHECK(!m.have_bssid);
    CHECK(wifi_mac_quiet(&m));
    CHECK_EQ(d.milliseconds(d.context), 0);
    uint8_t r[4];
    CHECK(!d.random(d.context, r, 4));
    CHECK_EQ(hw.forbidden, 0);
}

int main(void)
{
    bring_up();
    laps(true);
    laps(false);
    rejects();
    random_frames();
    driver();
    TEST_END();
}
