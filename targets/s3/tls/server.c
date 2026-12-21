/* TLS 1.3 server, RFC 8446, for the Portal over Wi-Fi: one certificate
 * with a P-256 key, X25519 or P-256 key exchange, AES-128-GCM or
 * ChaCha20-Poly1305 with SHA-256, a HelloRetryRequest when the client
 * sent no usable key share, and the middlebox compatibility mode of
 * appendix D.4. No PSK, so no resumption and no early data.
 *
 * As in the client, the ClientHello stays in wire until it is parsed;
 * the server's flight is then staged at the start of wire and leaves in
 * records of at most TLS_SEND bytes. tls_server_read takes nothing while
 * the key share or the signature is worked out in budgeted steps, or
 * while staged bytes wait. */
#include "server.h"

enum { CCS = 20, ALERT = 21, HANDSHAKE = 22, APP = 23 };
enum {
    CLIENT_HELLO = 1, SERVER_HELLO = 2, EXTENSIONS = 8, CERTIFICATE = 11, VERIFY = 15, FINISHED = 20,
    KEY_UPDATE = 24, MESSAGE_HASH = 254,
};
enum { S_HELLO = 1, S_FINISHED, S_APP };    /* what the server expects next */
enum { J_KEYGEN = 1, J_SHARE, J_SIGN };      /* work tls_server_poll does in steps */
enum { X_BUDGET = 12 };                      /* X25519 bit operations per call */
enum { X25519 = 29, P256 = 23 };
enum { AES128 = 0x1301, CHACHA = 0x1303, ECDSA_P256 = 0x0403 };
/* Alert descriptions, section 6. SILENT fails without one, MORE means a
 * job has steps left. */
enum {
    A_UNEXPECTED = 10, A_MAC = 20, A_OVERFLOW = 22, A_HANDSHAKE = 40, A_PARAMETER = 47, A_DECODE = 50,
    A_DECRYPT = 51, A_VERSION = 70, A_INTERNAL = 80, A_MISSING = 109, A_ALPN = 120, SILENT = 254, MORE = 255,
};

static const uint8_t retry_random[32] = {
    0xcf,0x21,0xad,0x74,0xe5,0x9a,0x61,0x11,0xbe,0x1d,0x8c,0x02,0x1e,0x65,0xb8,0x91,
    0xc2,0xa2,0x11,0x16,0x7a,0xbb,0x8c,0x5e,0x07,0x9e,0x09,0xe2,0xc8,0xa8,0x33,0x9c,
};
static const uint8_t zeros[32];

static unsigned word(const uint8_t *p) { return p[0] * 256u + p[1]; }
static unsigned length(const uint8_t *p) { return p[0] * 65536u + word(p + 1); }
static void put(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put3(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 16); put(p + 1, v); }

/* Identity. */
int tls_identity_der(tls_identity_t *id, const uint8_t *cert, size_t cert_size, const uint8_t *key,
                     size_t key_size)
{
    tls_private_t k;
    tls_public_t pub;
    memset(id, 0, sizeof *id);
    if (!cert || !cert_size || cert_size > TLS_IDENTITY_MAX || !tls_cert_key(cert, cert_size, &pub) ||
        pub.type != TLS_KEY_P256)
        return TLS_IDENTITY_CERT;
    if (!key || !key_size || key_size > TLS_IDENTITY_MAX)
        return TLS_IDENTITY_KEY;
    int r = tls_private_read(key, key_size, &k);
    if (r == TLS_PEM_ENCRYPTED)
        return TLS_IDENTITY_ENCRYPTED;
    if (r || k.type != TLS_KEY_P256 || !ec_scalar_ok(&ec_p256, k.d))
        return TLS_IDENTITY_KEY;
    /* Always d * G, so a damaged key file cannot pass with a copied public half. */
    ec_job_t j;
    uint8_t point[65];
    ec_mul_start(&j, &ec_p256, k.d, NULL);
    while (!ec_step(&j, TLS_BUDGET)) {
    }
    bool ok = ec_mul_result(&j, point) && pub.size == 65 && tls_equal(point, pub.data, 65) &&
              (!k.point || tls_equal(point, k.point, 65));
    vault_wipe(&j, sizeof j);
    if (!ok)
        return TLS_IDENTITY_MISMATCH;
    *id = (tls_identity_t){.cert = cert, .cert_size = (uint16_t)cert_size, .key = key, .key_size = (uint16_t)key_size};
    return TLS_IDENTITY_OK;
}

int tls_identity_pem(tls_identity_t *id, uint8_t *cert, size_t cert_size, uint8_t *key, size_t key_size)
{
    memset(id, 0, sizeof *id);
    int c = cert ? tls_pem(cert, cert_size, "CERTIFICATE") : TLS_PEM_NONE;
    if (c <= 0)
        return TLS_IDENTITY_CERT;
    int k = key ? tls_pem(key, key_size, NULL) : TLS_PEM_NONE;
    if (k == TLS_PEM_ENCRYPTED)
        return TLS_IDENTITY_ENCRYPTED;
    if (k <= 0)
        return TLS_IDENTITY_KEY;
    return tls_identity_der(id, cert, (size_t)c, key, (size_t)k);
}

/* State. */
void tls_server_clear(tls_server_t *s)
{
    vault_wipe(s, sizeof *s);
    s->phase = TLS_CLOSED;
}

/* Clears the connection and keeps one alert record for tls_server_poll:
 * sealed once the client reads sealed records from us, else in the clear. */
static int fail(tls_server_t *s, unsigned alert)
{
    uint8_t bye[32];
    size_t n = 0;
    if (alert && alert != SILENT) {
        const uint8_t body[2] = {2, (uint8_t)alert};
        if (s->writing) {
            n = tls_record_seal(13, s->cipher, &s->write, ALERT, body, 2, bye);
        } else {
            memcpy(bye, "\x15\x03\x03\x00\x02", 5);
            memcpy(bye + 5, body, 2);
            n = 7;
        }
    }
    tls_server_clear(s);
    s->phase = TLS_FAILED;
    if (n) {
        memcpy(s->bye, bye, n);
        s->bye_size = (uint8_t)n;
    }
    vault_wipe(bye, sizeof bye);
    return -1;
}

static bool busy(const tls_server_t *s)
{
    return s->job || s->pending || s->out_end;
}

bool tls_server_busy(const tls_server_t *s)
{
    return s->phase < TLS_DONE && busy(s);
}

static void add(tls_server_t *s, const uint8_t *p, size_t n)
{
    tls_digest_add(&s->transcript, p, n);
}

static void transcript(const tls_server_t *s, uint8_t out[32])
{
    tls_digest_peek(&s->transcript, out);
}

/* Secrets drawn from the seed, one label each. */
static void derive(const tls_server_t *s, const char *label, uint8_t out[32])
{
    tls_hmac(32, s->seed, 32, (const uint8_t *)label, strlen(label), out);
}

/* Key schedule, section 7.1. */
static void derived(uint8_t secret[32])
{
    uint8_t empty[32];
    tls_hash(32, zeros, 0, empty);
    tls_expand_label(32, secret, "derived", empty, 32, secret, 32);
}

static void from_transcript(const tls_server_t *s, const uint8_t *secret, const char *label, uint8_t out[32])
{
    uint8_t hash[32];
    transcript(s, hash);
    tls_expand_label(32, secret, label, hash, 32, out, 32);
}

static void finished(const tls_server_t *s, const uint8_t *secret, uint8_t out[32])
{
    uint8_t key[32], hash[32];
    tls_expand_label(32, secret, "finished", NULL, 0, key, 32);
    transcript(s, hash);
    tls_hmac(32, key, 32, hash, 32, out);
    vault_wipe(key, sizeof key);
}

static void handshake_keys(tls_server_t *s, const uint8_t shared[32])
{
    tls_extract(32, NULL, NULL, 0, s->secret);
    derived(s->secret);
    tls_extract(32, s->secret, shared, 32, s->secret);
    from_transcript(s, s->secret, "c hs traffic", s->client);
    from_transcript(s, s->secret, "s hs traffic", s->server);
    tls_traffic13(32, s->cipher, &s->read, s->client);
    tls_traffic13(32, s->cipher, &s->write, s->server);
    s->reading = true;
    derived(s->secret);
    tls_extract(32, s->secret, NULL, 0, s->secret); /* the master secret */
}

/* Outgoing flights. */
static unsigned server_hello(tls_server_t *s, uint8_t *b, bool retry)
{
    unsigned share = retry ? 0 : s->group == X25519 ? 32 : 65;
    b[0] = SERVER_HELLO;
    put(b + 4, 0x303);
    memcpy(b + 6, retry ? retry_random : s->random, 32);
    b[38] = s->sid_size;
    memcpy(b + 39, s->sid, s->sid_size);
    unsigned n = 39 + s->sid_size;
    put(b + n, s->suite);
    b[n + 2] = 0;
    put(b + n + 3, 6 + (retry ? 6 : 8 + share));
    n += 5;
    memcpy(b + n, "\0\x2b\0\x02\x03\x04", 6); /* supported_versions: TLS 1.3 */
    n += 6;
    put(b + n, 51);
    if (retry) {
        put(b + n + 2, 2);
        put(b + n + 4, s->group);
        n += 6;
    } else {
        put(b + n + 2, 4 + share);
        put(b + n + 4, s->group);
        put(b + n + 6, share);
        memcpy(b + n + 8, s->mine, share);
        n += 8 + share;
    }
    put3(b + 1, n - 4);
    return n;
}

/* Section 4.1.4: the first ClientHello becomes a message_hash. */
static void stage_retry(tls_server_t *s)
{
    uint8_t hash[32], head[4] = {MESSAGE_HASH, 0, 0, 32};
    transcript(s, hash);
    tls_digest_begin(&s->transcript, 32);
    add(s, head, 4);
    add(s, hash, 32);
    s->at = s->total = 0;
    s->out_at = 0;
    s->out_end = s->clear_end = server_hello(s, s->wire, true);
    add(s, s->wire, s->out_end);
}

static unsigned start_keygen(tls_server_t *s)
{
    uint8_t k[32];
    derive(s, s->group == X25519 ? "x25519" : "p-256", k);
    bool ok = true;
    if (s->group == X25519) {
        tls_x_start(&s->u.ladder, k, (const uint8_t[32]){9});
    } else {
        ok = ec_scalar_ok(&ec_p256, k);
        if (ok)
            ec_mul_start(&s->u.ec, &ec_p256, k, NULL);
    }
    vault_wipe(k, sizeof k);
    s->job = J_KEYGEN;
    return ok ? 0 : A_INTERNAL;
}

static unsigned start_share(tls_server_t *s)
{
    uint8_t k[32];
    derive(s, s->group == X25519 ? "x25519" : "p-256", k);
    bool ok = true;
    if (s->group == X25519) {
        tls_x_start(&s->u.ladder, k, s->peer);
    } else {
        ec_point_t q;
        ok = ec_point_read(&ec_p256, &q, s->peer, 65);
        if (ok)
            ec_mul_start(&s->u.ec, &ec_p256, k, &q);
    }
    vault_wipe(k, sizeof k);
    s->job = J_SHARE;
    return ok ? 0 : A_PARAMETER;
}

/* ServerHello in the clear, then EncryptedExtensions and Certificate, and
 * the signature for CertificateVerify. */
static unsigned stage_flight(tls_server_t *s, const uint8_t shared[32])
{
    uint8_t *w = s->wire;
    s->at = s->total = 0;
    s->out_at = 0;
    unsigned n = server_hello(s, w, false);
    add(s, w, n);
    s->clear_end = n;
    handshake_keys(s, shared);

    uint8_t *b = w + n;
    unsigned ext = s->alpn ? 15 : 0;
    b[0] = EXTENSIONS;
    put3(b + 1, 2 + ext);
    put(b + 4, ext);
    memcpy(b + 6, "\0\x10\0\x0b\0\x09\x08http/1.1", ext);
    add(s, b, 6 + ext);
    n += 6 + ext;

    b = w + n;
    unsigned size = s->id->cert_size;
    b[0] = CERTIFICATE;
    put3(b + 1, 1 + 3 + 3 + size + 2);
    b[4] = 0; /* empty certificate_request_context */
    put3(b + 5, 3 + size + 2);
    put3(b + 8, size);
    memcpy(b + 11, s->id->cert, size);
    put(b + 11 + size, 0);
    add(s, b, 13 + size);
    s->out_end = n + 13 + size;

    /* Section 4.4.3: 64 spaces, the context string with its zero byte and
     * the transcript hash, signed with SHA-256. */
    static const char context[] = "TLS 1.3, server CertificateVerify";
    uint8_t content[64 + sizeof context + 32], hash[32], k[32];
    tls_private_t key;
    memset(content, 32, 64);
    memcpy(content + 64, context, sizeof context);
    transcript(s, content + 64 + sizeof context);
    tls_hash(32, content, sizeof content, hash);
    if (tls_private_read(s->id->key, s->id->key_size, &key) || key.type != TLS_KEY_P256 ||
        !tls_ecdsa_nonce(s->seed, key.d, hash, 32, k))
        return A_INTERNAL;
    bool ok = ec_sign_start(&s->u.ec, &ec_p256, key.d, k, hash, 32);
    vault_wipe(k, sizeof k);
    s->job = J_SIGN;
    return ok ? 0 : A_INTERNAL;
}

/* The signature is ready: CertificateVerify, Finished, then the
 * application secrets and the client's expected Finished. */
static void stage_end(tls_server_t *s, const uint8_t r[32], const uint8_t v[32])
{
    uint8_t *b = s->wire + s->out_end;
    unsigned size = tls_ecdsa_der(r, v, b + 8);
    b[0] = VERIFY;
    put3(b + 1, 4 + size);
    put(b + 4, ECDSA_P256);
    put(b + 6, size);
    add(s, b, 8 + size);
    b += 8 + size;
    b[0] = FINISHED;
    put3(b + 1, 32);
    finished(s, s->server, b + 4);
    add(s, b, 36);
    s->out_end += 8 + size + 36;

    uint8_t client[32];
    finished(s, s->client, s->expect);
    from_transcript(s, s->secret, "c ap traffic", client);
    from_transcript(s, s->secret, "s ap traffic", s->server);
    memcpy(s->client, client, 32);
    vault_wipe(client, sizeof client);
    vault_wipe(s->secret, sizeof s->secret);
    s->state = S_FINISHED;
}

/* ClientHello, section 4.1.2. Returns an alert, or 0. */
typedef struct {
    const uint8_t *p;
    unsigned n;
} span_t;

static bool listed(span_t list, unsigned value)
{
    for (unsigned i = 0; i + 1 < list.n; i += 2)
        if (word(list.p + i) == value)
            return true;
    return false;
}

/* A list of 16-bit values with a length of the given width in front. */
static bool list16(span_t ext, unsigned width, span_t *out)
{
    if (ext.n < width)
        return false;
    unsigned n = width == 1 ? ext.p[0] : word(ext.p);
    *out = (span_t){ext.p + width, n};
    return n == ext.n - width && n >= 2 && n % 2 == 0;
}

static unsigned client_hello(tls_server_t *s, const uint8_t *m, unsigned n)
{
    const uint8_t *b = m + 4;
    if (s->at != s->total)
        return A_UNEXPECTED;
    if (n < 35 || b[34] > 32 || n - 35 < b[34] + 2u)
        return A_DECODE;
    unsigned sid = b[34], i = 35 + sid;
    span_t suites = {b + i + 2, word(b + i)};
    if (suites.n < 2 || suites.n % 2 || suites.n > n - i - 2)
        return A_DECODE;
    i += 2 + suites.n;
    if (n - i < 1 || b[i] > n - i - 1)
        return A_DECODE;
    if (b[i] != 1 || b[i + 1])
        return A_PARAMETER; /* only the null compression */
    i += 2;
    if (n - i < 2 || word(b + i) != n - i - 2)
        return A_DECODE;
    i += 2;

    /* Extensions: each known one at most once; unknown ones and GREASE skipped. */
    static const uint16_t known[] = {0, 10, 13, 16, 41, 42, 43, 44, 45, 51};
    enum { NAME, GROUPS, ALGORITHMS, ALPN, PSK, EARLY, VERSIONS, COOKIE, MODES, SHARES, KNOWN };
    span_t found[KNOWN] = {{0}};
    unsigned seen = 0;
    while (i < n) {
        if (n - i < 4 || word(b + i + 2) > n - i - 4)
            return A_DECODE;
        unsigned id = word(b + i), size = word(b + i + 2);
        for (unsigned k = 0; k < KNOWN; ++k) {
            if (known[k] != id)
                continue;
            if (seen & 1u << k)
                return A_PARAMETER;
            seen |= 1u << k;
            found[k] = (span_t){b + i + 4, size};
        }
        i += 4 + size;
        if (id == 41 && i != n)
            return A_PARAMETER; /* pre_shared_key comes last */
    }

    span_t versions, groups, algorithms;
    if (!(seen & 1u << VERSIONS))
        return A_VERSION;
    if (found[VERSIONS].n < 1 || found[VERSIONS].p[0] != found[VERSIONS].n - 1 || found[VERSIONS].n % 2 == 0)
        return A_DECODE;
    versions = (span_t){found[VERSIONS].p + 1, found[VERSIONS].n - 1};
    if (!listed(versions, 0x304))
        return A_VERSION;
    /* No ticket was ever issued, so neither a PSK nor early data can be ours.
     * We never send a cookie either. */
    if (seen & (1u << EARLY | 1u << COOKIE))
        return A_PARAMETER;
    if (!(seen & 1u << ALGORITHMS) || !(seen & 1u << GROUPS) || !(seen & 1u << SHARES))
        return A_MISSING;
    if (!list16(found[ALGORITHMS], 2, &algorithms) || !list16(found[GROUPS], 2, &groups))
        return A_DECODE;

    unsigned suite = 0;
    for (unsigned k = 0; k < suites.n && !suite; k += 2) {
        unsigned code = word(suites.p + k);
        if (code == AES128 || code == CHACHA)
            suite = code;
    }
    if (!suite || !listed(algorithms, ECDSA_P256))
        return A_HANDSHAKE;

    /* Key shares: a list of group, length, key, each group once. */
    span_t share = found[SHARES], x25519 = {0}, p256 = {0};
    if (share.n < 2 || word(share.p) != share.n - 2)
        return A_DECODE;
    for (unsigned k = 2; k < share.n;) {
        if (share.n - k < 4 || !word(share.p + k + 2) || word(share.p + k + 2) > share.n - k - 4)
            return A_DECODE;
        unsigned group = word(share.p + k), size = word(share.p + k + 2);
        span_t *slot = group == X25519 ? &x25519 : group == P256 ? &p256 : NULL;
        if (slot) {
            if (slot->p || !listed(groups, group))
                return A_PARAMETER;
            *slot = (span_t){share.p + k + 4, size};
        }
        k += 4 + size;
    }

    bool alpn = false;
    if (seen & 1u << ALPN) {
        span_t a = found[ALPN];
        if (a.n < 2 || word(a.p) != a.n - 2 || a.n == 2)
            return A_DECODE;
        for (unsigned k = 2; k < a.n; k += 1 + a.p[k]) {
            if (!a.p[k] || a.p[k] > a.n - k - 1)
                return A_DECODE;
            if (a.p[k] == 8 && !memcmp(a.p + k + 1, "http/1.1", 8))
                alpn = true;
        }
        if (!alpn)
            return A_ALPN;
    }

    unsigned group = x25519.p ? X25519 : p256.p ? P256 : 0;
    span_t key = x25519.p ? x25519 : p256;
    if (s->hellos) {
        /* The second ClientHello answers our HelloRetryRequest. */
        group = s->group;
        key = group == X25519 ? x25519 : p256;
        if (!key.p || suite != s->suite)
            return A_PARAMETER;
    } else if (!group) {
        group = listed(groups, X25519) ? X25519 : listed(groups, P256) ? P256 : 0;
        if (!group)
            return A_HANDSHAKE;
    }
    s->group = (uint8_t)group;
    s->suite = (uint16_t)suite;
    s->cipher = suite == AES128 ? TLS_AES128 : TLS_CHACHA;
    s->alpn = alpn;
    s->sid_size = (uint8_t)sid;
    memcpy(s->sid, b + 35, sid);
    s->compat |= sid != 0;
    add(s, m, 4 + n);
    if (!s->hellos++ && !key.p) {
        stage_retry(s);
        return 0;
    }
    if (key.n != (group == X25519 ? 32u : 65u))
        return A_PARAMETER;
    memcpy(s->peer, key.p, key.n);
    if (group == P256) {
        ec_point_t q;
        if (!ec_point_read(&ec_p256, &q, s->peer, 65))
            return A_PARAMETER;
    }
    s->state = S_FINISHED; /* nothing more from the client until our flight is out */
    return start_keygen(s);
}

static unsigned client_finished(tls_server_t *s, const uint8_t *m, unsigned n)
{
    if (n != 32 || !tls_equal(m + 4, s->expect, 32))
        return A_DECRYPT;
    if (s->at != s->total)
        return A_UNEXPECTED;
    tls_traffic13(32, s->cipher, &s->read, s->client);
    vault_wipe(s->expect, sizeof s->expect);
    vault_wipe(s->seed, sizeof s->seed);
    s->state = S_APP;
    s->phase = TLS_ACTIVE;
    return 0;
}

/* KeyUpdate, section 4.6.3. */
static unsigned key_update(tls_server_t *s, const uint8_t *m, unsigned n)
{
    if (n != 1)
        return A_DECODE;
    if (m[4] > 1)
        return A_PARAMETER;
    if (s->at != s->total)
        return A_UNEXPECTED;
    tls_expand_label(32, s->client, "traffic upd", NULL, 0, s->client, 32);
    tls_traffic13(32, s->cipher, &s->read, s->client);
    s->pending = m[4];
    return 0;
}

static unsigned message(tls_server_t *s, const uint8_t *m, unsigned n)
{
    unsigned type = m[0];
    switch (s->state) {
    case S_HELLO:
        return type == CLIENT_HELLO ? client_hello(s, m, n) : A_UNEXPECTED;
    case S_FINISHED:
        return type == FINISHED ? client_finished(s, m, n) : A_UNEXPECTED;
    case S_APP:
        /* A ClientHello here is a renegotiation attempt; TLS 1.3 has none. */
        return type == KEY_UPDATE ? key_update(s, m, n) : A_UNEXPECTED;
    default:
        return A_INTERNAL;
    }
}

/* Handles whole buffered messages until one needs work or output. */
static unsigned drain(tls_server_t *s)
{
    while (!busy(s) && s->phase < TLS_DONE && s->total - s->at >= 4) {
        const uint8_t *m = s->wire + s->at;
        unsigned n = length(m + 1);
        if (n > s->total - s->at - 4) {
            if (n > TLS_WIRE - 4)
                return A_OVERFLOW;
            break;
        }
        s->at += 4 + n;
        unsigned r = message(s, m, n);
        if (r)
            return r;
    }
    return 0;
}

/* A whole record of size bytes is at wire + total. */
static unsigned record(tls_server_t *s, unsigned size, tls_data_fn *data, void *context)
{
    unsigned type = s->header[0];
    uint8_t *body = s->wire + s->total;
    if (type == CCS) {
        /* Appendix D.4: one byte 1, after the first ClientHello and before Finished. */
        return size == 1 && body[0] == 1 && s->hellos && s->state != S_APP && s->at == s->total ? 0 : A_UNEXPECTED;
    }
    if (s->reading) {
        if (type == ALERT && size == 2)
            return SILENT; /* a client that could not read our ServerHello */
        if (type != APP)
            return A_UNEXPECTED;
        if (size > 16385 + 16)
            return A_OVERFLOW; /* TLSInnerPlaintext over 2^14 + 1 bytes, section 5.4 */
        if (!tls_record_open(13, s->cipher, &s->read, s->header, body, &type, &size))
            return A_MAC;
        if (size > 16384)
            return A_OVERFLOW;
    } else if (type == APP) {
        return A_UNEXPECTED;
    }
    if (type == HANDSHAKE) {
        if (!size)
            return A_UNEXPECTED;
        s->total += size;
        return drain(s);
    }
    if (s->at != s->total)
        return A_UNEXPECTED;
    if (type == ALERT) {
        if (size != 2)
            return A_DECODE;
        if (body[1] == 0 && s->state == S_APP) {
            vault_wipe(&s->read, sizeof s->read); /* close_notify; keep the write keys */
            s->phase = TLS_DONE;
            return 0;
        }
        return body[1] == 90 && s->state == S_APP ? 0 : SILENT; /* user_canceled, then close_notify */
    }
    if (type != APP || s->state != S_APP)
        return A_UNEXPECTED;
    return !size || (data && data(context, body, size)) ? 0 : A_INTERNAL;
}

int tls_server_read(tls_server_t *s, const uint8_t *src, size_t n, tls_data_fn *data, void *context)
{
    if (s->phase >= TLS_DONE)
        return -1;
    if (busy(s))
        return 0;
    unsigned used = 0;
    while (used < n && s->headers < 5)
        s->header[s->headers++] = src[used++];
    if (s->headers != 5)
        return (int)used;
    unsigned type = s->header[0], size = word(s->header + 3);
    if (!s->have && s->at) {
        memmove(s->wire, s->wire + s->at, s->total - s->at);
        s->total -= s->at;
        s->at = 0;
    }
    if (type < CCS || type > APP)
        return fail(s, A_UNEXPECTED);
    if (s->header[1] != 3 || !size)
        return fail(s, A_DECODE);
    /* Section 5.1 and 5.2: at most 2^14 bytes in the clear, 2^14 + 256 sealed. */
    if (size > (s->reading && type == APP ? 16384u + 256 : 16384u) || size > TLS_WIRE - s->total)
        return fail(s, A_OVERFLOW);
    unsigned count = size - s->have;
    if (count > n - used)
        count = (unsigned)(n - used);
    memcpy(s->wire + s->total + s->have, src + used, count);
    s->have += count;
    if (s->have == size) {
        s->headers = 0;
        s->have = 0;
        unsigned r = record(s, size, data, context);
        if (r)
            return fail(s, r);
    }
    return (int)(used + count);
}

/* Steps of the current job. 0 once done and its result used, MORE while
 * steps remain, else an alert. */
static unsigned work(tls_server_t *s)
{
    switch (s->job) {
    case J_KEYGEN:
    case J_SHARE: {
        uint8_t out[65];
        bool ok;
        if (s->group == X25519) {
            if (!tls_x_step(&s->u.ladder, X_BUDGET))
                return MORE;
            ok = tls_x_finish(&s->u.ladder, out);
        } else {
            if (!ec_step(&s->u.ec, TLS_BUDGET))
                return MORE;
            ok = ec_mul_result(&s->u.ec, out);
            if (s->job == J_SHARE)
                memmove(out, out + 1, 32); /* the x coordinate */
        }
        unsigned job = s->job, r;
        s->job = 0;
        if (!ok)
            r = job == J_SHARE ? A_PARAMETER : A_INTERNAL;
        else if (job == J_KEYGEN) {
            memcpy(s->mine, out, s->group == X25519 ? 32 : 65);
            r = start_share(s);
        } else
            r = stage_flight(s, out);
        vault_wipe(out, sizeof out);
        return r;
    }
    case J_SIGN: {
        uint8_t r[32], v[32];
        if (!ec_step(&s->u.ec, TLS_BUDGET))
            return MORE;
        s->job = 0;
        bool ok = ec_sign_result(&s->u.ec, r, v);
        if (ok)
            stage_end(s, r, v);
        vault_wipe(r, sizeof r);
        return ok ? 0 : A_INTERNAL;
    }
    default:
        return A_INTERNAL;
    }
}

/* Sends staged handshake bytes: the ServerHello or HelloRetryRequest in
 * the clear, one ChangeCipherSpec in compatibility mode, the rest sealed. */
static int emit(tls_server_t *s, uint8_t *out)
{
    int size;
    if (s->out_at < s->clear_end) {
        unsigned n = s->clear_end - s->out_at;
        if (n > TLS_SEND - 5)
            n = TLS_SEND - 5;
        out[0] = HANDSHAKE;
        put(out + 1, 0x303);
        put(out + 3, n);
        memcpy(out + 5, s->wire + s->out_at, n);
        s->out_at += n;
        size = (int)(5 + n);
    } else if (s->compat && !s->ccs_sent) {
        memcpy(out, "\x14\x03\x03\x00\x01\x01", 6);
        s->ccs_sent = true;
        size = 6;
    } else {
        unsigned n = s->out_end - s->out_at;
        if (n > TLS_DATA)
            n = TLS_DATA;
        size_t sealed = tls_record_seal(13, s->cipher, &s->write, HANDSHAKE, s->wire + s->out_at, n, out);
        if (!sealed)
            return fail(s, A_INTERNAL);
        s->writing = true;
        s->out_at += n;
        size = (int)sealed;
    }
    if (s->out_at == s->out_end && (!s->compat || s->ccs_sent)) {
        s->out_at = s->out_end = s->clear_end = 0;
        if (s->state == S_FINISHED)
            tls_traffic13(32, s->cipher, &s->write, s->server);
    }
    return size;
}

/* Our KeyUpdate, after the client asked for one. */
static int update(tls_server_t *s, uint8_t *out)
{
    static const uint8_t message[5] = {KEY_UPDATE, 0, 0, 1, 0};
    s->pending = 0;
    size_t n = tls_record_seal(13, s->cipher, &s->write, HANDSHAKE, message, sizeof message, out);
    if (!n)
        return fail(s, A_INTERNAL);
    tls_expand_label(32, s->server, "traffic upd", NULL, 0, s->server, 32);
    tls_traffic13(32, s->cipher, &s->write, s->server);
    return (int)n;
}

int tls_server_poll(tls_server_t *s, uint8_t out[TLS_SEND])
{
    if (s->phase == TLS_FAILED) {
        unsigned n = s->bye_size;
        if (!n)
            return -1;
        memcpy(out, s->bye, n);
        vault_wipe(s->bye, sizeof s->bye);
        s->bye_size = 0;
        return (int)n;
    }
    if (s->phase >= TLS_DONE)
        return 0;
    if (s->job) {
        unsigned r = work(s);
        if (r == MORE)
            return 0;
        if (r) {
            fail(s, r);
            return tls_server_poll(s, out);
        }
    }
    for (;;) {
        if (s->job)
            return 0;
        if (s->out_end) {
            int n = emit(s, out);
            return n < 0 ? tls_server_poll(s, out) : n;
        }
        if (s->pending) {
            int n = update(s, out);
            return n < 0 ? tls_server_poll(s, out) : n;
        }
        unsigned at = s->at, r = drain(s);
        if (r) {
            fail(s, r);
            return tls_server_poll(s, out);
        }
        if (!busy(s) && (s->at == at || s->phase == TLS_DONE))
            return 0;
    }
}

int tls_server_write(tls_server_t *s, const uint8_t *data, size_t size, uint8_t out[TLS_SEND])
{
    if (s->phase != TLS_ACTIVE || size > TLS_DATA)
        return fail(s, s->phase == TLS_ACTIVE ? A_INTERNAL : 0);
    if (busy(s))
        return 0;
    size_t n = tls_record_seal(13, s->cipher, &s->write, APP, data, size, out);
    return n ? (int)n : fail(s, A_INTERNAL);
}

int tls_server_close(tls_server_t *s, uint8_t out[TLS_SEND])
{
    static const uint8_t notify[2] = {1, 0};
    size_t n = 0;
    if ((s->phase == TLS_ACTIVE || s->phase == TLS_DONE) && !busy(s))
        n = tls_record_seal(13, s->cipher, &s->write, ALERT, notify, 2, out);
    tls_server_clear(s);
    return (int)n;
}

bool tls_server_begin(tls_server_t *s, const tls_identity_t *id, const uint8_t randomness[64])
{
    tls_server_clear(s);
    if (!id || !id->cert || !id->key || !id->cert_size || id->cert_size > TLS_IDENTITY_MAX ||
        tls_equal(randomness, zeros, 32) || tls_equal(randomness + 32, zeros, 32))
        return false;
    s->id = id;
    s->phase = TLS_HANDSHAKE;
    s->state = S_HELLO;
    memcpy(s->random, randomness, 32);
    memcpy(s->seed, randomness + 32, 32);
    tls_digest_begin(&s->transcript, 32);
    return true;
}
