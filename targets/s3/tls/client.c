/* TLS 1.3 client. RFC 8446 sections 4, 5 and 7. The key exchange
 * yields between batches. A complete authenticated record fits in one
 * buffer, including any previous incomplete handshake message. */
#include "client.h"

enum { ALERT = 21, HANDSHAKE = 22, APP = 23 };
static const uint8_t zeros[32];
static const uint8_t empty_hash[32] = {
    0xe3,0xb0,0xc4,0x42,0x98,0xfc,0x1c,0x14,0x9a,0xfb,0xf4,0xc8,0x99,0x6f,0xb9,0x24,
    0x27,0xae,0x41,0xe4,0x64,0x9b,0x93,0x4c,0xa4,0x95,0x99,0x1b,0x78,0x52,0xb8,0x55,
};

static unsigned word(const uint8_t *p) { return p[0] * 256u + p[1]; }
static unsigned length(const uint8_t *p) { return p[0] * 65536u + word(p + 1); }
static void put(uint8_t *p, unsigned v) { p[0] = v >> 8; p[1] = v; }

void tls_clear(tls_client_t *t)
{
    vault_wipe(t, sizeof *t);
    t->phase = TLS_CLOSED;
}

static int fail(tls_client_t *t)
{
    tls_clear(t);
    t->phase = TLS_FAILED;
    return -1;
}

static void digest(const tls_client_t *t, uint8_t out[32])
{
    s3_sha256_t copy = t->transcript;
    s3_sha256_end(&copy, out);
    vault_wipe(&copy, sizeof copy);
}

/* Every HKDF-Expand-Label here takes at most one block. The internal
 * labels are at most 12 bytes and the context is empty or a SHA-256. */
static void expand(const uint8_t *secret, const char *label, const uint8_t *context,
                   uint8_t *out, unsigned size)
{
    uint8_t info[64], result[32];
    unsigned n = strlen(label);
    put(info, size);
    info[2] = n + 6;
    memcpy(info + 3, "tls13 ", 6);
    memcpy(info + 9, label, n);
    n += 9;
    info[n++] = context ? 32 : 0;
    if (context) {
        memcpy(info + n, context, 32);
        n += 32;
    }
    info[n++] = 1;
    tls_hmac(secret, info, n, result);
    memcpy(out, result, size);
    vault_wipe(result, sizeof result);
}

static void keys(tls_traffic_t *traffic, const uint8_t *secret)
{
    expand(secret, "key", NULL, traffic->key, 32);
    expand(secret, "iv", NULL, traffic->iv, 12);
    traffic->sequence = 0;
}

static bool nonce(tls_traffic_t *traffic, uint8_t out[12])
{
    if (traffic->sequence == UINT64_MAX)
        return false;
    memcpy(out, traffic->iv, 12);
    for (unsigned i = 0; i < 8; ++i)
        out[11 - i] ^= traffic->sequence >> (8 * i);
    ++traffic->sequence;
    return true;
}

static int seal(tls_client_t *t, uint8_t type, const uint8_t *data, size_t n, uint8_t *out)
{
    uint8_t iv[12];
    if (n > TLS_SEND - 22 || !nonce(&t->write, iv))
        return fail(t);
    out[0] = APP;
    put(out + 1, 0x303);
    put(out + 3, n + 17);
    memcpy(out + 5, data, n);
    out[5 + n] = type;
    tls_chacha_seal(t->write.key, iv, out, out + 5, n + 1, out + 6 + n);
    return n + 22;
}

int tls_write(tls_client_t *t, const uint8_t *data, size_t size, uint8_t out[TLS_SEND])
{
    return t->phase == TLS_ACTIVE ? seal(t, APP, data, size, out) : fail(t);
}

int tls_close(tls_client_t *t, uint8_t out[TLS_SEND])
{
    static const uint8_t notify[2] = {1, 0};
    int n = t->phase == TLS_ACTIVE || t->phase == TLS_DONE ? seal(t, ALERT, notify, 2, out) : 0;
    tls_clear(t);
    return n;
}

/* Lower-case letters, digits and hyphens in dot-separated labels, as
 * compared with the certificate's DNS names. */
static bool host_name(const char *s)
{
    size_t n = strlen(s), label = 0;
    if (n > 253)
        return false;
    for (size_t i = 0; i < n; ++i) {
        unsigned c = (unsigned char)s[i];
        if (c == '.' && label) {
            label = 0;
        } else if (((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') && label < 63) {
            ++label;
        } else {
            return false;
        }
    }
    return label > 0;
}

bool tls_begin(tls_client_t *t, const tls_peer_t *peer, const uint8_t randomness[64])
{
    tls_clear(t);
    if (!peer || !peer->name || !host_name(peer->name) ||
        !peer->issuers || !peer->count || peer->now <= 0 ||
        tls_equal(randomness, zeros, 32) || tls_equal(randomness + 32, zeros, 32))
        return false;
    t->peer = *peer;
    memcpy(t->client, randomness, 32);
    memcpy(t->scalar, randomness + 32, 32);
    tls_x_start(&t->ladder, t->scalar, (const uint8_t[32]){9});
    t->phase = TLS_PUBLIC;
    s3_sha256_begin(&t->transcript);
    return true;
}

static int hello(tls_client_t *t, uint8_t *b, const uint8_t pub[32])
{
    static const uint8_t options[] = {
        0,43,0,3,2,3,4,                  /* TLS 1.3 */
        0,10,0,4,0,2,0,29,               /* X25519 */
        0,13,0,6,0,4,8,4,4,1,            /* RSA-PSS / RSA certificates */
        0,51,0,38,0,36,0,29,0,32,
    };
    b[0] = HANDSHAKE;
    put(b + 1, 0x301);
    b[5] = 1;
    b[6] = 0;
    put(b + 9, 0x303);
    memcpy(b + 11, t->client, 32);
    /* No session ID. TLS_CHACHA20_POLY1305_SHA256, null compression. */
    memcpy(b + 43, "\0\0\2\23\3\1\0", 7);
    unsigned name = strlen(t->peer.name);
    put(b + 52, 0);
    put(b + 54, name + 5);
    put(b + 56, name + 3);
    b[58] = 0;
    put(b + 59, name);
    memcpy(b + 61, t->peer.name, name);
    unsigned n = 61 + name;
    memcpy(b + n, options, sizeof options);
    n += sizeof options;
    memcpy(b + n, pub, 32);
    n += 32;
    put(b + 50, n - 52);
    put(b + 7, n - 9);
    put(b + 3, n - 5);
    s3_sha256_add(&t->transcript, b + 5, n - 5);
    t->phase = TLS_HELLO;
    return n;
}

static bool server_hello(tls_client_t *t, const uint8_t *b, unsigned n)
{
    if (n < 40 || word(b) != 0x303 || b[34] || word(b + 35) != 0x1303 || b[37] ||
        word(b + 38) != n - 40)
        return false;
    const uint8_t *key = NULL;
    bool version = false;
    for (unsigned i = 40; i < n;) {
        if (n - i < 4)
            return false;
        unsigned ext = word(b + i), size = word(b + i + 2);
        i += 4;
        if (size > n - i)
            return false;
        if (ext == 43 && !version && size == 2 && word(b + i) == 0x304)
            version = true;
        else if (ext == 51 && !key && size == 36 && word(b + i) == 29 && word(b + i + 2) == 32)
            key = b + i + 4;
        else
            return false;
        i += size;
    }
    if (!key || !version)
        return false;
    tls_x_start(&t->ladder, t->scalar, key);
    vault_wipe(t->scalar, sizeof t->scalar);
    t->phase = TLS_SHARED;
    return true;
}

static void handshake_keys(tls_client_t *t, const uint8_t shared[32])
{
    uint8_t hash[32];
    digest(t, hash);
    tls_hmac(zeros, zeros, 32, t->secret);
    expand(t->secret, "derived", empty_hash, t->secret, 32);
    tls_hmac(t->secret, shared, 32, t->secret);
    expand(t->secret, "s hs traffic", hash, t->server, 32);
    expand(t->secret, "c hs traffic", hash, t->client, 32);
    keys(&t->read, t->server);
    keys(&t->write, t->client);
    expand(t->secret, "derived", empty_hash, t->secret, 32);
    tls_hmac(t->secret, zeros, 32, t->secret);
    t->phase = TLS_OPTIONS;
}

static void finished(tls_client_t *t, const uint8_t secret[32], uint8_t out[32])
{
    uint8_t key[32], hash[32];
    expand(secret, "finished", NULL, key, 32);
    digest(t, hash);
    tls_hmac(key, hash, 32, out);
    vault_wipe(key, sizeof key);
}

int tls_poll(tls_client_t *t, uint8_t out[TLS_SEND])
{
    if (t->phase == TLS_FAILED)
        return -1;
    if (t->phase == TLS_PUBLIC || t->phase == TLS_SHARED) {
        if (!tls_x_step(&t->ladder, 12))
            return 0;
        uint8_t value[32];
        if (!tls_x_finish(&t->ladder, value))
            return fail(t);
        if (t->phase == TLS_PUBLIC)
            return hello(t, out, value);
        handshake_keys(t, value);
        vault_wipe(value, sizeof value);
    } else if (t->phase == TLS_REPLY) {
        uint8_t reply[36] = {20,0,0,32}, hash[32];
        finished(t, t->client, reply + 4);
        int n = seal(t, HANDSHAKE, reply, sizeof reply, out);
        if (n < 0)
            return n;
        digest(t, hash);
        expand(t->secret, "s ap traffic", hash, t->server, 32);
        expand(t->secret, "c ap traffic", hash, t->client, 32);
        keys(&t->read, t->server);
        keys(&t->write, t->client);
        vault_wipe(t->client, sizeof t->client);
        vault_wipe(t->server, sizeof t->server);
        vault_wipe(t->secret, sizeof t->secret);
        t->phase = TLS_ACTIVE;
        return n;
    }
    return 0;
}

static bool options(const uint8_t *p, unsigned n)
{
    if (n < 2 || word(p) != n - 2)
        return false;
    bool sni = false, groups = false;
    for (unsigned i = 2; i < n;) {
        if (n - i < 4)
            return false;
        unsigned id = word(p + i), size = word(p + i + 2);
        i += 4;
        if (size > n - i)
            return false;
        if (id == 0 && !size && !sni)
            sni = true;
        else if (id == 10 && !groups && size >= 4 && !(size % 2) && word(p + i) == size - 2)
            groups = true;
        else
            return false;
        i += size;
    }
    return true;
}

static bool certificates(tls_client_t *t, const uint8_t *p, unsigned n)
{
    if (n < 4 || p[0] || length(p + 1) != n - 4)
        return false;
    const uint8_t *der[2] = {0};
    unsigned bytes[2] = {0}, count = 0;
    for (unsigned i = 4; i < n; ++count) {
        if (n - i < 5)
            return false;
        unsigned size = length(p + i);
        i += 3;
        if (!size || size > n - i - 2 || word(p + i + size))
            return false;
        if (count < 2) {
            der[count] = p + i;
            bytes[count] = size;
        }
        i += size + 2;
    }
    return count >= 2 && tls_certificate(&t->peer, der[0], bytes[0], der[1], bytes[1], &t->signing);
}

static bool proof(tls_client_t *t, const uint8_t *p, unsigned n)
{
    if (n != 4 + TLS_MODULUS || word(p) != 0x804 || word(p + 2) != TLS_MODULUS)
        return false;
    static const char context[] = "TLS 1.3, server CertificateVerify";
    uint8_t input[64 + sizeof context + 32], hash[32];
    memset(input, 32, 64);
    memcpy(input + 64, context, sizeof context);
    digest(t, input + 64 + sizeof context);
    tls_hash(input, sizeof input, hash);
    return tls_rsa_check(&t->signing, true, hash, p + 4);
}

static bool message(tls_client_t *t, unsigned type, const uint8_t *p, unsigned n)
{
    switch (t->phase) {
    case TLS_HELLO:
        return type == 2 && server_hello(t, p, n);
    case TLS_OPTIONS:
        if (type != 8 || !options(p, n))
            return false;
        t->phase = TLS_CERT;
        return true;
    case TLS_CERT:
        if (type != 11 || !certificates(t, p, n))
            return false;
        t->phase = TLS_PROOF;
        return true;
    case TLS_PROOF:
        if (type != 15 || !proof(t, p, n))
            return false;
        t->phase = TLS_FINISHED;
        return true;
    case TLS_FINISHED: {
        uint8_t check[32];
        finished(t, t->server, check);
        if (type != 20 || n != 32 || !tls_equal(p, check, 32))
            return false;
        t->phase = TLS_REPLY;
        return true;
    }
    case TLS_ACTIVE:
        return type == 4; /* Ignore tickets. Never resume. */
    default: return false;
    }
}

static bool record(tls_client_t *t, tls_data_fn *data, void *context)
{
    unsigned type = t->header[0], size = t->have;
    uint8_t *body = t->wire + t->fragment;
    if (type == 20)
        return t->phase != TLS_ACTIVE && size == 1 && body[0] == 1;
    if (t->phase == TLS_HELLO) {
        if (type != HANDSHAKE || size > 16384)
            return false;
    } else {
        uint8_t iv[12];
        if (type != APP || size < 17 || !nonce(&t->read, iv))
            return false;
        size -= 16;
        if (size > 16385 || !tls_chacha_open(t->read.key, iv, t->header, body, size, body + size))
            return false;
        while (size && !body[size - 1])
            --size;
        if (!size)
            return false;
        type = body[--size];
    }
    if (type != HANDSHAKE) {
        if (t->fragment || t->phase != TLS_ACTIVE)
            return false;
        if (type == ALERT && size == 2 && body[1] == 0) {
            /* The server will send nothing more. Keep the write keys for tls_close. */
            vault_wipe(&t->read, sizeof t->read);
            t->phase = TLS_DONE;
            return true;
        }
        return type == APP && data && data(context, body, size);
    }
    if (!size)
        return false;
    unsigned at = 0, total = t->fragment + size;
    while (total - at >= 4) {
        uint8_t *p = t->wire + at;
        unsigned n = length(p + 1);
        if (n > TLS_WIRE - 4)
            return false;
        if (n > total - at - 4)
            break;
        if (!message(t, p[0], p + 4, n))
            return false;
        if (t->phase != TLS_ACTIVE)
            s3_sha256_add(&t->transcript, p, 4 + n);
        at += 4 + n;
        if ((t->phase == TLS_SHARED || t->phase == TLS_REPLY) && at != total)
            return false;
    }
    t->fragment = total - at;
    if (at && t->fragment)
        memmove(t->wire, t->wire + at, t->fragment);
    return true;
}

int tls_read(tls_client_t *t, const uint8_t *src, size_t n, tls_data_fn *data, void *context)
{
    if (t->phase == TLS_CLOSED || t->phase == TLS_DONE || t->phase == TLS_FAILED)
        return -1;
    if (t->phase == TLS_SHARED || t->phase == TLS_PUBLIC || t->phase == TLS_REPLY)
        return 0;
    unsigned used = 0;
    while (used < n && t->headers < 5)
        t->header[t->headers++] = src[used++];
    if (t->headers != 5)
        return used;
    unsigned size = word(t->header + 3);
    if (word(t->header + 1) != 0x303 || !size || size > TLS_WIRE - t->fragment)
        return fail(t);
    unsigned count = size - t->have;
    if (count > n - used)
        count = n - used;
    memcpy(t->wire + t->fragment + t->have, src + used, count);
    t->have += count;
    if (t->have == size) {
        if (!record(t, data, context))
            return fail(t);
        t->headers = t->have = 0;
    }
    return used + count;
}
