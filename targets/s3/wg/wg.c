/* WireGuard for one peer, after the whitepaper (wireguard.com/papers/wireguard.pdf)
 * and the protocol page (wireguard.com/protocol). Section numbers below
 * are the whitepaper's. */
#include "wg.h"
#include "blake2s.h"
#include <string.h>

static const char construction[] = "Noise_IKpsk2_25519_ChaChaPoly_BLAKE2s";
static const char identifier[] = "WireGuard v1 zx2c4 Jason@zx2c4.com";
static const char label_mac1[] = "mac1----";
static const char label_cookie[] = "cookie--";
static const uint8_t base[32] = {9};
static const uint8_t zero12[12];

/* The stages the ladder runs for. */
enum {
    IDLE,
    SETUP_PUBLIC, /* our public key */
    SETUP_SS,     /* DH(our static, peer static), used by both roles */
    I_PUBLIC,     /* initiator: the ephemeral public key */
    I_ES,         /* initiator: DH(ephemeral, peer static) */
    C_EE,         /* initiator, consuming a response: DH(ephemeral, peer ephemeral) */
    C_SE,         /* initiator, consuming a response: DH(static, peer ephemeral) */
    R_ES,         /* responder, consuming an initiation: DH(static, peer ephemeral) */
    R_PUBLIC,     /* responder: the ephemeral public key */
    R_EE,         /* responder: DH(ephemeral, peer ephemeral) */
    R_SE,         /* responder: DH(ephemeral, peer static) */
};

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put_le32(uint8_t *p, uint32_t v)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(v >> 8 * i);
}

static uint64_t le64(const uint8_t *p)
{
    return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}

static void put_le64(uint8_t *p, uint64_t v)
{
    put_le32(p, (uint32_t)v);
    put_le32(p + 4, (uint32_t)(v >> 32));
}

static bool due(uint32_t now, uint32_t at)
{
    return (int32_t)(now - at) >= 0;
}

static bool equal(const uint8_t *a, const uint8_t *b, size_t n)
{
    return tls_equal(a, b, n);
}

/* Section 5.4: AEAD(key, counter, plain, aad), ChaCha20-Poly1305 with
 * 32 zero bits and the 64-bit little-endian counter as its nonce. */
static void nonce_of(uint8_t nonce[12], uint64_t counter)
{
    memset(nonce, 0, 4);
    put_le64(nonce + 4, counter);
}

/* HChaCha20 from the ChaCha20 block: the block adds the input state to
 * the rounds' output, so subtracting the known input words gives the
 * rounds' words 0 to 3 and 12 to 15. */
void wg_hchacha(const uint8_t key[32], const uint8_t nonce[16], uint8_t out[32])
{
    static const char sigma[] = "expand 32-byte k";
    uint8_t block[64];
    tls_chacha_block(key, nonce + 4, le32(nonce), block);
    for (unsigned i = 0; i < 4; ++i) {
        put_le32(out + 4 * i, le32(block + 4 * i) - le32((const uint8_t *)sigma + 4 * i));
        put_le32(out + 16 + 4 * i, le32(block + 48 + 4 * i) - le32(nonce + 4 * i));
    }
    wg_wipe(block, sizeof block);
}

static void xkey(const uint8_t key[32], const uint8_t nonce[24], uint8_t sub[32], uint8_t n12[12])
{
    wg_hchacha(key, nonce, sub);
    memset(n12, 0, 4);
    memcpy(n12 + 4, nonce + 16, 8);
}

bool wg_xopen(const uint8_t key[32], const uint8_t nonce[24], const uint8_t *aad, size_t aad_size,
              uint8_t *text, size_t size, const uint8_t tag[16])
{
    uint8_t sub[32], n12[12];
    xkey(key, nonce, sub, n12);
    bool ok = tls_chacha_open(sub, n12, aad, aad_size, text, size, tag);
    wg_wipe(sub, sizeof sub);
    return ok;
}

void wg_xseal(const uint8_t key[32], const uint8_t nonce[24], const uint8_t *aad, size_t aad_size,
              uint8_t *text, size_t size, uint8_t tag[16])
{
    uint8_t sub[32], n12[12];
    xkey(key, nonce, sub, n12);
    tls_chacha_seal(sub, n12, aad, aad_size, text, size, tag);
    wg_wipe(sub, sizeof sub);
}

bool wg_key_decode(const char *text, uint8_t out[32])
{
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (!text || strlen(text) != 44 || text[43] != '=')
        return false;
    uint32_t acc = 0;
    unsigned bits = 0, n = 0;
    for (unsigned i = 0; i < 43; ++i) {
        const char *at = strchr(alphabet, text[i]);
        if (!at || !text[i])
            return false;
        acc = acc << 6 | (uint32_t)(at - alphabet);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    /* 43 characters carry 258 bits: the last two must be zero. */
    return n == 32 && (acc & 3) == 0;
}

/* HASH(LABEL || key), the key of mac1 or of the cookie reply. */
static void labelled(uint8_t out[32], const char *label, const uint8_t key[32])
{
    blake2s_hash2(out, label, 8, key, 32);
}

static void mix_hash(uint8_t h[32], const void *data, size_t size)
{
    blake2s_hash2(h, h, 32, data, size);
}

/* The chaining key and hash before any message, with the responder's
 * static key mixed in (section 5.4.2). */
static void begin_hash(uint8_t ck[32], uint8_t h[32], const uint8_t responder[32])
{
    blake2s_hash2(ck, construction, sizeof construction - 1, NULL, 0);
    blake2s_hash2(h, ck, 32, identifier, sizeof identifier - 1);
    mix_hash(h, responder, 32);
}

static void ladder(wg_t *w, unsigned stage, const uint8_t scalar[32], const uint8_t point[32])
{
    tls_x_start(&w->job, scalar, point);
    w->work = (uint8_t)stage;
}

static uint32_t new_index(wg_t *w)
{
    uint32_t i;
    do
        w->ops.random(&i, sizeof i);
    while (!i || i == w->current.local || i == w->previous.local || i == w->next.local);
    return i;
}

static void wipe_keypair(wg_keypair_t *k)
{
    wg_wipe(k, sizeof *k);
}

static void wipe_handshake(wg_t *w)
{
    wg_wipe(w->ck, sizeof w->ck);
    wg_wipe(w->h, sizeof w->h);
    wg_wipe(w->e, sizeof w->e);
    wg_wipe(w->remote_e, sizeof w->remote_e);
    wg_wipe(w->scratch, sizeof w->scratch);
    w->hs_local = w->hs_remote = 0;
    w->waiting = false;
}

static bool usable(const wg_keypair_t *k, uint32_t now)
{
    return k->valid && now - k->born < WG_REJECT_AFTER_TIME && k->sent < WG_REJECT_AFTER_MESSAGES;
}

bool wg_up(const wg_t *w, uint32_t now)
{
    return usable(&w->current, now);
}

/* Section 5.4.4 and 5.4.7: mac1 over the message up to mac1, mac2 with a
 * cookie under 2 minutes old over the message up to mac2, zero otherwise. */
static void stamp_macs(wg_t *w, uint8_t *msg, size_t size, uint32_t index)
{
    uint8_t key[32];
    labelled(key, label_mac1, w->peer);
    blake2s_mac(msg + size - 32, key, 32, msg, size - 32);
    memcpy(w->last_mac1, msg + size - 32, 16);
    w->last_mac1_index = index;
    if (w->cookie_valid && w->now - w->cookie_at < WG_COOKIE_LIFE)
        blake2s_mac(msg + size - 16, w->cookie, 16, msg, size - 16);
    else
        memset(msg + size - 16, 0, 16);
    wg_wipe(key, sizeof key);
}

static bool mac1_ok(const wg_t *w, const uint8_t *msg, size_t size)
{
    uint8_t key[32], mac[16];
    labelled(key, label_mac1, w->public_key);
    blake2s_mac(mac, key, 32, msg, size - 32);
    bool ok = equal(mac, msg + size - 32, 16);
    wg_wipe(key, sizeof key);
    return ok;
}

/* TAI64N (section 5.4.2): 2^62 + 10 + seconds, then nanoseconds, big
 * endian. Each stamp is later than the one before. */
static void tai64n(wg_t *w, uint8_t out[12])
{
    int64_t us = w->ops.utc_us();
    if (us <= w->last_stamp)
        us = w->last_stamp + 1;
    w->last_stamp = us;
    uint64_t seconds = UINT64_C(0x400000000000000a) + (uint64_t)(us / 1000000);
    uint32_t nanos = (uint32_t)(us % 1000000) * 1000;
    for (unsigned i = 0; i < 8; ++i)
        out[i] = (uint8_t)(seconds >> (56 - 8 * i));
    for (unsigned i = 0; i < 4; ++i)
        out[8 + i] = (uint8_t)(nanos >> (24 - 8 * i));
}

static void traversal(wg_t *w, uint32_t now)
{
    if (w->keepalive) {
        w->persist_on = true;
        w->persist_at = now + w->keepalive * 1000u;
    }
}

static void send_keepalive(wg_t *w, uint32_t now)
{
    uint8_t msg[WG_HEAD + WG_TAIL];
    size_t n = wg_seal(w, now, msg, 0);
    if (n)
        w->ops.send(w->ops.context, msg, n);
}

/* Start an initiation if none is computing and the last went out at
 * least Rekey-Timeout ago (section 6.1). Otherwise remember the wish. */
static void initiate(wg_t *w, uint32_t now)
{
    w->wanted = true;
    if (!w->ready || w->work != IDLE || (w->sent_initiation && now - w->last_initiation < WG_REKEY_TIMEOUT))
        return;
    if (!w->retry_on)
        w->attempt_start = now;
    w->wanted = false;
    w->ops.random(w->e, 32);
    ladder(w, I_PUBLIC, w->e, base);
}

/* Section 5.4.2, after DH(ephemeral, peer static). */
static void send_initiation(wg_t *w, const uint8_t es[32], uint32_t now)
{
    uint8_t msg[WG_INITIATION_SIZE] = {WG_INITIATION}, key[32];
    const uint8_t *ephemeral = w->scratch;
    w->hs_local = new_index(w);
    put_le32(msg + 4, w->hs_local);
    begin_hash(w->ck, w->h, w->peer);
    blake2s_kdf(w->ck, ephemeral, 32, w->ck, NULL, NULL);
    memcpy(msg + 8, ephemeral, 32);
    mix_hash(w->h, msg + 8, 32);
    blake2s_kdf(w->ck, es, 32, w->ck, key, NULL);
    memcpy(msg + 40, w->public_key, 32);
    tls_chacha_seal(key, zero12, w->h, 32, msg + 40, 32, msg + 72);
    mix_hash(w->h, msg + 40, 48);
    blake2s_kdf(w->ck, w->ss, 32, w->ck, key, NULL);
    tai64n(w, msg + 88);
    tls_chacha_seal(key, zero12, w->h, 32, msg + 88, 12, msg + 100);
    mix_hash(w->h, msg + 88, 28);
    stamp_macs(w, msg, sizeof msg, w->hs_local);
    wg_wipe(key, sizeof key);
    w->waiting = true;
    w->sent_initiation = true;
    w->last_initiation = now;
    uint16_t jitter;
    w->ops.random(&jitter, sizeof jitter);
    w->retry_on = true;
    w->retry_at = now + WG_REKEY_TIMEOUT + jitter % WG_JITTER;
    w->ops.send(w->ops.context, msg, sizeof msg);
}

static void derive(wg_keypair_t *k, const uint8_t ck[32], bool initiator, uint32_t local, uint32_t remote,
                   uint32_t now)
{
    wipe_keypair(k);
    if (initiator)
        blake2s_kdf(ck, NULL, 0, k->send, k->receive, NULL);
    else
        blake2s_kdf(ck, NULL, 0, k->receive, k->send, NULL);
    k->local = local;
    k->remote = remote;
    k->born = now;
    k->initiator = initiator;
    k->valid = true;
}

static void completed(wg_t *w, uint32_t now)
{
    w->retry_on = false;
    w->wanted = false;
    w->zero_on = true;
    w->zero_at = now + 3u * WG_REJECT_AFTER_TIME;
    ++w->handshakes;
}

/* Section 5.4.3, the initiator's side, after both DH results. The state
 * of the initiation stays as it was unless the response checks out. */
static void finish_response(wg_t *w, const uint8_t se[32], uint32_t now)
{
    uint8_t ck[32], h[32], tau[32], key[32], tag[16];
    const uint8_t *ee = w->scratch + 32;
    memcpy(ck, w->ck, 32);
    memcpy(h, w->h, 32);
    blake2s_kdf(ck, w->remote_e, 32, ck, NULL, NULL);
    mix_hash(h, w->remote_e, 32);
    blake2s_kdf(ck, ee, 32, ck, NULL, NULL);
    blake2s_kdf(ck, se, 32, ck, NULL, NULL);
    blake2s_kdf(ck, w->psk, 32, ck, tau, key);
    mix_hash(h, tau, 32);
    memcpy(tag, w->scratch, 16);
    uint8_t none[1] = {0};
    bool ok = tls_chacha_open(key, zero12, h, 32, none, 0, tag);
    if (ok) {
        wipe_keypair(&w->previous);
        w->previous = w->current;
        derive(&w->current, ck, true, w->hs_local, w->hs_remote, now);
        wipe_handshake(w);
        completed(w, now);
        w->last_result = WG_OK;
    } else {
        w->last_result = WG_DROP_AUTH;
        memset(w->scratch, 0, sizeof w->scratch);
    }
    wg_wipe(ck, sizeof ck);
    wg_wipe(h, sizeof h);
    wg_wipe(tau, sizeof tau);
    wg_wipe(key, sizeof key);
    if (ok)
        send_keepalive(w, now);
}

/* Section 5.4.2, the responder's side, after DH(static, peer ephemeral):
 * the static key must be the peer's and the timestamp newer than any
 * before. Only then does the handshake state change. */
static bool consume_initiation(wg_t *w, const uint8_t es[32], uint32_t now)
{
    uint8_t ck[32], h[32], key[32], plain[48];
    begin_hash(ck, h, w->public_key);
    blake2s_kdf(ck, w->remote_e, 32, ck, NULL, NULL);
    mix_hash(h, w->remote_e, 32);
    blake2s_kdf(ck, es, 32, ck, key, NULL);
    memcpy(plain, w->scratch, 48);
    int result = WG_DROP_PEER;
    if (tls_chacha_open(key, zero12, h, 32, plain, 32, plain + 32) && equal(plain, w->peer, 32)) {
        mix_hash(h, w->scratch, 48);
        blake2s_kdf(ck, w->ss, 32, ck, key, NULL);
        memcpy(plain, w->scratch + 48, 28);
        result = WG_DROP_AUTH;
        if (tls_chacha_open(key, zero12, h, 32, plain, 12, plain + 12)) {
            result = WG_DROP_REPLAY;
            if (memcmp(plain, w->greatest, 12) > 0) {
                result = WG_OK;
                memcpy(w->greatest, plain, 12);
                mix_hash(h, w->scratch + 48, 28);
                uint32_t remote = w->hs_remote;
                uint8_t ephemeral[32];
                memcpy(ephemeral, w->remote_e, 32);
                wipe_handshake(w);
                memcpy(w->remote_e, ephemeral, 32);
                memcpy(w->ck, ck, 32);
                memcpy(w->h, h, 32);
                w->hs_remote = remote;
                w->consumed = true;
                w->last_consumed = now;
            }
        }
    }
    w->last_result = (int8_t)result;
    wg_wipe(ck, sizeof ck);
    wg_wipe(h, sizeof h);
    wg_wipe(key, sizeof key);
    wg_wipe(plain, sizeof plain);
    return result == WG_OK;
}

/* Section 5.4.3, the responder's side, after all three DH results. */
static void send_response(wg_t *w, const uint8_t se[32], uint32_t now)
{
    uint8_t msg[WG_RESPONSE_SIZE] = {WG_RESPONSE}, tau[32], key[32];
    const uint8_t *ephemeral = w->scratch, *ee = w->scratch + 32;
    w->hs_local = new_index(w);
    put_le32(msg + 4, w->hs_local);
    put_le32(msg + 8, w->hs_remote);
    blake2s_kdf(w->ck, ephemeral, 32, w->ck, NULL, NULL);
    memcpy(msg + 12, ephemeral, 32);
    mix_hash(w->h, msg + 12, 32);
    blake2s_kdf(w->ck, ee, 32, w->ck, NULL, NULL);
    blake2s_kdf(w->ck, se, 32, w->ck, NULL, NULL);
    blake2s_kdf(w->ck, w->psk, 32, w->ck, tau, key);
    mix_hash(w->h, tau, 32);
    tls_chacha_seal(key, zero12, w->h, 32, msg + 44, 0, msg + 44);
    mix_hash(w->h, msg + 44, 16);
    stamp_macs(w, msg, sizeof msg, w->hs_local);
    /* The new session waits as next until the initiator's first data
     * message confirms it (section 5.4.6). */
    derive(&w->next, w->ck, false, w->hs_local, w->hs_remote, now);
    w->zero_on = true;
    w->zero_at = now + 3u * WG_REJECT_AFTER_TIME;
    wipe_handshake(w);
    wg_wipe(tau, sizeof tau);
    wg_wipe(key, sizeof key);
    w->last_result = WG_OK;
    w->ops.send(w->ops.context, msg, sizeof msg);
    traversal(w, now);
}

/* A ladder ended: take its result and go on. */
static void stage_done(wg_t *w, unsigned stage, bool ok, const uint8_t out[32], uint32_t now)
{
    if (!ok) {
        /* An all-zero secret: a low-order point from the peer or the file.
         * A setup that fails leaves the engine not ready. A bad response
         * or initiation leaves our own initiation waiting. */
        w->last_result = WG_DROP_POINT;
        if (stage == R_EE || stage == R_SE)
            wipe_handshake(w);
        return;
    }
    switch (stage) {
    case SETUP_PUBLIC:
        memcpy(w->public_key, out, 32);
        ladder(w, SETUP_SS, w->secret, w->peer);
        return;
    case SETUP_SS:
        memcpy(w->ss, out, 32);
        w->ready = true;
        initiate(w, now);
        return;
    case I_PUBLIC:
        memcpy(w->scratch, out, 32);
        ladder(w, I_ES, w->e, w->peer);
        return;
    case I_ES:
        send_initiation(w, out, now);
        return;
    case C_EE:
        memcpy(w->scratch + 32, out, 32);
        ladder(w, C_SE, w->secret, w->remote_e);
        return;
    case C_SE:
        finish_response(w, out, now);
        return;
    case R_ES:
        if (consume_initiation(w, out, now)) {
            w->ops.random(w->e, 32);
            ladder(w, R_PUBLIC, w->e, base);
        }
        return;
    case R_PUBLIC:
        memcpy(w->scratch, out, 32);
        ladder(w, R_EE, w->e, w->remote_e);
        return;
    case R_EE:
        memcpy(w->scratch + 32, out, 32);
        ladder(w, R_SE, w->e, w->peer);
        return;
    case R_SE:
        send_response(w, out, now);
        return;
    }
}

void wg_start(wg_t *w, const wg_ops_t *ops, const uint8_t secret[32], const uint8_t peer[32],
              const uint8_t *psk, uint16_t keepalive, uint32_t now)
{
    wg_wipe(w, sizeof *w);
    w->ops = *ops;
    memcpy(w->secret, secret, 32);
    memcpy(w->peer, peer, 32);
    if (psk)
        memcpy(w->psk, psk, 32);
    w->keepalive = keepalive;
    w->now = now;
    ladder(w, SETUP_PUBLIC, w->secret, base);
}

void wg_stop(wg_t *w)
{
    wg_wipe(w, sizeof *w);
}

static void zero_keys(wg_t *w)
{
    wipe_keypair(&w->current);
    wipe_keypair(&w->previous);
    wipe_keypair(&w->next);
    if (w->work >= I_PUBLIC) {
        wg_wipe(&w->job, sizeof w->job);
        w->work = IDLE;
    }
    wipe_handshake(w);
}

void wg_tick(wg_t *w, uint32_t now, unsigned budget)
{
    w->now = now;
    if (w->work != IDLE) {
        if (!tls_x_step(&w->job, budget))
            return;
        uint8_t out[32];
        unsigned stage = w->work;
        w->work = IDLE;
        bool ok = tls_x_finish(&w->job, out);
        stage_done(w, stage, ok, out, now);
        wg_wipe(out, sizeof out);
        if (w->work != IDLE)
            return;
    }
    if (!w->ready)
        return; /* setup failed or not done */
    if (w->retry_on && due(now, w->retry_at)) {
        if (now - w->attempt_start >= WG_REKEY_ATTEMPT_TIME) {
            /* Give up until data asks again (section 6.4). */
            w->retry_on = false;
            w->wanted = false;
            w->waiting = false;
        } else {
            initiate(w, now);
        }
    }
    if (w->wanted && w->work == IDLE && !w->retry_on)
        initiate(w, now);
    if (w->keepalive_on && due(now, w->keepalive_at)) {
        w->keepalive_on = false;
        send_keepalive(w, now);
    }
    if (w->new_handshake_on && due(now, w->new_handshake_at)) {
        w->new_handshake_on = false;
        if (!w->retry_on)
            initiate(w, now);
    }
    if (w->persist_on && due(now, w->persist_at)) {
        w->persist_on = false;
        send_keepalive(w, now);
    }
    if (w->zero_on && due(now, w->zero_at)) {
        w->zero_on = false;
        zero_keys(w);
    }
}

static uint32_t until(bool on, uint32_t at, uint32_t now, uint32_t best)
{
    if (!on)
        return best;
    uint32_t d = due(now, at) ? 0 : at - now;
    return d < best ? d : best;
}

uint32_t wg_due(const wg_t *w, uint32_t now)
{
    if (w->work != IDLE)
        return 0;
    uint32_t best = UINT32_MAX;
    if (w->wanted && !w->retry_on) {
        uint32_t at = w->last_initiation + WG_REKEY_TIMEOUT;
        best = !w->sent_initiation || due(now, at) ? 0 : at - now;
    }
    best = until(w->retry_on, w->retry_at, now, best);
    best = until(w->keepalive_on, w->keepalive_at, now, best);
    best = until(w->new_handshake_on, w->new_handshake_at, now, best);
    best = until(w->persist_on, w->persist_at, now, best);
    return until(w->zero_on, w->zero_at, now, best);
}

void wg_want(wg_t *w, uint32_t now)
{
    if (!usable(&w->current, now) && !w->retry_on)
        initiate(w, now);
}

size_t wg_seal(wg_t *w, uint32_t now, uint8_t *buf, size_t size)
{
    wg_keypair_t *k = &w->current;
    if (!usable(k, now)) {
        wg_want(w, now);
        return 0;
    }
    /* Section 6.2: the initiator of a session rekeys it as it ages. */
    if (k->initiator && !w->retry_on &&
        (now - k->born >= WG_REKEY_AFTER_TIME || k->sent >= WG_REKEY_AFTER_MESSAGES))
        initiate(w, now);
    size_t padded = (size + 15) & ~(size_t)15;
    memset(buf + WG_HEAD + size, 0, padded - size);
    uint8_t nonce[12];
    nonce_of(nonce, k->sent);
    put_le32(buf, WG_DATA);
    put_le32(buf + 4, k->remote);
    put_le64(buf + 8, k->sent);
    ++k->sent;
    tls_chacha_seal(k->send, nonce, NULL, 0, buf + WG_HEAD, padded, buf + WG_HEAD + padded);
    w->keepalive_on = false;
    if (size && !w->new_handshake_on) {
        w->new_handshake_on = true;
        w->new_handshake_at = now + WG_KEEPALIVE_TIMEOUT + WG_REKEY_TIMEOUT;
    }
    traversal(w, now);
    return WG_HEAD + padded + 16;
}

/* RFC 6479-style window over the last WG_WINDOW counters. */
static bool fresh(const wg_keypair_t *k, uint64_t counter)
{
    if (counter >= WG_REJECT_AFTER_MESSAGES)
        return false;
    if (counter >= k->top)
        return true;
    if (k->top - 1 - counter >= WG_WINDOW)
        return false;
    unsigned bit = (unsigned)(counter % WG_WINDOW);
    return !(k->window[bit / 32] >> (bit % 32) & 1);
}

static void mark(wg_keypair_t *k, uint64_t counter)
{
    if (counter >= k->top) {
        if (counter - k->top >= WG_WINDOW) {
            memset(k->window, 0, sizeof k->window);
        } else {
            for (uint64_t n = k->top; n <= counter; ++n) {
                unsigned bit = (unsigned)(n % WG_WINDOW);
                k->window[bit / 32] &= ~(UINT32_C(1) << (bit % 32));
            }
        }
        k->top = counter + 1;
    }
    unsigned bit = (unsigned)(counter % WG_WINDOW);
    k->window[bit / 32] |= UINT32_C(1) << (bit % 32);
}

static int receive_data(wg_t *w, uint32_t now, uint8_t *data, size_t size, uint8_t **plain)
{
    uint32_t index = le32(data + 4);
    wg_keypair_t *k = NULL;
    wg_keypair_t *all[3] = {&w->current, &w->previous, &w->next};
    for (unsigned i = 0; i < 3 && !k; ++i)
        if (all[i]->valid && all[i]->local == index)
            k = all[i];
    if (!k)
        return WG_DROP_INDEX;
    if (now - k->born >= WG_REJECT_AFTER_TIME)
        return WG_DROP_EXPIRED;
    uint64_t counter = le64(data + 8);
    if (!fresh(k, counter))
        return WG_DROP_COUNTER;
    uint8_t nonce[12];
    nonce_of(nonce, counter);
    size_t n = size - WG_HEAD - 16;
    if (!tls_chacha_open(k->receive, nonce, NULL, 0, data + WG_HEAD, n, data + WG_HEAD + n))
        return WG_DROP_AUTH;
    mark(k, counter);
    if (k == &w->next) {
        /* The initiator used the new session: it is confirmed. */
        wipe_keypair(&w->previous);
        w->previous = w->current;
        w->current = w->next;
        memset(&w->next, 0, sizeof w->next);
        k = &w->current;
        completed(w, now);
    }
    w->new_handshake_on = false;
    traversal(w, now);
    if (n && !w->keepalive_on) {
        w->keepalive_on = true;
        w->keepalive_at = now + WG_KEEPALIVE_TIMEOUT;
    }
    /* Section 6.2: an initiator whose session nears Reject-After-Time. */
    if (k == &w->current && k->initiator && !w->retry_on &&
        now - k->born >= WG_REJECT_AFTER_TIME - WG_KEEPALIVE_TIMEOUT - WG_REKEY_TIMEOUT)
        initiate(w, now);
    *plain = data + WG_HEAD;
    return (int)n;
}

int wg_receive(wg_t *w, uint32_t now, uint8_t *data, size_t size, uint8_t **plain)
{
    w->now = now;
    *plain = NULL;
    if (size < 4)
        return WG_DROP_SIZE;
    uint32_t type = le32(data);
    bool ready = w->ready;
    if (type == WG_DATA && size >= WG_HEAD + 16)
        return receive_data(w, now, data, size, plain);
    if (type == WG_INITIATION && size == WG_INITIATION_SIZE) {
        if (!ready || !mac1_ok(w, data, size))
            return WG_DROP_MAC;
        if (w->work != IDLE)
            return WG_DROP_BUSY;
        if (w->consumed && now - w->last_consumed < WG_FLOOD)
            return WG_DROP_FLOOD;
        /* The initiator's state is dropped here only if this one checks out. */
        memcpy(w->remote_e, data + 8, 32);
        memcpy(w->scratch, data + 40, 76);
        w->hs_remote = le32(data + 4);
        ladder(w, R_ES, w->secret, w->remote_e);
        return WG_OK;
    }
    if (type == WG_RESPONSE && size == WG_RESPONSE_SIZE) {
        if (!ready || !mac1_ok(w, data, size))
            return WG_DROP_MAC;
        if (!w->waiting || le32(data + 8) != w->hs_local)
            return WG_DROP_INDEX;
        if (w->work != IDLE)
            return WG_DROP_BUSY;
        memcpy(w->remote_e, data + 12, 32);
        memcpy(w->scratch, data + 44, 16);
        w->hs_remote = le32(data + 4);
        ladder(w, C_EE, w->e, w->remote_e);
        return WG_OK;
    }
    if (type == WG_COOKIE && size == WG_COOKIE_SIZE) {
        /* Section 5.4.7: the cookie answers our last handshake message. */
        if (!ready || !w->last_mac1_index || le32(data + 4) != w->last_mac1_index)
            return WG_DROP_INDEX;
        uint8_t key[32], cookie[16];
        labelled(key, label_cookie, w->peer);
        memcpy(cookie, data + 32, 16);
        bool ok = wg_xopen(key, data + 8, w->last_mac1, 16, cookie, 16, data + 48);
        wg_wipe(key, sizeof key);
        if (!ok)
            return WG_DROP_AUTH;
        memcpy(w->cookie, cookie, 16);
        w->cookie_at = now;
        w->cookie_valid = true;
        return WG_OK;
    }
    return WG_DROP_SIZE;
}
