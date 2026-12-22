/* IEEE 802.11-2020 9.2 to 9.4 for a non-AP station. Multi-octet
 * fields are little endian except the EtherType inside LLC/SNAP. */
#include "frame.h"
#include <string.h>

static unsigned le16(const uint8_t *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

static void put_le16(uint8_t *p, unsigned v)
{
    p[0] = v;
    p[1] = v >> 8;
}

static uint32_t suite(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

bool wifi_parse_header(const uint8_t *frame, unsigned size, wifi_header_t *h)
{
    memset(h, 0, sizeof *h);
    if (!frame || size < WIFI_HEADER || (frame[0] & 3))
        return false;
    unsigned type = frame[0] >> 2 & 3;
    if (type != 0 && type != 2)
        return false;
    h->kind = frame[0] & 0xfc;
    h->flags = frame[1];
    memcpy(h->a1, frame + 4, 6);
    memcpy(h->a2, frame + 10, 6);
    memcpy(h->a3, frame + 16, 6);
    h->sequence = le16(frame + 22);
    h->header = WIFI_HEADER;
    if (type == 2) {
        /* Four-address frames belong to mesh and WDS links, not to a station. */
        if ((h->flags & (WIFI_TO_DS | WIFI_FROM_DS)) == (WIFI_TO_DS | WIFI_FROM_DS))
            return false;
        if (frame[0] & 0x80) {
            if (size < h->header + 2)
                return false;
            h->qos = frame[h->header];
            h->tid = h->qos & 15;
            h->header += 2;
            if (h->flags & WIFI_ORDER)
                h->header += 4;
        }
    } else if (h->flags & WIFI_ORDER) {
        h->header += 4;
    }
    if (size < h->header)
        return false;
    h->body = frame + h->header;
    h->size = size - h->header;
    return true;
}

static bool suites(const uint8_t **p, const uint8_t *end, uint32_t *list, uint8_t *count,
                   uint32_t want, bool *found)
{
    if (end - *p < 2)
        return false;
    unsigned n = le16(*p);
    *p += 2;
    if (!n || (unsigned)(end - *p) / 4 < n)
        return false;
    *count = 0;
    for (unsigned i = 0; i < n; ++i, *p += 4) {
        uint32_t s = suite(*p);
        if (*count < WIFI_SUITES_MAX)
            list[(*count)++] = s;
        if (s == want)
            *found = true;
    }
    return true;
}

bool wifi_parse_rsn(const uint8_t *e, unsigned size, wifi_rsn_t *rsn)
{
    /* 9.4.2.24: absent trailing fields take their default values. */
    memset(rsn, 0, sizeof *rsn);
    rsn->group = WIFI_SUITE_CCMP;
    rsn->pairwise[0] = WIFI_SUITE_CCMP;
    rsn->akm[0] = WIFI_SUITE_8021X;
    rsn->pairwise_count = rsn->akm_count = 1;
    rsn->ccmp = true;
    if (size < 2)
        return false;
    const uint8_t *p = e + 2, *end = e + size;
    rsn->version = le16(e);
    if (end - p >= 4) {
        rsn->group = suite(p);
        p += 4;
    } else if (p != end) {
        return false;
    }
    if (p != end) {
        rsn->ccmp = false;
        if (!suites(&p, end, rsn->pairwise, &rsn->pairwise_count, WIFI_SUITE_CCMP, &rsn->ccmp))
            return false;
    }
    if (p != end && !suites(&p, end, rsn->akm, &rsn->akm_count, WIFI_SUITE_PSK, &rsn->psk))
        return false;
    for (unsigned i = 0; i < rsn->akm_count; ++i)
        if (rsn->akm[i] == WIFI_SUITE_SAE)
            rsn->sae = true;
    if (end - p >= 2) {
        rsn->capabilities = le16(p);
        p += 2;
    } else if (p != end) {
        return false;
    }
    /* PMKID list and group management cipher follow. Check their bounds. */
    if (end - p >= 2) {
        unsigned n = le16(p);
        p += 2;
        if ((unsigned)(end - p) / 16 < n)
            return false;
        p += 16 * n;
    }
    if (p != end && end - p != 4)
        return false;
    /* BIP-CMAC-128 is the default when management frames are protected. */
    rsn->bip = p == end || suite(p) == WIFI_SUITE_BIP;
    rsn->group_ccmp = rsn->group == WIFI_SUITE_CCMP;
    return rsn->version == 1;
}

void wifi_classify(wifi_bss_t *bss)
{
    bss->problems = 0;
    if (!bss->has_rsn) {
        if (bss->capability & WIFI_CAP_PRIVACY)
            bss->problems = WIFI_LEGACY;
        bss->security = bss->problems ? WIFI_UNSUPPORTED : WIFI_OPEN;
        return;
    }
    const wifi_rsn_t *r = &bss->rsn;
    /* SAE comes with management frame protection, or not at all. On a
     * network with both, SAE is what we join. */
    if (r->version == 1 && r->sae && r->ccmp && r->group_ccmp && r->bip &&
        (r->capabilities & WIFI_RSN_MFPC)) {
        bss->security = WIFI_WPA3_SAE;
        return;
    }
    if (r->version != 1)
        bss->problems |= WIFI_BAD_RSN;
    if (!r->psk)
        bss->problems |= r->sae ? WIFI_WPA3 : WIFI_ENTERPRISE;
    if (r->capabilities & WIFI_RSN_MFPR)
        bss->problems |= r->sae ? WIFI_WPA3 : WIFI_MFP_REQUIRED;
    if (!r->ccmp || !r->group_ccmp)
        bss->problems |= WIFI_CIPHER;
    bss->security = bss->problems ? WIFI_UNSUPPORTED : WIFI_WPA2_PSK;
}

bool wifi_parse_bss(const uint8_t *frame, unsigned size, wifi_bss_t *bss)
{
    memset(bss, 0, sizeof *bss);
    wifi_header_t h;
    if (!wifi_parse_header(frame, size, &h) ||
        (h.kind != WIFI_BEACON && h.kind != WIFI_PROBE_RESPONSE) || h.size < 12)
        return false;
    memcpy(bss->bssid, h.a3, 6);
    bss->interval = le16(h.body + 8);
    bss->capability = le16(h.body + 10);
    const uint8_t *p = h.body + 12, *end = h.body + h.size;
    bool ssid = false, rsn = false, bad = false;
    /* A truncated last element ends the list. Earlier ones still count. */
    while (end - p >= 2 && end - p - 2 >= p[1]) {
        unsigned id = p[0], len = p[1];
        const uint8_t *v = p + 2;
        p += 2 + len;
        if (id == 0 && !ssid) {
            if (len > WIFI_SSID_MAX)
                return false;
            memcpy(bss->ssid, v, len);
            bss->ssid_size = len;
            ssid = true;
        } else if (id == 1 || id == 50) {
            for (unsigned i = 0; i < len; ++i) {
                /* Not a rate but a demand: SAE with hash-to-element only. */
                if (v[i] == 0xfb)
                    bss->h2e_only = true;
                else if (bss->rate_count < WIFI_RATES_MAX)
                    bss->rates[bss->rate_count++] = v[i];
            }
        } else if (id == 3 && len >= 1) {
            bss->channel = v[0];
        } else if (id == 48 && !rsn) {
            rsn = true;
            bss->has_rsn = true;
            bad = !wifi_parse_rsn(v, len, &bss->rsn);
        } else if (id == 244 && len >= 1) {
            bss->h2e = v[0] & 0x20;
        } else if (id == 221 && len >= 4 && !memcmp(v, "\x00\x50\xf2\x01", 4)) {
            bss->wpa1 = true;
        }
    }
    if (!ssid)
        return false;
    wifi_classify(bss);
    if (bad) {
        bss->problems |= WIFI_BAD_RSN;
        bss->security = WIFI_UNSUPPORTED;
    }
    return true;
}

bool wifi_parse_auth(const wifi_header_t *h, unsigned *algorithm, unsigned *sequence, unsigned *status)
{
    if (h->kind != WIFI_AUTH || h->size < 6)
        return false;
    *algorithm = le16(h->body);
    *sequence = le16(h->body + 2);
    *status = le16(h->body + 4);
    return true;
}

bool wifi_parse_assoc(const wifi_header_t *h, unsigned *status, unsigned *aid)
{
    if (h->kind != WIFI_ASSOC_RESPONSE || h->size < 6)
        return false;
    *status = le16(h->body + 2);
    *aid = le16(h->body + 4) & 0x3fff;
    return true;
}

bool wifi_parse_reason(const wifi_header_t *h, unsigned *reason)
{
    if ((h->kind != WIFI_DEAUTH && h->kind != WIFI_DISASSOC) || h->size < 2)
        return false;
    *reason = le16(h->body);
    return true;
}

const uint8_t wifi_rsn_element[22] = {
    48, 20, 1, 0,
    0x00, 0x0f, 0xac, 4,
    1, 0, 0x00, 0x0f, 0xac, 4,
    1, 0, 0x00, 0x0f, 0xac, 2,
    0, 0,
};

static unsigned header(uint8_t *out, unsigned kind, const uint8_t a1[6], const uint8_t a2[6],
                       const uint8_t a3[6], uint16_t sequence)
{
    out[0] = kind;
    out[1] = 0;
    out[2] = out[3] = 0;
    memcpy(out + 4, a1, 6);
    memcpy(out + 10, a2, 6);
    memcpy(out + 16, a3, 6);
    put_le16(out + 22, (unsigned)(sequence & 0xfff) << 4);
    return WIFI_HEADER;
}

static const uint8_t everyone[6] = {255, 255, 255, 255, 255, 255};
/* 1, 2, 5.5 and 11 Mb/s basic, then the OFDM rates. */
static const uint8_t rates[] = {0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24,
                                0x30, 0x48, 0x60, 0x6c};

static unsigned put_rates(uint8_t *p, const uint8_t *list, unsigned count)
{
    unsigned n = count > 8 ? 8 : count, at = 0;
    p[at++] = 1;
    p[at++] = n;
    memcpy(p + at, list, n);
    at += n;
    if (count > n) {
        p[at++] = 50;
        p[at++] = count - n;
        memcpy(p + at, list + n, count - n);
        at += count - n;
    }
    return at;
}

unsigned wifi_build_probe(uint8_t *out, unsigned room, const uint8_t mac[6], const uint8_t *ssid,
                          unsigned ssid_size, uint16_t sequence)
{
    if (ssid_size > WIFI_SSID_MAX || room < WIFI_HEADER + 2 + ssid_size + 4 + sizeof rates)
        return 0;
    unsigned at = header(out, WIFI_PROBE_REQUEST, everyone, mac, everyone, sequence);
    out[at++] = 0;
    out[at++] = ssid_size;
    /* A wildcard probe passes NULL and 0. */
    if (ssid_size)
        memcpy(out + at, ssid, ssid_size);
    at += ssid_size;
    return at + put_rates(out + at, rates, sizeof rates);
}

unsigned wifi_build_auth(uint8_t *out, unsigned room, const uint8_t mac[6], const uint8_t bssid[6],
                         uint16_t sequence)
{
    if (room < WIFI_HEADER + 6)
        return 0;
    unsigned at = header(out, WIFI_AUTH, bssid, mac, bssid, sequence);
    put_le16(out + at, 0); /* open system */
    put_le16(out + at + 2, 1);
    put_le16(out + at + 4, 0);
    return at + 6;
}

unsigned wifi_build_sae(uint8_t *out, unsigned room, const uint8_t mac[6], const uint8_t bssid[6],
                        unsigned transaction, unsigned status, const uint8_t *body, unsigned size,
                        uint16_t sequence)
{
    if (room < WIFI_HEADER + 6 + size)
        return 0;
    memmove(out + WIFI_HEADER + 6, body, size);
    unsigned at = header(out, WIFI_AUTH, bssid, mac, bssid, sequence);
    put_le16(out + at, 3);
    put_le16(out + at + 2, transaction);
    put_le16(out + at + 4, status);
    return at + 6 + size;
}

unsigned wifi_sae_elements(uint8_t out[WIFI_SAE_ELEMENTS], const uint8_t pmkid[16], bool h2e)
{
    memcpy(out, wifi_rsn_element, sizeof wifi_rsn_element);
    out[1] = 42;
    out[19] = WIFI_SUITE_SAE & 255;
    put_le16(out + 20, WIFI_RSN_MFPC | WIFI_RSN_MFPR);
    put_le16(out + 22, 1);
    memcpy(out + 24, pmkid, 16);
    out[40] = 0x00;
    out[41] = 0x0f;
    out[42] = 0xac;
    out[43] = WIFI_SUITE_BIP & 255;
    if (!h2e)
        return 44;
    out[44] = 244;
    out[45] = 1;
    out[46] = 0x20;
    return 47;
}

unsigned wifi_build_assoc(uint8_t *out, unsigned room, const uint8_t mac[6], const wifi_bss_t *bss,
                          const uint8_t *pmkid, uint16_t sequence)
{
    const uint8_t *list = bss->rate_count ? bss->rates : rates;
    unsigned count = bss->rate_count ? bss->rate_count : sizeof rates;
    bool secure = bss->security == WIFI_WPA2_PSK;
    bool sae = bss->security == WIFI_WPA3_SAE;
    if (bss->ssid_size > WIFI_SSID_MAX || bss->security == WIFI_UNSUPPORTED || (sae && !pmkid) ||
        room < WIFI_HEADER + 4 + 2 + bss->ssid_size + 4 + count +
                   (sae ? WIFI_SAE_ELEMENTS : sizeof wifi_rsn_element))
        return 0;
    unsigned at = header(out, WIFI_ASSOC_REQUEST, bss->bssid, mac, bss->bssid, sequence);
    put_le16(out + at, WIFI_CAP_ESS | (bss->capability & WIFI_CAP_PRIVACY));
    put_le16(out + at + 2, 10); /* listen interval in beacon intervals */
    at += 4;
    out[at++] = 0;
    out[at++] = bss->ssid_size;
    memcpy(out + at, bss->ssid, bss->ssid_size);
    at += bss->ssid_size;
    at += put_rates(out + at, list, count);
    if (secure) {
        memcpy(out + at, wifi_rsn_element, sizeof wifi_rsn_element);
        at += sizeof wifi_rsn_element;
    }
    if (sae)
        at += wifi_sae_elements(out + at, pmkid, bss->h2e || bss->h2e_only);
    return at;
}

unsigned wifi_build_deauth(uint8_t *out, unsigned room, const uint8_t mac[6], const uint8_t bssid[6],
                           unsigned reason, uint16_t sequence)
{
    if (room < WIFI_HEADER + 2)
        return 0;
    unsigned at = header(out, WIFI_DEAUTH, bssid, mac, bssid, sequence);
    put_le16(out + at, reason);
    return at + 2;
}

unsigned wifi_build_sa_query(uint8_t *out, unsigned room, const uint8_t mac[6],
                             const uint8_t bssid[6], unsigned action, unsigned id,
                             uint16_t sequence)
{
    if (room < WIFI_HEADER + 4)
        return 0;
    unsigned at = header(out, WIFI_ACTION, bssid, mac, bssid, sequence);
    out[at] = WIFI_CATEGORY_SA_QUERY;
    out[at + 1] = action;
    put_le16(out + at + 2, id);
    return at + 4;
}

static const uint8_t rfc1042[6] = {0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00};
static const uint8_t tunnel[6] = {0xaa, 0xaa, 0x03, 0x00, 0x00, 0xf8};

unsigned wifi_from_ether(uint8_t *out, unsigned room, const uint8_t bssid[6], const uint8_t *ether,
                         unsigned size, uint16_t sequence)
{
    if (size < 14 || size > WIFI_ETHER_MAX || (ether[12] << 8 | ether[13]) < 0x600 ||
        room < WIFI_HEADER + 8 + size - 14)
        return 0;
    /* `ether` may lie inside `out`: move the payload first, then write
     * the headers from a copy. */
    uint8_t head[14];
    memcpy(head, ether, sizeof head);
    memmove(out + WIFI_HEADER + 8, ether + 14, size - 14);
    unsigned at = header(out, WIFI_DATA, bssid, head + 6, head, sequence);
    out[1] = WIFI_TO_DS;
    memcpy(out + at, rfc1042, 6);
    memcpy(out + at + 6, head + 12, 2);
    return at + 8 + size - 14;
}

unsigned wifi_to_ether(const wifi_header_t *h, const uint8_t *body, unsigned size, uint8_t *out,
                       unsigned room)
{
    if ((h->kind != WIFI_DATA && h->kind != WIFI_QOS_DATA) ||
        (h->flags & (WIFI_TO_DS | WIFI_FROM_DS)) != WIFI_FROM_DS || (h->flags & WIFI_MORE_FRAGMENTS) ||
        (h->sequence & 15) || size < 8 || size - 8 > WIFI_MTU || room < size + 6)
        return 0;
    /* A-MSDU aggregates are not requested in association, so refuse them. */
    if (h->kind == WIFI_QOS_DATA && (h->qos & 0x80))
        return 0;
    if (memcmp(body, rfc1042, 6) && memcmp(body, tunnel, 6))
        return 0;
    if ((body[6] << 8 | body[7]) < 0x600)
        return 0;
    memcpy(out, h->a1, 6);
    memcpy(out + 6, h->a3, 6);
    memcpy(out + 12, body + 6, size - 6);
    return size + 6;
}
