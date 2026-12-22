/* 802.11 management and data frames, then truncated and random input
 * through every parser under the address and undefined sanitizers. */
#include "test.h"
#include "../wifi/frame.h"
#include <string.h>

static const uint8_t ap[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t me[6] = {0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0xee};

/* A beacon with the given RSN element body, or none when rsn is NULL. */
static unsigned beacon(uint8_t *f, unsigned capability, const uint8_t *rsn, unsigned rsn_size)
{
    static const uint8_t head[] = {0x80, 0, 0, 0, 255, 255, 255, 255, 255, 255};
    unsigned at = 0;
    memcpy(f, head, sizeof head);
    at = sizeof head;
    memcpy(f + at, ap, 6);
    memcpy(f + at + 6, ap, 6);
    at += 12;
    f[at++] = 0x10;
    f[at++] = 0x00;
    memset(f + at, 0, 8); /* timestamp */
    at += 8;
    f[at++] = 100;
    f[at++] = 0;
    f[at++] = capability;
    f[at++] = capability >> 8;
    memcpy(f + at, "\x00\x04Sumi\x01\x08\x82\x84\x8b\x96\x0c\x12\x18\x24\x03\x01\x06"
                   "\x32\x04\x30\x48\x60\x6c", 6 + 10 + 3 + 6);
    at += 6 + 10 + 3 + 6;
    if (rsn) {
        f[at++] = 48;
        f[at++] = rsn_size;
        memcpy(f + at, rsn, rsn_size);
        at += rsn_size;
    }
    return at;
}

static const uint8_t wpa2[] = {1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4,
                               1, 0, 0, 0x0f, 0xac, 2, 0, 0};

static wifi_bss_t parse(unsigned capability, const uint8_t *rsn, unsigned size)
{
    uint8_t f[256];
    wifi_bss_t bss;
    unsigned n = beacon(f, capability, rsn, size);
    CHECK(wifi_parse_bss(f, n, &bss));
    return bss;
}

static void beacons(void)
{
    wifi_bss_t b = parse(0x0011, wpa2, sizeof wpa2);
    CHECK_EQ(b.ssid_size, 4);
    CHECK(!memcmp(b.ssid, "Sumi", 4));
    CHECK(!memcmp(b.bssid, ap, 6));
    CHECK_EQ(b.channel, 6);
    CHECK_EQ(b.rate_count, 12);
    CHECK_EQ(b.rates[11], 0x6c);
    CHECK_EQ(b.interval, 100);
    CHECK_EQ(b.capability, 0x0011);
    CHECK(b.has_rsn && b.rsn.version == 1 && b.rsn.ccmp && b.rsn.psk && b.rsn.group_ccmp);
    CHECK_EQ(b.rsn.akm[0], WIFI_SUITE_PSK);
    CHECK_EQ(b.security, WIFI_WPA2_PSK);

    b = parse(0x0001, NULL, 0);
    CHECK_EQ(b.security, WIFI_OPEN);
    b = parse(0x0011, NULL, 0);
    CHECK_EQ(b.security, WIFI_UNSUPPORTED);
    CHECK_EQ(b.problems, WIFI_LEGACY);

    /* WPA3 personal only: SAE with MFP required. */
    uint8_t r[64];
    memcpy(r, wpa2, sizeof wpa2);
    r[17] = 8;
    r[18] = 0xc0;
    b = parse(0x0011, r, sizeof wpa2);
    CHECK_EQ(b.security, WIFI_WPA3_SAE);
    CHECK_EQ(b.problems, 0);
    CHECK(b.rsn.sae && !b.rsn.psk && b.rsn.bip);
    CHECK_EQ(b.rsn.capabilities, 0xc0);
    /* SAE without management frame protection is not WPA3. */
    r[18] = 0;
    b = parse(0x0011, r, sizeof wpa2);
    CHECK_EQ(b.security, WIFI_UNSUPPORTED);
    CHECK(b.problems & WIFI_WPA3);
    /* The group management cipher, after an empty list of PMKIDs. */
    r[18] = 0xc0;
    memcpy(r + sizeof wpa2, "\0\0\x00\x0f\xac\x06", 6);
    b = parse(0x0011, r, sizeof wpa2 + 6);
    CHECK_EQ(b.security, WIFI_WPA3_SAE);
    r[sizeof wpa2 + 5] = 12; /* BIP-GMAC-256 */
    b = parse(0x0011, r, sizeof wpa2 + 6);
    CHECK_EQ(b.security, WIFI_UNSUPPORTED);

    /* Transition mode: PSK and SAE, MFP capable but not required. */
    static const uint8_t mixed[] = {1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4,
                                    2, 0, 0, 0x0f, 0xac, 2, 0, 0x0f, 0xac, 8, 0x80, 0};
    b = parse(0x0011, mixed, sizeof mixed);
    CHECK_EQ(b.security, WIFI_WPA3_SAE);
    CHECK_EQ(b.rsn.akm_count, 2);
    /* The same with MFP required, and without MFP: then only PSK is left. */
    memcpy(r, mixed, sizeof mixed);
    r[22] = 0xc0;
    b = parse(0x0011, r, sizeof mixed);
    CHECK_EQ(b.security, WIFI_WPA3_SAE);
    r[22] = 0;
    b = parse(0x0011, r, sizeof mixed);
    CHECK_EQ(b.security, WIFI_WPA2_PSK);

    /* PSK with MFP required is not supported: we protect only with SAE. */
    memcpy(r, wpa2, sizeof wpa2);
    r[18] = 0xc0;
    b = parse(0x0011, r, sizeof wpa2);
    CHECK_EQ(b.problems, WIFI_MFP_REQUIRED);

    /* 802.1X. */
    memcpy(r, wpa2, sizeof wpa2);
    r[17] = 1;
    b = parse(0x0011, r, sizeof wpa2);
    CHECK_EQ(b.problems, WIFI_ENTERPRISE);

    /* TKIP group cipher, and TKIP only. */
    memcpy(r, wpa2, sizeof wpa2);
    r[5] = 2;
    b = parse(0x0011, r, sizeof wpa2);
    CHECK_EQ(b.problems, WIFI_CIPHER);
    r[11] = 2;
    b = parse(0x0011, r, sizeof wpa2);
    CHECK_EQ(b.problems, WIFI_CIPHER);

    /* Two pairwise ciphers, CCMP second. */
    static const uint8_t two[] = {1, 0, 0, 0x0f, 0xac, 4, 2, 0, 0, 0x0f, 0xac, 2, 0, 0x0f, 0xac, 4,
                                  1, 0, 0, 0x0f, 0xac, 2, 0, 0};
    b = parse(0x0011, two, sizeof two);
    CHECK_EQ(b.security, WIFI_WPA2_PSK);
    CHECK_EQ(b.rsn.pairwise_count, 2);

    /* RSNXE and the demand for hash-to-element among the rates. */
    uint8_t f[256];
    unsigned n = beacon(f, 0x0011, mixed, sizeof mixed);
    CHECK(wifi_parse_bss(f, n, &b) && !b.h2e && !b.h2e_only);
    memcpy(f + n, "\xf4\1\x20", 3);
    CHECK(wifi_parse_bss(f, n + 3, &b) && b.h2e && !b.h2e_only);
    memcpy(f + n, "\xf4\1\xdf\x32\1\xfb", 6);
    CHECK(wifi_parse_bss(f, n + 6, &b) && !b.h2e && b.h2e_only);
    CHECK_EQ(b.rate_count, 12);

    /* A version-only element defaults to CCMP and 802.1X. */
    b = parse(0x0011, wpa2, 2);
    CHECK_EQ(b.problems, WIFI_ENTERPRISE);
    /* Group only: CCMP pairwise and 802.1X by default. */
    b = parse(0x0011, wpa2, 6);
    CHECK_EQ(b.problems, WIFI_ENTERPRISE);
    /* Without capabilities. */
    b = parse(0x0011, wpa2, 18);
    CHECK_EQ(b.security, WIFI_WPA2_PSK);
    /* With an empty PMKID list and a group management cipher. */
    memcpy(r, wpa2, sizeof wpa2);
    memcpy(r + 20, "\0\0\x00\x0f\xac\x06", 6);
    b = parse(0x0011, r, 26);
    CHECK_EQ(b.security, WIFI_WPA2_PSK);

    /* Malformed: counts that overrun, odd lengths, version 2. */
    static const unsigned cuts[] = {1, 3, 4, 5, 7, 8, 9, 13, 19, 21};
    memset(r, 0, sizeof r);
    memcpy(r, wpa2, sizeof wpa2);
    for (unsigned i = 0; i < sizeof cuts / sizeof *cuts; ++i) {
        b = parse(0x0011, r, cuts[i]);
        CHECK_EQ(b.security, WIFI_UNSUPPORTED);
        CHECK(b.problems & WIFI_BAD_RSN);
    }
    memcpy(r, wpa2, sizeof wpa2);
    r[6] = 9;
    b = parse(0x0011, r, sizeof wpa2);
    CHECK(b.problems & WIFI_BAD_RSN);
    memcpy(r, wpa2, sizeof wpa2);
    r[6] = 0;
    b = parse(0x0011, r, sizeof wpa2);
    CHECK(b.problems & WIFI_BAD_RSN);
    memcpy(r, wpa2, sizeof wpa2);
    r[0] = 2;
    b = parse(0x0011, r, sizeof wpa2);
    CHECK(b.problems & WIFI_BAD_RSN);
    memcpy(r, wpa2, sizeof wpa2);
    memcpy(r + 20, "\x05\0", 2);
    b = parse(0x0011, r, 22);
    CHECK(b.problems & WIFI_BAD_RSN);

    /* A probe response parses the same way. No SSID element: refused. */
    n = beacon(f, 0x0011, wpa2, sizeof wpa2);
    f[0] = WIFI_PROBE_RESPONSE;
    CHECK(wifi_parse_bss(f, n, &b) && b.security == WIFI_WPA2_PSK);
    f[0] = WIFI_PROBE_REQUEST;
    CHECK(!wifi_parse_bss(f, n, &b));
    f[0] = WIFI_BEACON;
    f[36] = 1;
    CHECK(!wifi_parse_bss(f, n, &b));
    /* An SSID longer than 32 octets. */
    n = beacon(f, 0x0011, NULL, 0);
    f[37] = 33;
    CHECK(!wifi_parse_bss(f, n, &b));
    /* A truncated element ends the list but keeps what came before. */
    n = beacon(f, 0x0011, wpa2, sizeof wpa2);
    CHECK(wifi_parse_bss(f, n - 1, &b));
    CHECK(!b.has_rsn && b.security == WIFI_UNSUPPORTED && b.channel == 6);
}

static void management(void)
{
    uint8_t f[512];
    wifi_header_t h;
    unsigned n = wifi_build_probe(f, sizeof f, me, (const uint8_t *)"Sumi", 4, 7);
    CHECK(n > 0 && wifi_parse_header(f, n, &h));
    CHECK_EQ(h.kind, WIFI_PROBE_REQUEST);
    CHECK_EQ(h.sequence, 7 << 4);
    CHECK(!memcmp(h.a2, me, 6));
    CHECK(!memcmp(h.body, "\0\4Sumi\1\x08", 8));
    CHECK(!wifi_build_probe(f, 30, me, (const uint8_t *)"Sumi", 4, 7));
    CHECK(!wifi_build_probe(f, sizeof f, me, f, 33, 7));

    n = wifi_build_auth(f, sizeof f, me, ap, 8);
    CHECK_EQ(n, 30);
    CHECK(wifi_parse_header(f, n, &h) && h.kind == WIFI_AUTH && !memcmp(h.a1, ap, 6));
    unsigned algorithm = 0, sequence = 0, status = 0, aid = 0, reason = 0;
    CHECK(wifi_parse_auth(&h, &algorithm, &sequence, &status));
    CHECK(algorithm == 0 && sequence == 1 && status == 0);
    h.size = 5;
    CHECK(!wifi_parse_auth(&h, &algorithm, &sequence, &status));

    uint8_t bf[256];
    wifi_bss_t bss;
    CHECK(wifi_parse_bss(bf, beacon(bf, 0x0011, wpa2, sizeof wpa2), &bss));
    n = wifi_build_assoc(f, sizeof f, me, &bss, NULL, 9);
    CHECK(n > 0 && wifi_parse_header(f, n, &h) && h.kind == WIFI_ASSOC_REQUEST);
    CHECK(!memcmp(h.body, "\x11\x00\x0a\x00\x00\x04Sumi\x01\x08", 12));
    CHECK(!memcmp(f + n - 22, wifi_rsn_element, 22));
    CHECK(!memcmp(f + n - 22 - 6, "\x32\x04\x30\x48\x60\x6c", 6));
    CHECK(!wifi_build_assoc(f, 40, me, &bss, NULL, 9));
    /* For SAE: our RSN element with the PMKID and BIP, and RSNXE with H2E. */
    static const uint8_t pmkid[16] = {0xa0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 0xaf};
    bss.security = WIFI_WPA3_SAE;
    CHECK(!wifi_build_assoc(f, sizeof f, me, &bss, NULL, 9));
    n = wifi_build_assoc(f, sizeof f, me, &bss, pmkid, 9);
    CHECK(n > 44 && !memcmp(f + n - 44, "\x30\x2a\1\0\0\x0f\xac\4\1\0\0\x0f\xac\4\1\0\0\x0f\xac\x08"
                                        "\xc0\0\1\0\xa0\1\2\3\4\5\6\7\x08\x09\x0a\x0b\x0c\x0d\x0e\xaf"
                                        "\0\x0f\xac\6", 44));
    wifi_rsn_t rsn;
    CHECK(wifi_parse_rsn(f + n - 42, 42, &rsn) && rsn.sae && !rsn.psk && rsn.bip);
    bss.h2e = true;
    unsigned more = wifi_build_assoc(f, sizeof f, me, &bss, pmkid, 9);
    CHECK_EQ(more, n + 3);
    CHECK(!memcmp(f + n, "\xf4\1\x20", 3));
    CHECK(!wifi_build_assoc(f, more - 1, me, &bss, pmkid, 9));
    CHECK_EQ(wifi_build_assoc(f, more, me, &bss, pmkid, 9), more);

    n = wifi_build_sae(f, sizeof f, me, ap, 1, 126, (const uint8_t *)"\x13\0abc", 5, 4);
    CHECK(n == 24 + 6 + 5 && !memcmp(f + 24, "\3\0\1\0\x7e\0\x13\0abc", 11));
    CHECK(!wifi_build_sae(f, 34, me, ap, 1, 0, (const uint8_t *)"\x13\0abc", 5, 4));
    n = wifi_build_sa_query(f, sizeof f, me, ap, WIFI_SA_QUERY_RESPONSE, 0x1234, 4);
    CHECK(n == 28 && f[0] == WIFI_ACTION && !memcmp(f + 24, "\x08\1\x34\x12", 4));
    CHECK(!wifi_build_sa_query(f, 27, me, ap, 0, 0, 4));

    bss.security = WIFI_UNSUPPORTED;
    CHECK(!wifi_build_assoc(f, sizeof f, me, &bss, NULL, 9));
    bss.security = WIFI_OPEN;
    bss.capability = 1;
    n = wifi_build_assoc(f, sizeof f, me, &bss, NULL, 9);
    CHECK(n > 0 && f[n - 1] == 0x6c);

    static const uint8_t response[] = {0x10, 0, 0, 0, 2, 0xaa, 0xbb, 0xcc, 0xdd, 0xee,
                                       2, 0x11, 0x22, 0x33, 0x44, 0x55, 2, 0x11, 0x22, 0x33, 0x44, 0x55,
                                       0, 0, 0x11, 0, 0, 0, 0x05, 0xc0};
    CHECK(wifi_parse_header(response, sizeof response, &h));
    CHECK(wifi_parse_assoc(&h, &status, &aid) && status == 0 && aid == 5);
    CHECK(!wifi_parse_reason(&h, &reason));

    n = wifi_build_deauth(f, sizeof f, me, ap, 3, 1);
    CHECK(wifi_parse_header(f, n, &h) && wifi_parse_reason(&h, &reason) && reason == 3);
    f[0] = WIFI_DISASSOC;
    CHECK(wifi_parse_header(f, n, &h) && wifi_parse_reason(&h, &reason) && reason == 3);
    CHECK(!wifi_parse_header(f, n - 3, &h));
    f[0] = 0xd4; /* ACK, a control frame */
    CHECK(!wifi_parse_header(f, n, &h));
    f[0] = 0x81; /* protocol version 1 */
    CHECK(!wifi_parse_header(f, n, &h));
}

static void data(void)
{
    uint8_t ether[64], f[256], back[256];
    memcpy(ether, ap, 6);
    memcpy(ether + 6, me, 6);
    ether[12] = 0x08;
    ether[13] = 0x00;
    for (unsigned i = 14; i < 64; ++i)
        ether[i] = i;
    unsigned n = wifi_from_ether(f, sizeof f, ap, ether, 64, 3);
    CHECK_EQ(n, 24 + 8 + 50);
    CHECK_EQ(f[0], WIFI_DATA);
    CHECK_EQ(f[1], WIFI_TO_DS);
    CHECK(!memcmp(f + 4, ap, 6) && !memcmp(f + 10, me, 6) && !memcmp(f + 16, ap, 6));
    CHECK(!memcmp(f + 24, "\xaa\xaa\x03\0\0\0\x08\x00", 8));
    CHECK(!wifi_from_ether(f, 60, ap, ether, 64, 3));
    ether[12] = 0x05;
    CHECK(!wifi_from_ether(f, sizeof f, ap, ether, 64, 3));
    ether[12] = 0x08;

    /* The access point's view: from-DS, DA in A1, SA in A3. */
    const uint8_t peer[6] = {0x02, 1, 2, 3, 4, 5};
    uint8_t in[256] = {WIFI_QOS_DATA, WIFI_FROM_DS};
    memcpy(in + 4, me, 6);
    memcpy(in + 10, ap, 6);
    memcpy(in + 16, peer, 6);
    in[24] = 5; /* TID 5 */
    memcpy(in + 26, "\xaa\xaa\x03\0\0\0\x08\x06", 8);
    memset(in + 34, 0x5a, 28);
    wifi_header_t h;
    CHECK(wifi_parse_header(in, 62, &h));
    CHECK_EQ(h.tid, 5);
    CHECK_EQ(h.header, 26);
    n = wifi_to_ether(&h, h.body, h.size, back, sizeof back);
    CHECK_EQ(n, 14 + 28);
    CHECK(!memcmp(back, me, 6) && !memcmp(back + 6, peer, 6) && back[12] == 8 && back[13] == 6);
    CHECK(!wifi_to_ether(&h, h.body, h.size, back, 40));
    in[24] = 0x85; /* A-MSDU present */
    CHECK(wifi_parse_header(in, 62, &h) && !wifi_to_ether(&h, h.body, h.size, back, sizeof back));
    in[24] = 5;
    in[1] = WIFI_FROM_DS | WIFI_ORDER; /* HT control follows QoS */
    CHECK(wifi_parse_header(in, 62, &h) && h.header == 30);
    in[1] = WIFI_TO_DS;
    CHECK(wifi_parse_header(in, 62, &h) && !wifi_to_ether(&h, h.body, h.size, back, sizeof back));
    in[1] = WIFI_TO_DS | WIFI_FROM_DS;
    CHECK(!wifi_parse_header(in, 62, &h));
    in[1] = WIFI_FROM_DS | WIFI_MORE_FRAGMENTS;
    CHECK(wifi_parse_header(in, 62, &h) && !wifi_to_ether(&h, h.body, h.size, back, sizeof back));
    in[1] = WIFI_FROM_DS;
    in[26] = 0x42; /* plain 802.2 LLC */
    CHECK(wifi_parse_header(in, 62, &h) && !wifi_to_ether(&h, h.body, h.size, back, sizeof back));
    CHECK(!wifi_parse_header(in, 25, &h));
    CHECK(wifi_parse_header(in, 26, &h) && h.size == 0 &&
          !wifi_to_ether(&h, h.body, h.size, back, sizeof back));
}

static uint32_t seed = 12345;

static unsigned next(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 16;
}

static unsigned parsed, headers;

static void fuzz(const uint8_t *f, unsigned n)
{
    wifi_header_t h;
    wifi_bss_t bss;
    wifi_rsn_t rsn;
    unsigned a = 0, b = 0, c = 0;
    uint8_t out[WIFI_ETHER_MAX + 64];
    parsed += wifi_parse_bss(f, n, &bss);
    wifi_parse_rsn(f, n, &rsn);
    if (wifi_parse_header(f, n, &h)) {
        ++headers;
        CHECK(h.header + h.size == n);
        wifi_parse_auth(&h, &a, &b, &c);
        wifi_parse_assoc(&h, &a, &b);
        wifi_parse_reason(&h, &a);
        CHECK(wifi_to_ether(&h, h.body, h.size, out, sizeof out) <= sizeof out);
    }
}

static void robustness(void)
{
    /* Every prefix of every valid frame, read from exactly-sized heap copies. */
    uint8_t f[256];
    unsigned n = beacon(f, 0x0011, wpa2, sizeof wpa2);
    for (unsigned len = 0; len <= n; ++len) {
        uint8_t *copy = malloc(len ? len : 1);
        memcpy(copy, f, len);
        fuzz(copy, len);
        free(copy);
    }
    /* Random bytes and random mutations of a valid beacon. */
    for (unsigned round = 0; round < 200000; ++round) {
        unsigned len = next() % 300;
        uint8_t *copy = malloc(len ? len : 1);
        if (round & 1) {
            for (unsigned i = 0; i < len; ++i)
                copy[i] = next();
            if (len)
                copy[0] = (copy[0] & 0xfc) | ((round >> 1) & 1 ? 0 : 8);
        } else {
            unsigned base = len < n ? len : n;
            memcpy(copy, f, base);
            for (unsigned i = base; i < len; ++i)
                copy[i] = next();
            for (unsigned k = next() % 6; k--;)
                if (len)
                    copy[next() % len] = next();
        }
        fuzz(copy, len);
        free(copy);
    }
    CHECK(parsed > 10000 && headers > 100000);
}

int main(void)
{
    beacons();
    management();
    data();
    robustness();
    TEST_END();
}
