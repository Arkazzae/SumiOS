/* CDC-NCM 1.0, NTB16, no CRC. Interrupt 81 reports link changes. The
 * data interface has bulk OUT 02 and bulk IN 82 only at alternate 1. */
#include "ncm.h"
#include "otg.h"
#include <string.h>

static ncm_t *n;
enum { PAYLOAD = 30 }; /* NTH16, NDP16, two pad bytes. IP starts at 44. */

/* Same development VID/PID as the previous USB Portal firmware. */
static const uint8_t device[] = {
    18, 1, 0, 2, 0xef, 2, 1, 64, 0x3a, 0x30, 0, 0x40, 0, 1, 1, 2, 0, 1,
};
static const uint8_t config[] = {
    9, 2, 94, 0, 2, 1, 0, 0x80, 50,
    8, 11, 0, 2, 2, 0x0d, 0, 0,
    9, 4, 0, 0, 1, 2, 0x0d, 0, 0,
    5, 0x24, 0, 0x20, 1,                 /* CDC 1.20 */
    5, 0x24, 6, 0, 1,                    /* Union */
    13, 0x24, 0x0f, 3, 0, 0, 0, 0, 0xea, 5, 0, 0, 0,
    6, 0x24, 0x1a, 0, 1, 0x21,          /* Packet filter, 8-byte input size */
    7, 5, 0x81, 3, 16, 0, 9,
    9, 4, 1, 0, 0, 0x0a, 0, 1, 0,
    9, 4, 1, 1, 2, 0x0a, 0, 1, 0,
    7, 5, 2, 2, 64, 0, 0,
    7, 5, 0x82, 2, 64, 0, 0,
};
_Static_assert(sizeof config == 94 && NCM_NTB == 2048, "NCM descriptor sizes");

static unsigned word(const uint8_t *p)
{
    return p[0] | p[1] << 8;
}

static void put(uint8_t *p, unsigned value)
{
    p[0] = value;
    p[1] = value >> 8;
}

static int descriptor(unsigned v, unsigned lang, uint8_t *out)
{
    if (v == 0x100 && !lang) {
        memcpy(out, device, sizeof device);
        return sizeof device;
    }
    if (v == 0x200 && !lang) {
        memcpy(out, config, sizeof config);
        return sizeof config;
    }
    if (v == 0x300 && !lang) {
        memcpy(out, "\4\3\11\4", 4);
        return 4;
    }
    if ((lang && lang != 0x409) || v < 0x301 || v > 0x303)
        return USB_STALL;
    char mac[13];
    for (unsigned i = 0; i < 12; ++i)
        mac[i] = "0123456789ABCDEF"[(n->mac[i / 2] >> (i & 1 ? 0 : 4)) & 15];
    mac[12] = 0;
    const char *s = v == 0x301 ? "SumiOS" : v == 0x302 ? "SumiOS Portal" : mac;
    unsigned len = 2;
    while (*s) {
        out[len++] = *s++;
        out[len++] = 0;
    }
    out[0] = len;
    out[1] = 3;
    return len;
}

static void clear(void)
{
    n->count = n->next = n->filled = n->queued = n->sent = 0;
    n->zlp = false;
}

static void reset(void)
{
    clear();
    n->addressed = n->configured = n->active = n->asleep = false;
    n->sequence = n->expected = n->notify = 0;
}

static void suspend(bool asleep)
{
    n->asleep = asleep;
    if (n->active && !asleep)
        n->notify = 2;
}

static int data_interface(bool active)
{
    if (!otg_bulk(active))
        return USB_STALL;
    clear();
    n->active = active;
    n->notify = active ? 2 : 1;
    return 0;
}

static int setup(const uint8_t b[8], uint8_t out[USB_CONTROL])
{
    unsigned v = word(b + 2), i = word(b + 4), len = word(b + 6);
    n->expected = 0;
    bool ctrl = n->configured && !i;
    switch (b[0] << 8 | b[1]) {
    case 0x8006: return descriptor(v, i, out);
    case 0x0005:
        if (!i && !len && v < 128 && !n->configured) {
            otg_address(v);
            n->addressed = v != 0;
            return 0;
        }
        break;
    case 0x0009:
        if (n->addressed && v <= 1 && !len && !i && otg_interrupt(v, false) &&
            (!n->active || data_interface(false) == 0)) {
            n->configured = v;
            n->notify = 0;
            return 0;
        }
        break;
    case 0x8008:
        if (!v && !i && len == 1 && n->addressed) {
            out[0] = n->configured;
            return 1;
        }
        break;
    case 0x8000: case 0x8100: case 0x8200:
        if (!v && len == 2 && ((b[0] == 0x80 && !i) ||
            (b[0] == 0x81 && n->configured && i < 2) ||
            (b[0] == 0x82 && (!i || i == 0x80 || (i == 0x81 && n->configured) ||
                             ((i == 2 || i == 0x82) && n->active))))) {
            put(out, 0);
            return 2;
        }
        break;
    case 0x0201: /* CLEAR_FEATURE ENDPOINT_HALT */
        if (!v && !len && n->configured) {
            if (i == 0x81 && otg_interrupt(true, false))
                return 0;
            /* Only what was on its way through the named endpoint is lost. */
            if ((i == 2 || i == 0x82) && n->active && otg_bulk_halt(i == 0x82, false)) {
                if (i == 2) {
                    n->filled = 0;
                } else {
                    n->queued = n->sent = 0;
                    n->zlp = false;
                }
                return 0;
            }
        }
        break;
    case 0x810a:
        if (n->configured && !v && i < 2 && len == 1) {
            out[0] = i && n->active;
            return 1;
        }
        break;
    case 0x010b:
        if (n->configured && !len && i < 2 && v <= i)
            return i ? data_interface(v) : 0;
        break;
    case 0xa180: /* GET_NTB_PARAMETERS */
        if (ctrl && !v) {
            static const uint8_t param[] = {
                28,0, 1,0, 0,8,0,0, 4,0, 0,0, 4,0, 0,0,
                0,8,0,0, 4,0, 0,0, 4,0, NCM_FRAMES,0,
            };
            memcpy(out, param, sizeof param);
            return sizeof param;
        }
        break;
    case 0xa183: case 0xa189: /* GET_NTB_FORMAT, GET_CRC_MODE */
        if (ctrl && !v && len == 2) {
            put(out, 0);
            return 2;
        }
        break;
    case 0x2184: case 0x218a:
        if (ctrl && !v && !len)
            return 0;
        break;
    case 0xa185: /* GET_NTB_INPUT_SIZE */
        if (ctrl && !v && (len == 4 || len == 8)) {
            memset(out, 0, 8);
            put(out, NCM_NTB);
            put(out + 4, 1);
            return len;
        }
        break;
    case 0x2186:
        if (ctrl && !v && (len == 4 || len == 8)) {
            n->expected = len;
            return USB_OUTPUT;
        }
        break;
    case 0x2143: /* The private link only sends directed or local group traffic. */
        if (ctrl && !len && v < 32)
            return 0;
        break;
    }
    return USB_STALL;
}

static bool output(const uint8_t *data, unsigned size)
{
    unsigned want = n->expected;
    n->expected = 0;
    return want && size == want && word(data) == NCM_NTB && !word(data + 2) &&
           (size == 4 || !word(data + 6));
}

/* Validate all offsets before publishing even the first frame. One
 * Ethernet NDP is sufficient for our sole, non-CRC, non-extended format. */
static unsigned decode(void)
{
    const uint8_t *b = n->rx;
    unsigned len = n->filled;
    if (len < 28 || memcmp(b, "NCMH", 4) || word(b + 4) != 12)
        return 0;
    unsigned block = word(b + 8), pos = word(b + 10);
    if (!block)
        block = len;
    if (block > len || block < 28 || pos < 12 || pos % 4 || pos > block - 16 ||
        memcmp(b + pos, "NCM0", 4) || word(b + pos + 6))
        return 0;
    unsigned size = word(b + pos + 4);
    if (size < 16 || size % 4 || size > block - pos)
        return 0;
    unsigned count = 0;
    for (unsigned j = pos + 8; j < pos + size; j += 4) {
        unsigned at = word(b + j), bytes = word(b + j + 2);
        if (!at && !bytes)
            return count;
        if (count == NCM_FRAMES || at < 12 || bytes < 14 || bytes > NCM_FRAME ||
            at + bytes > block || (at < pos + size && at + bytes > pos))
            return 0;
        for (unsigned i = 0; i < count; ++i)
            if (at < n->start[i] + n->size[i] && at + bytes > n->start[i])
                return 0;
        n->start[count] = at;
        n->size[count++] = bytes;
    }
    return 0;
}

static void receive(const uint8_t *packet, unsigned size)
{
    if (!n->active || n->count || size > NCM_NTB - n->filled)
        return;
    ++n->packets;
    memcpy(n->rx + n->filled, packet, size);
    n->filled += size;
    if (size == 64 && n->filled < NCM_NTB)
        return;
    n->count = decode();
    n->next = n->filled = 0;
}

bool ncm_open(ncm_t *memory, const uint8_t host[6])
{
    static const otg_function_t net = {setup, output, reset, suspend, receive};
    if (n || !otg_start(&net))
        return false;
    n = memory;
    memset(n, 0, sizeof *n);
    memcpy(n->mac, host, 6);
    return true;
}

void ncm_close(void)
{
    if (n) {
        otg_connect(false);
        memset(n, 0, sizeof *n);
        n = NULL;
    }
}

bool ncm_online(void)
{
    return n && n->active && !n->asleep;
}

bool ncm_attached(void)
{
    return n && n->configured && !n->asleep;
}

bool ncm_step(void)
{
    if (!n || !otg_poll())
        return false;
    if (!n->asleep && n->notify && otg_ready()) {
        /* CONNECTION_SPEED_CHANGE before NETWORK_CONNECTION. */
        uint8_t speed[] = {0xa1, 0x2a, 0,0, 0,0, 8,0, 0,0x1b,0xb7,0, 0,0x1b,0xb7,0};
        uint8_t link[] = {0xa1, 0, n->active, 0, 0,0, 0,0};
        if (n->notify == 2)
            otg_send(speed, sizeof speed);
        else
            otg_send(link, sizeof link);
        --n->notify;
    }
    if (!ncm_online())
        return true;
    if (!n->count)
        otg_bulk_listen();
    if (n->queued && otg_bulk_ready()) {
        unsigned bytes = n->queued - n->sent;
        if (bytes || n->zlp) {
            if (bytes > 64)
                bytes = 64;
            otg_bulk_send(n->tx + n->sent, bytes);
            ++n->packets;
            n->sent += bytes;
            if (!bytes)
                n->zlp = false;
        } else {
            n->queued = 0;
        }
    }
    return true;
}

uint32_t ncm_packets(void)
{
    return n ? n->packets : 0;
}

unsigned ncm_receive(const uint8_t **frame)
{
    if (!ncm_online() || !n->count)
        return 0;
    unsigned i = n->next++;
    *frame = n->rx + n->start[i];
    --n->count;
    return n->size[i];
}

uint8_t *ncm_transmit(void)
{
    return ncm_online() && !n->queued ? n->tx + PAYLOAD : NULL;
}

bool ncm_submit(unsigned size)
{
    if (!ncm_transmit() || size < 14 || size > NCM_FRAME)
        return false;
    uint8_t *b = n->tx;
    memset(b, 0, PAYLOAD);
    memcpy(b, "NCMH", 4);
    put(b + 4, 12);
    put(b + 6, n->sequence++);
    put(b + 8, PAYLOAD + size);
    put(b + 10, 12);
    memcpy(b + 12, "NCM0", 4);
    put(b + 16, 16);
    put(b + 20, PAYLOAD);
    put(b + 22, size);
    n->queued = PAYLOAD + size;
    n->sent = 0;
    n->zlp = n->queued % 64 == 0;
    return true;
}
