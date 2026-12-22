/* ESP32-S3 Wi-Fi MAC, receive only. Register offsets are from
 * WIFI_MAC_BASE (0x60033000). Facts, sources and evidence levels are
 * in ../radio/notes/wifi-mac.md, sections 3 and 11. */
#include "mac_io.h"
#include <stddef.h>

enum {
    BSSID_MASK_HIGH = 0x024,  /* + 8i: bit 16 enables BSSID filter i */
    ADDR_MASK_HIGH = 0x064,   /* + 8i: bit 16 enables address filter i and its ACK */
    RX_DMA_STATE = 0x080,
    RX_CONTROL = 0x084,       /* bit 31 RX on, bit 0 reload request */
    RX_BASE = 0x088,
    RX_NEXT = 0x08c,
    POLICY = 0x0d8,           /* + 4i, i = 0..3; slot 3 is the sniffer */
    INT_ENABLE = 0xc34,
    INT_CLEAR = 0xc40,
    INT_RX = 1u << 14 | 1u << 24, /* RX done, also latched with INT_ENABLE 0 */
    RX_LIMIT_A = 0xc5c,
    RX_LIMIT_B = 0xc60,
    RX_DMA_HIGH = 0xc64,      /* [29:22] address bits of descriptors */
    POWER = 0xca0,            /* bit 12 MAC sleep, bits 14:13 still busy */
    SLEEP = 1u << 12,
    AWAKE = 3u << 13,
    READY = 0xd14,            /* write bit 1, wait for bit 0 */
    FILTER_SLOTS = 4,
};

enum {
    DESC_SIZE = 0xfffu,
    DESC_LENGTH_SHIFT = 12,
    DESC_EOF = 1u << 30,
    DESC_OWNER = 1u << 31,    /* set on hand-back; the MAC leaves it set */
    FILTER_ON = 1u << 16,
    RX_ON = 1u << 31,
    RX_RELOAD = 1u << 0,
};

/* The receive-path state that ESP-IDF's MAC init leaves, as target field
 * values in address order. Meanings are unknown except where noted. The
 * table holds no TX queue, TX config or ACK rate register. */
typedef struct {
    uint16_t offset;
    uint32_t clear, set;
} field_t;

static const field_t RX_SETUP[] = {
    {0x0d8, 0x910, 0x65},              /* policy slots 0..3: see POLICY */
    {0x0dc, 0x910, 0x65},
    {0x0e0, 0x910, 0x65},
    {0x0e4, 0x910, 0x65},
    {0x100, 0xffff0000u, 0x05000000u}, /* control-frame promiscuous masks off */
    {0x104, 0xffff0000u, 0x05000000u},
    {0x108, 0xffff0000u, 0},
    {0x10c, 0xffff0000u, 0},
    {0x114, 0xf0, 0},
    {0x118, 0x8ff00000u, 0x81b00000u},
    {0x2b8, 0, 0x2},
    {0xc10, 0xc0000fffu, 0xc00000f0u},
    {0xc14, 0xfff, 0xf0},
    {0xc18, 0xfff, 0xf0},
    {0xc54, 0, 0xffff0000u},
    {RX_LIMIT_A, 0xfffff, 0x1f << 15},
    {RX_LIMIT_B, 0xfffff, 0x21 << 14},
    {RX_DMA_HIGH, 0xfff00000u, 0xffu << 22},
    {0xc6c, 0, 0x8080a300u},
    {0xc74, 0, 0x8},
    {0xc78, 0, 0x3},
    {0xc88, 0x0f000000u, 0},
    {0xc94, 0xf0, 0x40},
};

/* Sniffer slot: bit 15 on, bits 0-3 off, bits 5-7 on. */
static const field_t SNIFFER_ON = {POLICY + 12, 0x0000000fu, 0x000080e0u};
static const field_t SNIFFER_OFF = {POLICY + 12, 0x000080e0u, 0x0000000fu};

static void field(wifi_mac_t *m, const field_t *f)
{
    wr(m, f->offset, (rd(m, f->offset) & ~f->clear) | f->set);
}

/* Wait for (register & mask) == want. False after WIFI_MAC_SPIN polls. */
static bool wait(wifi_mac_t *m, unsigned offset, uint32_t mask, uint32_t want)
{
    for (unsigned i = 0; i < WIFI_MAC_SPIN; i++) {
        if ((rd(m, offset) & mask) == want)
            return true;
        if (m->config.spin)
            m->config.spin(m->config.context);
    }
    return false;
}

static uint8_t *buffer(const wifi_mac_t *m, unsigned i)
{
    return m->buffers + i * (m->size + 4u);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Give descriptor i back to the hardware as the last one. */
static void arm(wifi_mac_t *m, unsigned i)
{
    uint8_t *b = buffer(m, i);
    put32(b, WIFI_MAC_CANARY);
    put32(b + m->size, WIFI_MAC_CANARY);
    m->desc[i].next = 0;
    m->desc[i].word = DESC_OWNER | (uint32_t)m->size << DESC_LENGTH_SHIFT | m->size;
}

static void hand_back(wifi_mac_t *m, unsigned i)
{
    arm(m, i);
    uint32_t at = address(m, &m->desc[i]);
    m->desc[m->tail].next = at;
    m->tail = i;
    wr(m, RX_CONTROL, rd(m, RX_CONTROL) | RX_RELOAD);
    if (!wait(m, RX_CONTROL, RX_RELOAD, 0))
        m->stats.timeouts++;
    if (rd(m, RX_NEXT) == 0) {
        /* The hardware reached the end of the chain before the link. */
        wr(m, RX_BASE, at);
        m->stats.refills++;
    }
}

bool wifi_mac_quiet(wifi_mac_t *m)
{
    for (unsigned i = 0; i < FILTER_SLOTS; i++)
        if (rd(m, ADDR_MASK_HIGH + 8 * i) & FILTER_ON)
            return false;
    return true;
}

int wifi_mac_start(wifi_mac_t *m, const wifi_mac_config_t *config, wifi_mac_desc_t *desc,
                   uint8_t *buffers, unsigned count, unsigned size)
{
    if (!m || !config || !desc || !buffers || count < 2 || size < WIFI_MAC_META + 16 ||
        size > DESC_SIZE - 3 || size % 4 || ((uintptr_t)buffers & 3))
        return WIFI_MAC_BAD_ARGS;
    *m = (wifi_mac_t){.config = *config, .desc = desc, .buffers = buffers, .count = count,
                      .size = size};

    if (m->config.reset)
        m->config.reset(m->config.context);
    /* First of all, address and BSSID filters off in every slot. The reset
     * leaves address filter 0 on, and with it the MAC acknowledges. */
    for (unsigned i = 0; i < FILTER_SLOTS; i++) {
        wr(m, ADDR_MASK_HIGH + 8 * i, rd(m, ADDR_MASK_HIGH + 8 * i) & ~FILTER_ON);
        wr(m, BSSID_MASK_HIGH + 8 * i, rd(m, BSSID_MASK_HIGH + 8 * i) & ~FILTER_ON);
    }
    wr(m, RX_CONTROL, rd(m, RX_CONTROL) & ~RX_ON);
    /* Leave MAC sleep, then the ready handshake. */
    wr(m, POWER, rd(m, POWER) & ~(uint32_t)SLEEP);
    wr(m, READY, rd(m, READY) | 2);
    if (!wait(m, READY, 1, 1))
        return WIFI_MAC_NO_READY;
    /* Polled: no MAC interrupt. */
    wr(m, INT_ENABLE, 0);
    wr(m, INT_CLEAR, 0xffffffffu);

    for (unsigned i = 0; i < sizeof RX_SETUP / sizeof RX_SETUP[0]; i++)
        field(m, &RX_SETUP[i]);
    field(m, &SNIFFER_ON);
    if (!wifi_mac_quiet(m))
        return WIFI_MAC_ACK_ON;

    for (unsigned i = 0; i < count; i++) {
        desc[i].buffer = address(m, buffer(m, i));
        arm(m, i);
        if (i)
            desc[i - 1].next = address(m, &desc[i]);
    }
    m->head = 0;
    m->tail = count - 1;
    wr(m, RX_DMA_STATE, rd(m, RX_DMA_STATE) & ~0xffu);
    wr(m, RX_BASE, address(m, &desc[0]));
    wr(m, RX_CONTROL, rd(m, RX_CONTROL) | RX_ON);
    return WIFI_MAC_OK;
}

static bool from_bssid(const wifi_mac_t *m, const uint8_t *f, unsigned size)
{
    if (!m->have_bssid)
        return true;
    if (size < 24)
        return false;
    for (unsigned a = 10; a <= 16; a += 6) {
        unsigned k = 0;
        while (k < 6 && f[a + k] == m->bssid[k])
            k++;
        if (k == 6)
            return true;
    }
    return false;
}

/* One finished descriptor: check it and pass the frame on. */
static void take(wifi_mac_t *m, unsigned i)
{
    uint32_t word = m->desc[i].word;
    const uint8_t *b = buffer(m, i);
    unsigned got = word >> DESC_LENGTH_SHIFT & DESC_SIZE;
    if (get32(b + m->size) != WIFI_MAC_CANARY) {
        m->stats.canary++;
        m->skipping = !(word & DESC_EOF);
        return;
    }
    if (m->skipping || !(word & DESC_EOF)) {
        if (!m->skipping)
            m->stats.split++;
        m->skipping = !(word & DESC_EOF);
        return;
    }
    uint32_t info = get32(b + 44);
    unsigned length = info & 0xfff;
    if (info >> 24) {
        m->stats.bad_state++;
        return;
    }
    if (length < 4 + 10 || got > m->size || WIFI_MAC_META + length > m->size) {
        m->stats.bad_size++;
        return;
    }
    wifi_mac_rx_t rx = {
        .frame = b + WIFI_MAC_META,
        .size = length - 4,
        .rssi = (int8_t)b[0],
        .channel = m->old ? m->old_channel : m->channel,
        .meta = b,
    };
    if (!from_bssid(m, rx.frame, rx.size)) {
        m->stats.filtered++;
        return;
    }
    m->stats.frames++;
    if (m->config.receive)
        m->config.receive(m->config.sink, &rx);
}

static unsigned after(const wifi_mac_t *m, unsigned i)
{
    return i + 1 == m->count ? 0 : i + 1;
}

/* The MAC does not clear the owner bit. It writes the length and sets
 * EOF in the descriptor that ends a frame. Earlier descriptors of a
 * frame longer than one buffer get no EOF; they are finished once a
 * later descriptor, before the one the MAC fills next, has EOF. */
static bool finished(wifi_mac_t *m, unsigned i)
{
    if (m->desc[i].word & DESC_EOF)
        return true;
    uint32_t next = rd(m, RX_NEXT) & 0xfffff;
    for (unsigned j = i, n = 0; n < m->count && j != m->tail; n++) {
        if ((address(m, &m->desc[j]) & 0xfffff) == next)
            return false;
        j = after(m, j);
        if (m->desc[j].word & DESC_EOF)
            return true;
    }
    return false;
}

unsigned wifi_mac_poll(wifi_mac_t *m, unsigned budget)
{
    unsigned done = 0;
    while (done < budget && finished(m, m->head)) {
        unsigned i = m->head;
        take(m, i);
        if (m->old)
            m->old--;
        m->head = after(m, i);
        if (m->head == 0)
            m->stats.laps++;
        hand_back(m, i);
        done++;
    }
    if (done)
        wr(m, INT_CLEAR, INT_RX);
    return done;
}

unsigned wifi_mac_ready(wifi_mac_t *m, unsigned *out_of_order)
{
    unsigned ready = 0, stray = 0, i = m->head;
    bool gap = false;
    for (unsigned n = 0; n < m->count; n++, i = after(m, i)) {
        bool done = (m->desc[i].word & DESC_EOF) != 0;
        if (!done)
            gap = true;
        else if (gap)
            stray++;
        else
            ready++;
    }
    if (out_of_order)
        *out_of_order = stray;
    return ready;
}

/* Descriptors from the head up to the last one the hardware has finished. */
static unsigned waiting(const wifi_mac_t *m)
{
    unsigned last = 0, i = m->head;
    for (unsigned n = 1; n <= m->count; n++, i = after(m, i))
        if (m->desc[i].word & DESC_EOF)
            last = n;
    return last;
}

void wifi_mac_channel(wifi_mac_t *m, unsigned channel)
{
    if (channel < 1 || channel > 13)
        return;
    wr(m, POWER, rd(m, POWER) | SLEEP);
    if (!wait(m, POWER, AWAKE, 0))
        m->stats.timeouts++;
    unsigned ring = waiting(m);
    if (!m->old)
        m->old_channel = m->channel;
    else if (ring > m->old && m->old_channel != m->channel)
        m->old_channel = 0;
    m->old = ring;
    if (m->config.tune)
        m->config.tune(m->config.context, channel);
    m->channel = channel;
    wr(m, POWER, rd(m, POWER) & ~(uint32_t)SLEEP);
}

void wifi_mac_filter(wifi_mac_t *m, const uint8_t *bssid)
{
    m->have_bssid = bssid != NULL;
    for (unsigned k = 0; k < 6; k++)
        m->bssid[k] = bssid ? bssid[k] : 0;
}

void wifi_mac_stop(wifi_mac_t *m)
{
    wr(m, RX_CONTROL, rd(m, RX_CONTROL) & ~RX_ON);
    field(m, &SNIFFER_OFF);
}

static bool refuse(void *context, const uint8_t *frame, unsigned size, bool encrypt)
{
    (void)context;
    (void)frame;
    (void)size;
    (void)encrypt;
    return false;
}

static void set_channel(void *context, unsigned channel)
{
    wifi_mac_channel(context, channel);
}

static void set_filter(void *context, const uint8_t mac[6], const uint8_t *bssid)
{
    /* Our own address is never loaded into an address slot. */
    (void)mac;
    wifi_mac_filter(context, bssid);
}

static uint32_t milliseconds(void *context)
{
    wifi_mac_t *m = context;
    return m->config.milliseconds ? m->config.milliseconds(m->config.context) : 0;
}

static bool random_octets(void *context, uint8_t *out, unsigned size)
{
    wifi_mac_t *m = context;
    return m->config.random && m->config.random(m->config.context, out, size);
}

void wifi_mac_driver(wifi_mac_t *m, wifi_driver_t *d)
{
    *d = (wifi_driver_t){
        .context = m,
        .send = refuse,
        .set_channel = set_channel,
        .set_filter = set_filter,
        .install_key = NULL,
        .milliseconds = milliseconds,
        .random = random_octets,
    };
}
