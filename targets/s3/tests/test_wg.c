/* The WireGuard client in ../wg against published vectors and against the
 * scripted peer on OpenSSL (wg_peer.c), on virtual time:
 *
 * - BLAKE2s: RFC 7693 appendix B ("abc") and the appendix E self-test,
 *   then keyed and plain hashes, HMAC-BLAKE2s and the KDF against
 *   OpenSSL's BLAKE2SMAC, HMAC and HKDF.
 * - HChaCha20: draft-irtf-cfrg-xchacha-03, section 2.2.1, and OpenSSL.
 * - Both handshake roles and data both ways, then one break at a time:
 *   a flipped byte in each message, the same flip with mac1 made valid
 *   again, a wrong static key, a wrong pre-shared key, a replayed
 *   initiation, an old timestamp, a flood, a low-order point, data out of
 *   the window, replayed, truncated, flipped or too old, and the cookie
 *   reply path.
 * - The timers of the whitepaper, section 6. */
#include "test.h"
#include "../wg/blake2s.h"
#include "../wg/wg.h"
#include "wg_peer.h"
#include <openssl/rand.h>
#include <string.h>

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

static void hex(uint8_t *out, const char *s)
{
    for (size_t i = 0; s[2 * i]; ++i) {
        unsigned v;
        REQUIRE(sscanf(s + 2 * i, "%2x", &v) == 1);
        out[i] = (uint8_t)v;
    }
}

/* RFC 7693 appendix E. */
static void sequence(uint8_t *out, size_t n, uint32_t seed)
{
    uint32_t a = 0xdead4bad * seed, b = 1;
    for (size_t i = 0; i < n; ++i) {
        uint32_t t = a + b;
        a = b;
        b = t;
        out[i] = (uint8_t)(t >> 24);
    }
}

static void blake2s_vectors(void)
{
    uint8_t out[32], want[32];
    blake2s_hash2(out, "abc", 3, NULL, 0);
    hex(want, "508c5e8c327c14e2e1a72ba34eeb452f37458b209ed63a294d999b4c86675982");
    CHECK(!memcmp(out, want, 32));

    static const size_t lengths[] = {16, 20, 28, 32}, inputs[] = {0, 3, 64, 65, 255, 1024};
    uint8_t in[1024], key[32], md[32];
    blake2s_t grand, one;
    blake2s_begin(&grand, 32, NULL, 0);
    for (size_t i = 0; i < 4; ++i) {
        for (size_t j = 0; j < 6; ++j) {
            sequence(in, inputs[j], (uint32_t)inputs[j]);
            blake2s_begin(&one, lengths[i], NULL, 0);
            blake2s_add(&one, in, inputs[j]);
            blake2s_end(&one, md);
            blake2s_add(&grand, md, lengths[i]);
            sequence(key, lengths[i], (uint32_t)lengths[i]);
            blake2s_begin(&one, lengths[i], key, lengths[i]);
            blake2s_add(&one, in, inputs[j]);
            blake2s_end(&one, md);
            blake2s_add(&grand, md, lengths[i]);
        }
    }
    blake2s_end(&grand, out);
    hex(want, "6a411f08ce25adcdfb02aba641451cec53c598b24f4fc787fbdc88797f4c1dfe");
    CHECK(!memcmp(out, want, 32));

    /* Against OpenSSL: every key size, output sizes, lengths around the
     * block, data fed in odd pieces. */
    uint8_t data[300], mine[32], theirs[32];
    REQUIRE(RAND_bytes(data, sizeof data) == 1 && RAND_bytes(key, 32) == 1);
    for (size_t n = 0; n <= sizeof data; n += n < 140 ? 1 : 37) {
        for (size_t k = 1; k <= 32; k += 31) {
            size_t size = n % 32 + 1;
            blake2s_begin(&one, size, key, k);
            for (size_t at = 0; at < n; at += 7)
                blake2s_add(&one, data + at, n - at < 7 ? n - at : 7);
            blake2s_end(&one, mine);
            peer_blake2s(key, k, size, data, n, theirs);
            CHECK(!memcmp(mine, theirs, size));
        }
        blake2s_hmac(mine, key, 32, data, n);
        peer_hmac(key, 32, data, n, theirs);
        CHECK(!memcmp(mine, theirs, 32));
        blake2s_hmac(mine, data, n > 100 ? 100 : n, key, 32);
        peer_hmac(data, n > 100 ? 100 : n, key, 32, theirs);
        CHECK(!memcmp(mine, theirs, 32));
        if (n) {
            uint8_t t[96], h[96];
            blake2s_kdf(key, data, n, t, t + 32, t + 64);
            peer_hkdf(key, data, n, h, sizeof h);
            CHECK(!memcmp(t, h, 96));
        }
    }
}

static void chacha_vectors(void)
{
    uint8_t key[32], nonce[24], out[32], want[32], theirs[32];
    hex(key, "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    hex(nonce, "000000090000004a0000000031415927");
    hex(want, "82413b4227b27bfed30e42508a877d73a0f9e4d58a74a853c12ec41326d3ecdc");
    wg_hchacha(key, nonce, out);
    CHECK(!memcmp(out, want, 32));
    for (int i = 0; i < 50; ++i) {
        REQUIRE(RAND_bytes(key, 32) == 1 && RAND_bytes(nonce, 24) == 1);
        wg_hchacha(key, nonce, out);
        peer_hchacha(key, nonce, theirs);
        CHECK(!memcmp(out, theirs, 32));
    }
    uint8_t text[40] = "a cookie and some more", copy[40], tag[16];
    memcpy(copy, text, sizeof text);
    wg_xseal(key, nonce, (const uint8_t *)"aad", 3, text, sizeof text, tag);
    CHECK(memcmp(text, copy, sizeof text));
    CHECK(!wg_xopen(key, nonce, (const uint8_t *)"aae", 3, text, sizeof text, tag));
    CHECK(wg_xopen(key, nonce, (const uint8_t *)"aad", 3, text, sizeof text, tag));
    CHECK(!memcmp(text, copy, sizeof text));
}

static void base64(void)
{
    uint8_t key[32], back[32];
    char text[45];
    for (int i = 0; i < 20; ++i) {
        REQUIRE(RAND_bytes(key, 32) == 1);
        peer_base64(key, text);
        CHECK(wg_key_decode(text, back) && !memcmp(key, back, 32));
    }
    CHECK(!wg_key_decode("", back));
    CHECK(!wg_key_decode("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", back));
    CHECK(!wg_key_decode("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB=", back)); /* stray low bits */
    CHECK(!wg_key_decode("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA*=", back));
    CHECK(wg_key_decode("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAE=", back) && back[31] == 1);
}

/* The engine's side of the wire. */
typedef struct {
    uint8_t data[256];
    size_t size;
} msg_t;
static msg_t sent[64];
static unsigned sent_n;
static int64_t clock_us = 1767225600000000; /* 2026-01-01 */

static void sink(void *context, const uint8_t *data, size_t size)
{
    (void)context;
    REQUIRE(size <= sizeof sent[0].data && sent_n < 64);
    memcpy(sent[sent_n].data, data, size);
    sent[sent_n++].size = size;
}

static void random_bytes(void *out, size_t size)
{
    REQUIRE(RAND_bytes(out, (int)size) == 1);
}

static int64_t utc(void)
{
    return clock_us;
}

static const wg_ops_t ops = {sink, random_bytes, utc, NULL};

typedef struct {
    wg_t w;
    peer_t p;
    uint32_t now;
} pair_t;

/* Run the ladder to its end, a small budget at a time. */
static void settle(pair_t *t)
{
    unsigned i = 0;
    do
        wg_tick(&t->w, t->now, 61);
    while (t->w.work && ++i < 1000);
    if (t->w.work)
        printf("stage %u\n", t->w.work);
    REQUIRE(!t->w.work);
}

static void advance(pair_t *t, uint32_t ms)
{
    t->now += ms;
    clock_us += (int64_t)ms * 1000;
    settle(t);
}

static msg_t take(void)
{
    REQUIRE(sent_n > 0);
    msg_t m = sent[0];
    memmove(sent, sent + 1, (sent_n - 1) * sizeof *sent);
    --sent_n;
    return m;
}

static unsigned count_type(unsigned type)
{
    unsigned n = 0;
    for (unsigned i = 0; i < sent_n; ++i)
        n += sent[i].data[0] == type;
    return n;
}

static void setup(pair_t *t, uint16_t keepalive, bool psk)
{
    memset(t, 0, sizeof *t);
    sent_n = 0;
    t->now = 0xfffff000u; /* the clock wraps during the run */
    uint8_t secret[32];
    peer_keys(secret, t->p.peer);
    peer_keys(t->p.secret, t->p.public_key);
    if (psk)
        random_bytes(t->p.psk, 32);
    random_bytes(t->p.cookie, 16);
    wg_start(&t->w, &ops, secret, t->p.public_key, psk ? t->p.psk : NULL, keepalive, t->now);
    settle(t);
}

static int deliver(pair_t *t, msg_t *m)
{
    uint8_t *plain;
    int r = wg_receive(&t->w, t->now, m->data, m->size, &plain);
    settle(t);
    return r;
}

/* The engine initiates and the peer answers. */
static bool connect_initiator(pair_t *t)
{
    REQUIRE(sent_n == 1 && sent[0].size == 148);
    msg_t init = take(), resp;
    int n = peer_respond(&t->p, init.data, init.size, resp.data);
    if (n != 92)
        return false;
    resp.size = 92;
    CHECK_EQ(deliver(t, &resp), WG_OK);
    if (t->w.last_result != WG_OK)
        return false;
    /* A keepalive confirms the session. */
    msg_t k = take();
    uint8_t plain[64];
    CHECK_EQ(peer_open(&t->p, k.data, k.size, plain), 0);
    return wg_up(&t->w, t->now);
}

static void exchange(pair_t *t)
{
    uint8_t buf[WG_HEAD + 100 + WG_TAIL], plain[200];
    for (unsigned n = 0; n <= 100; n += 25) {
        memset(buf + WG_HEAD, (int)n, n);
        size_t size = wg_seal(&t->w, t->now, buf, n);
        CHECK_EQ(size, WG_HEAD + (n + 15) / 16 * 16 + 16);
        CHECK_EQ(peer_open(&t->p, buf, size, plain), (int)((n + 15) / 16 * 16));
        CHECK(!n || (plain[0] == n && plain[n - 1] == n));
        msg_t m;
        memset(plain, 0x5a, n);
        m.size = peer_seal(&t->p, plain, n, m.data);
        uint8_t *got;
        int r = wg_receive(&t->w, t->now, m.data, m.size, &got);
        CHECK_EQ(r, (int)((n + 15) / 16 * 16));
        CHECK(!n || (got && got[0] == 0x5a && got[n - 1] == 0x5a));
    }
}

static void initiator(void)
{
    pair_t t;
    setup(&t, 0, true);
    CHECK(connect_initiator(&t));
    CHECK_EQ(t.w.handshakes, 1);
    exchange(&t);
}

/* Every byte of the response flipped, then the ephemeral key and the
 * empty payload flipped with mac1 made valid again. mac2 is only checked
 * by a responder under load, which this client never is. */
static void response_breaks(void)
{
    pair_t t;
    setup(&t, 0, false);
    msg_t init = take(), good;
    REQUIRE(peer_respond(&t.p, init.data, init.size, good.data) == 92);
    good.size = 92;
    for (size_t i = 0; i < 76; ++i) {
        msg_t m = good;
        m.data[i] ^= 0xff;
        CHECK(deliver(&t, &m) != WG_OK);
    }
    for (size_t i = 12; i < 60; ++i) {
        msg_t m = good;
        m.data[i] ^= 0x01;
        peer_restamp(t.w.public_key, m.data, m.size);
        CHECK_EQ(deliver(&t, &m), WG_OK);
        CHECK(t.w.last_result == WG_DROP_AUTH || t.w.last_result == WG_DROP_POINT);
        CHECK(!wg_up(&t.w, t.now));
    }
    CHECK_EQ(sent_n, 0);
    /* The initiation still waits: the real response completes it. */
    CHECK_EQ(deliver(&t, &good), WG_OK);
    CHECK_EQ(t.w.last_result, WG_OK);
    CHECK(wg_up(&t.w, t.now));
    /* The same response again finds no handshake. */
    CHECK_EQ(deliver(&t, &good), WG_DROP_INDEX);
}

static void wrong_keys(void)
{
    /* The peer answers with another pre-shared key. */
    pair_t t;
    setup(&t, 0, true);
    t.p.wrong_psk = true;
    msg_t init = take(), resp;
    REQUIRE(peer_respond(&t.p, init.data, init.size, resp.data) == 92);
    resp.size = 92;
    CHECK_EQ(deliver(&t, &resp), WG_OK);
    CHECK_EQ(t.w.last_result, WG_DROP_AUTH);
    CHECK(!wg_up(&t.w, t.now));

    /* A peer that expects another client refuses the initiation. */
    setup(&t, 0, false);
    random_bytes(t.p.peer, 32);
    init = take();
    CHECK_EQ(peer_respond(&t.p, init.data, init.size, resp.data), -1);

    /* A responder with another static key cannot even make mac1, and with
     * our mac1 key but its own static key cannot decrypt. */
    setup(&t, 0, false);
    peer_t other = t.p;
    peer_keys(other.secret, other.public_key);
    init = take();
    CHECK_EQ(peer_respond(&other, init.data, init.size, resp.data), -1);
}

static msg_t initiation_from(peer_t *p, uint64_t seconds)
{
    msg_t m;
    uint8_t stamp[12];
    peer_tai64n(seconds, 0, stamp);
    m.size = peer_initiate(p, stamp, m.data);
    return m;
}

/* The peer initiates. Its first data message confirms the session. */
static void responder(void)
{
    pair_t t;
    setup(&t, 0, true);
    take(); /* our own initiation, never answered */
    msg_t init = initiation_from(&t.p, 1767225600);
    CHECK_EQ(deliver(&t, &init), WG_OK);
    CHECK_EQ(t.w.last_result, WG_OK);
    REQUIRE(sent_n == 1 && sent[0].size == 92);
    msg_t resp = take();
    CHECK(peer_consume(&t.p, resp.data, resp.size));
    CHECK(!wg_up(&t.w, t.now)); /* not before confirmation */
    msg_t data;
    data.size = peer_seal(&t.p, NULL, 0, data.data);
    CHECK_EQ(deliver(&t, &data), 0);
    CHECK(wg_up(&t.w, t.now));
    CHECK(!t.w.retry_on); /* the handshake is complete */
    exchange(&t);

    /* The same initiation again: a replay. */
    advance(&t, 100);
    CHECK_EQ(deliver(&t, &init), WG_OK);
    CHECK_EQ(t.w.last_result, WG_DROP_REPLAY);
    CHECK_EQ(sent_n, 0);
    /* A fresh one with an older timestamp. */
    msg_t old = initiation_from(&t.p, 1767225599);
    CHECK_EQ(deliver(&t, &old), WG_OK);
    CHECK_EQ(t.w.last_result, WG_DROP_REPLAY);
    CHECK_EQ(sent_n, 0);
    /* Every byte flipped. */
    msg_t next = initiation_from(&t.p, 1767225700);
    for (size_t i = 0; i < 132; ++i) {
        msg_t m = next;
        m.data[i] ^= 0xff;
        CHECK(deliver(&t, &m) != WG_OK);
    }
    /* The ephemeral key and both sealed fields flipped, mac1 valid again. */
    for (size_t i = 8; i < 116; ++i) {
        msg_t m = next;
        m.data[i] ^= 0x10;
        peer_restamp(t.w.public_key, m.data, m.size);
        advance(&t, WG_FLOOD);
        CHECK_EQ(deliver(&t, &m), WG_OK);
        CHECK(t.w.last_result != WG_OK);
        CHECK_EQ(sent_n, 0);
    }
    /* A low-order ephemeral key. */
    msg_t low = next;
    memset(low.data + 8, 0, 32);
    peer_restamp(t.w.public_key, low.data, low.size);
    advance(&t, WG_FLOOD);
    CHECK_EQ(deliver(&t, &low), WG_OK);
    CHECK_EQ(t.w.last_result, WG_DROP_POINT);
    /* The real one is still good, but not twice within WG_FLOOD ms. */
    advance(&t, WG_FLOOD);
    CHECK_EQ(deliver(&t, &next), WG_OK);
    CHECK_EQ(t.w.last_result, WG_OK);
    take();
    msg_t quick = initiation_from(&t.p, 1767225800);
    CHECK_EQ(deliver(&t, &quick), WG_DROP_FLOOD);

    /* A client that is not our peer: right mac1, wrong static key. */
    peer_t stranger = t.p;
    peer_keys(stranger.secret, stranger.public_key);
    msg_t foreign = initiation_from(&stranger, 1767225900);
    advance(&t, WG_FLOOD);
    CHECK_EQ(deliver(&t, &foreign), WG_OK);
    CHECK_EQ(t.w.last_result, WG_DROP_PEER);
    CHECK_EQ(sent_n, 0);

    /* Wrong pre-shared key: our response does not check out there. */
    advance(&t, WG_FLOOD);
    msg_t again = initiation_from(&t.p, 1767226000);
    CHECK_EQ(deliver(&t, &again), WG_OK);
    resp = take();
    t.p.wrong_psk = true;
    CHECK(!peer_consume(&t.p, resp.data, resp.size));
}

static void data_breaks(void)
{
    pair_t t;
    setup(&t, 0, false);
    REQUIRE(connect_initiator(&t));
    static msg_t m[WG_WINDOW + 10];
    uint8_t plain[16] = "packet", *got;
    for (unsigned i = 0; i < WG_WINDOW + 10; ++i)
        m[i].size = peer_seal(&t.p, plain, sizeof plain, m[i].data);
    msg_t copy = m[3];
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, copy.size, &got), 16);
    copy = m[3];
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, copy.size, &got), WG_DROP_COUNTER); /* replay */
    copy = m[WG_WINDOW + 5];
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, copy.size, &got), 16);
    copy = m[2]; /* behind the window now, its bit cleared */
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, copy.size, &got), WG_DROP_COUNTER);
    copy = m[WG_WINDOW - 1]; /* inside it, never seen */
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, copy.size, &got), 16);
    copy = m[WG_WINDOW + 1];
    copy.size -= 1; /* truncated */
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, copy.size, &got), WG_DROP_AUTH);
    copy = m[WG_WINDOW + 1];
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, 31, &got), WG_DROP_SIZE);
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, 3, &got), WG_DROP_SIZE);
    for (size_t i = 4; i < copy.size; ++i) {
        msg_t f = m[WG_WINDOW + 1];
        f.data[i] ^= 0x04;
        int r = wg_receive(&t.w, t.now, f.data, f.size, &got);
        CHECK(r == WG_DROP_INDEX || r == WG_DROP_AUTH || r == WG_DROP_COUNTER);
    }
    copy = m[WG_WINDOW + 1]; /* the flips above did not mark it */
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, copy.size, &got), 16);
    copy = m[WG_WINDOW + 2];
    copy.data[1] = 1; /* reserved bits */
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, copy.size, &got), WG_DROP_SIZE);
    /* An exhausted counter. */
    copy = m[WG_WINDOW + 3];
    memset(copy.data + 8, 0xff, 8);
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, copy.size, &got), WG_DROP_COUNTER);
    /* Too old. */
    t.now += WG_REJECT_AFTER_TIME;
    copy = m[WG_WINDOW + 4];
    CHECK_EQ(wg_receive(&t.w, t.now, copy.data, copy.size, &got), WG_DROP_EXPIRED);
    CHECK(!wg_up(&t.w, t.now));
}

/* The peer is under load: its cookie reply goes into mac2 of the next
 * initiation, after Rekey-Timeout. */
static void cookie(void)
{
    pair_t t;
    setup(&t, 0, false);
    t.p.under_load = true;
    msg_t init = take(), reply, resp;
    REQUIRE(peer_respond(&t.p, init.data, init.size, reply.data) == 64);
    reply.size = 64;
    CHECK_EQ(t.p.cookies, 1);
    for (size_t i = 0; i < 64; ++i) {
        msg_t m = reply;
        m.data[i] ^= 0x20;
        CHECK(deliver(&t, &m) != WG_OK);
    }
    CHECK(!t.w.cookie_valid);
    CHECK_EQ(deliver(&t, &reply), WG_OK);
    CHECK(t.w.cookie_valid);
    CHECK_EQ(sent_n, 0); /* no new initiation before Rekey-Timeout */
    advance(&t, WG_REKEY_TIMEOUT - 1);
    CHECK_EQ(sent_n, 0);
    advance(&t, WG_JITTER + 1);
    REQUIRE(sent_n == 1);
    init = take();
    CHECK_EQ(peer_respond(&t.p, init.data, init.size, resp.data), 92);
    CHECK_EQ(t.p.cookies, 1);
    resp.size = 92;
    CHECK_EQ(deliver(&t, &resp), WG_OK);
    CHECK(wg_up(&t.w, t.now));
    /* A stale cookie is not used. */
    CHECK_EQ(deliver(&t, &reply), WG_DROP_INDEX);
}

static void timers(void)
{
    pair_t t;
    setup(&t, 0, false);
    /* Unanswered: an initiation every Rekey-Timeout plus jitter, for
     * Rekey-Attempt-Time, then silence. */
    take();
    uint32_t start = t.now, last = t.now;
    unsigned tries = 1;
    for (unsigned ms = 0; ms < 120000; ms += 50) {
        advance(&t, 50);
        while (sent_n) {
            msg_t m = take();
            CHECK_EQ(m.size, 148);
            CHECK(t.now - last >= WG_REKEY_TIMEOUT && t.now - last <= WG_REKEY_TIMEOUT + WG_JITTER + 50);
            last = t.now;
            ++tries;
        }
    }
    CHECK(tries >= 17 && tries <= 19);
    CHECK(last - start <= WG_REKEY_ATTEMPT_TIME + WG_REKEY_TIMEOUT + WG_JITTER);
    /* Data asks again. */
    uint8_t buf[WG_HEAD + 32 + WG_TAIL];
    CHECK_EQ(wg_seal(&t.w, t.now, buf, 20), 0);
    settle(&t);
    CHECK_EQ(count_type(WG_INITIATION), 1);
    /* With the clock stood still the timestamps still grow: the peer
     * refuses one that is not newer. */
    clock_us = 1767225600000000;
    CHECK(connect_initiator(&t));
    uint8_t first[12];
    memcpy(first, t.p.greatest, 12);

    /* Passive keepalive: data in, nothing out for Keepalive-Timeout. */
    msg_t m;
    uint8_t *got, plain[64];
    m.size = peer_seal(&t.p, (const uint8_t *)"0123456789abcdef", 16, m.data);
    CHECK_EQ(wg_receive(&t.w, t.now, m.data, m.size, &got), 16);
    advance(&t, WG_KEEPALIVE_TIMEOUT - 10);
    CHECK_EQ(sent_n, 0);
    advance(&t, 20);
    REQUIRE(sent_n == 1);
    m = take();
    CHECK_EQ(peer_open(&t.p, m.data, m.size, plain), 0);

    /* Data out and nothing back for Keepalive-Timeout + Rekey-Timeout. */
    size_t n = wg_seal(&t.w, t.now, buf, 20);
    CHECK(n > 0);
    advance(&t, WG_KEEPALIVE_TIMEOUT + WG_REKEY_TIMEOUT - 10);
    CHECK_EQ(sent_n, 0);
    advance(&t, 20);
    REQUIRE(sent_n == 1 && sent[0].size == 148);
    m = take();
    msg_t resp;
    clock_us = 1767225600000000; /* still standing */
    REQUIRE(peer_respond(&t.p, m.data, m.size, resp.data) == 92);
    CHECK(memcmp(t.p.greatest, first, 12) > 0);
    resp.size = 92;
    CHECK_EQ(deliver(&t, &resp), WG_OK);
    CHECK_EQ(t.w.handshakes, 2);
    m = take(); /* the keepalive */
    CHECK_EQ(peer_open(&t.p, m.data, m.size, plain), 0);
    /* The previous session still opens what was in flight. */
    CHECK(t.w.previous.valid);

    /* Rekey-After-Time: data still goes out on the old session while a
     * new initiation leaves. */
    advance(&t, WG_REKEY_AFTER_TIME);
    sent_n = 0;
    n = wg_seal(&t.w, t.now, buf, 20);
    CHECK(n > 0);
    settle(&t);
    CHECK_EQ(count_type(WG_INITIATION), 1);
    /* Reject-After-Time: nothing goes out on it. */
    advance(&t, WG_REJECT_AFTER_TIME - WG_REKEY_AFTER_TIME);
    CHECK(!wg_up(&t.w, t.now));
    CHECK_EQ(wg_seal(&t.w, t.now, buf, 20), 0);
    /* Three times Reject-After-Time after the last handshake: keys gone. */
    advance(&t, 2 * WG_REJECT_AFTER_TIME + 10);
    CHECK(!t.w.current.valid && !t.w.previous.valid);
    uint8_t zero[32] = {0};
    CHECK(!memcmp(t.w.current.send, zero, 32));

    /* Persistent keepalive every 25 s of quiet. */
    setup(&t, 25, false);
    REQUIRE(connect_initiator(&t));
    advance(&t, 24990);
    CHECK_EQ(sent_n, 0);
    advance(&t, 20);
    REQUIRE(sent_n == 1);
    m = take();
    CHECK_EQ(peer_open(&t.p, m.data, m.size, plain), 0);
    advance(&t, 25000);
    CHECK_EQ(sent_n, 1);
    wg_stop(&t.w);
    CHECK(!memcmp(t.w.secret, zero, 32) && !t.w.current.valid);
}

/* The ladder is never run in one go: every tick does at most its budget. */
static void stepping(void)
{
    pair_t t;
    memset(&t, 0, sizeof t);
    sent_n = 0;
    uint8_t secret[32];
    peer_keys(secret, t.p.peer);
    peer_keys(t.p.secret, t.p.public_key);
    wg_start(&t.w, &ops, secret, t.p.public_key, NULL, 0, 0);
    unsigned ticks = 0;
    while (!sent_n && ticks < 10000) {
        CHECK_EQ(wg_due(&t.w, 0), 0);
        wg_tick(&t.w, 0, 16);
        ++ticks;
    }
    /* Four scalar multiplications of 510 steps before the first message:
     * our public key, the static-static secret, the ephemeral key, es. */
    CHECK(ticks >= 4 * 510 / 16 && ticks <= 4 * 510 / 16 + 4);
    if (ticks < 4 * 510 / 16 || ticks > 4 * 510 / 16 + 4)
        printf("ticks %u\n", ticks);
    CHECK(wg_due(&t.w, 0) > 0);
}

int main(void)
{
    blake2s_vectors();
    chacha_vectors();
    base64();
    stepping();
    initiator();
    response_breaks();
    wrong_keys();
    responder();
    data_breaks();
    cookie();
    timers();
    TEST_END();
}
