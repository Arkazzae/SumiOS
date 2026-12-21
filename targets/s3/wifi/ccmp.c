/* IEEE 802.11-2020 12.5.3.3: CCMP header, AAD and nonce construction. */
#include "ccmp.h"
#include <string.h>

void wifi_key_set(wifi_key_t *k, const uint8_t tk[16], unsigned id, const uint8_t *rsc)
{
    memset(k, 0, sizeof *k);
    wifi_aes_key(&k->aes, tk);
    uint64_t start = 0;
    for (unsigned i = 0; rsc && i < 6; ++i)
        start |= (uint64_t)rsc[i] << 8 * i;
    for (unsigned i = 0; i < WIFI_REPLAY_SLOTS; ++i)
        k->seen[i] = start;
    k->next = 1;
    k->id = id & 3;
    k->valid = true;
}

void wifi_key_clear(wifi_key_t *k)
{
    wifi_wipe(k, sizeof *k);
}

static bool data(const wifi_header_t *h)
{
    return h->kind == WIFI_DATA || h->kind == WIFI_QOS_DATA;
}

/* Data, or a management frame that protection covers. */
static bool covered(const wifi_header_t *h)
{
    return data(h) || h->kind == WIFI_DEAUTH || h->kind == WIFI_DISASSOC || h->kind == WIFI_ACTION;
}

/* AAD: masked frame control, A1 to A3, masked sequence control and,
 * for QoS data, the TID alone. No A4: four-address frames are refused. */
static unsigned aad(const wifi_header_t *h, const uint8_t *frame, uint8_t out[24])
{
    out[0] = frame[0] & (data(h) ? 0x8f : 0xff);
    out[1] = (frame[1] & ~(WIFI_RETRY | WIFI_POWER | WIFI_MORE_DATA)) | WIFI_PROTECTED;
    if (h->kind == WIFI_QOS_DATA)
        out[1] &= ~WIFI_ORDER;
    memcpy(out + 2, frame + 4, 18);
    out[20] = frame[22] & 15;
    out[21] = 0;
    if (h->kind != WIFI_QOS_DATA)
        return 22;
    out[22] = h->tid;
    out[23] = 0;
    return 24;
}

static void nonce(const wifi_header_t *h, uint64_t pn, uint8_t out[13])
{
    out[0] = h->kind == WIFI_QOS_DATA ? h->tid : data(h) ? 0 : 0x10;
    memcpy(out + 1, h->a2, 6);
    for (unsigned i = 0; i < 6; ++i)
        out[7 + i] = (uint8_t)(pn >> 8 * (5 - i));
}

int wifi_ccmp_key_id(const uint8_t *frame, unsigned size)
{
    wifi_header_t h;
    if (!wifi_parse_header(frame, size, &h) || !(h.flags & WIFI_PROTECTED) || h.size < 8 ||
        !(h.body[3] & 0x20))
        return -1;
    return h.body[3] >> 6;
}

unsigned wifi_ccmp_seal(wifi_key_t *k, uint8_t *frame, unsigned size, unsigned room)
{
    wifi_header_t h;
    if (!k->valid || k->next >> 48 || !wifi_parse_header(frame, size, &h) ||
        !covered(&h) || (h.flags & WIFI_PROTECTED) ||
        room < size + WIFI_CCMP_OVERHEAD)
        return 0;
    uint64_t pn = k->next++;
    uint8_t *body = frame + h.header, a[24], n[13];
    unsigned length = h.size;
    memmove(body + 8, body, length);
    body[0] = pn;
    body[1] = pn >> 8;
    body[2] = 0;
    body[3] = 0x20 | k->id << 6;
    for (unsigned i = 2; i < 6; ++i)
        body[2 + i] = pn >> 8 * i;
    frame[1] |= WIFI_PROTECTED;
    unsigned a_size = aad(&h, frame, a);
    nonce(&h, pn, n);
    wifi_ccm_seal(&k->aes, n, a, a_size, body + 8, length, body + 8 + length);
    return size + WIFI_CCMP_OVERHEAD;
}

unsigned wifi_ccmp_open(wifi_key_t *k, uint8_t *frame, unsigned size)
{
    wifi_header_t h;
    if (!k->valid || !wifi_parse_header(frame, size, &h) ||
        !covered(&h) || !(h.flags & WIFI_PROTECTED) ||
        h.size < WIFI_CCMP_OVERHEAD)
        return 0;
    uint8_t *body = frame + h.header, a[24], n[13];
    if (!(body[3] & 0x20) || body[3] >> 6 != k->id)
        return 0;
    uint64_t pn = body[0] | (uint64_t)body[1] << 8;
    for (unsigned i = 2; i < 6; ++i)
        pn |= (uint64_t)body[2 + i] << 8 * i;
    unsigned slot = h.kind == WIFI_QOS_DATA ? h.tid : data(&h) ? 16 : 17;
    if (pn <= k->seen[slot])
        return 0;
    unsigned length = h.size - WIFI_CCMP_OVERHEAD;
    unsigned a_size = aad(&h, frame, a);
    nonce(&h, pn, n);
    if (!wifi_ccm_open(&k->aes, n, a, a_size, body + 8, length, body + 8 + length))
        return 0;
    k->seen[slot] = pn;
    memmove(body, body + 8, length);
    frame[1] &= ~WIFI_PROTECTED;
    return size - WIFI_CCMP_OVERHEAD;
}
