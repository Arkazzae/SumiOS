/* TLS client: TLS 1.3 (RFC 8446) and TLS 1.2 (RFC 5246) with ECDHE and
 * AEAD suites only (RFC 5289, RFC 7905), the extended master secret
 * (RFC 7627) and renegotiation_info without renegotiation (RFC 5746).
 *
 * Handshake bytes stay in wire while a key share, a certificate path or
 * a signature is worked out in budgeted steps; tls_read takes nothing
 * until tls_poll has finished, so the bytes under check cannot change.
 * Flights the client sends are staged in wire too and leave in records
 * of at most TLS_SEND bytes. */
#include "client.h"

enum { CCS = 20, ALERT = 21, HANDSHAKE = 22, APP = 23 };
enum {
    HELLO_REQUEST = 0, CLIENT_HELLO = 1, SERVER_HELLO = 2, TICKET = 4, EXTENSIONS = 8,
    CERTIFICATE = 11, KEY_EXCHANGE = 12, REQUEST = 13, HELLO_DONE = 14, VERIFY = 15,
    CLIENT_KEY = 16, FINISHED = 20, KEY_UPDATE = 24, MESSAGE_HASH = 254,
};
/* What the client expects next. */
enum {
    S_HELLO = 1, S_EXTENSIONS, S_REQUEST, S_CERT, S_VERIFY, S_FINISHED,
    S12_CERT, S12_KEY, S12_REQUEST, S12_DONE, S12_CCS, S12_FINISHED, S_APP,
};
/* Work tls_poll does in steps. */
enum { J_HELLO = 1, J_KEYGEN, J_SHARE, J_CHAIN, J_VERIFY, J_SIGN, J_CHECK };
enum { P_FINISHED = 1, P_UPDATE };
enum { X_BUDGET = 12 }; /* X25519 bit operations per call */
enum { X25519 = 29, P256 = 23, P384 = 24 };

/* Public key size of a group, the shared secret is the x coordinate. */
static unsigned share_size(unsigned group)
{
    return group == X25519 ? 32 : group == P256 ? 65 : group == P384 ? 97 : 0;
}

static const ec_curve_t *curve(unsigned group)
{
    return group == P256 ? &ec_p256 : &ec_p384;
}

static const uint8_t retry_random[32] = {
    0xcf,0x21,0xad,0x74,0xe5,0x9a,0x61,0x11,0xbe,0x1d,0x8c,0x02,0x1e,0x65,0xb8,0x91,
    0xc2,0xa2,0x11,0x16,0x7a,0xbb,0x8c,0x5e,0x07,0x9e,0x09,0xe2,0xc8,0xa8,0x33,0x9c,
};
static const uint8_t sigalgs[] = {4,3, 5,3, 8,4, 8,5, 8,6, 4,1, 5,1, 6,1};
static const uint8_t zeros[64];

static unsigned word(const uint8_t *p) { return p[0] * 256u + p[1]; }
static unsigned length(const uint8_t *p) { return p[0] * 65536u + word(p + 1); }
static void put(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put3(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 16); put(p + 1, v); }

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

/* Transcript. */
static void add(tls_client_t *t, const uint8_t *p, size_t n)
{
    tls_digest_add(&t->transcript[0], p, n);
    tls_digest_add(&t->transcript[1], p, n);
}

static void transcript(const tls_client_t *t, unsigned size, uint8_t *out)
{
    tls_digest_peek(&t->transcript[size == 48], out);
}

/* Secrets drawn from the seed, one label each. */
static void derive(const tls_client_t *t, const char *label, unsigned size, uint8_t *out)
{
    tls_hmac(size, t->seed, 32, (const uint8_t *)label, strlen(label), out);
}

static unsigned key_size(const tls_client_t *t)
{
    return t->cipher == TLS_AES128 ? 16 : 32;
}

/* Records. */
static void nonce(const tls_client_t *t, const tls_traffic_t *k, uint8_t out[12])
{
    memcpy(out, k->iv, 12);
    for (unsigned i = 0; i < 8; ++i) {
        uint8_t b = (uint8_t)(k->sequence >> (8 * i));
        if (t->version == 12 && t->cipher != TLS_CHACHA)
            out[11 - i] = b; /* 4 implicit bytes, then the explicit part */
        else
            out[11 - i] ^= b;
    }
}

static void additional(const tls_traffic_t *k, unsigned type, unsigned size, uint8_t aad[13])
{
    for (unsigned i = 0; i < 8; ++i)
        aad[i] = (uint8_t)(k->sequence >> (56 - 8 * i));
    aad[8] = (uint8_t)type;
    put(aad + 9, 0x303);
    put(aad + 11, size);
}

static int seal(tls_client_t *t, unsigned type, const uint8_t *data, size_t n, uint8_t *out)
{
    uint8_t iv[12], aad[13];
    if (n > TLS_DATA || t->write.sequence == UINT64_MAX)
        return fail(t);
    nonce(t, &t->write, iv);
    put(out + 1, 0x303);
    uint8_t *text;
    size_t size;
    if (t->version == 13) {
        out[0] = APP;
        text = out + 5;
        memcpy(text, data, n);
        text[n] = (uint8_t)type;
        size = n + 1;
        put(out + 3, (unsigned)size + 16);
        memcpy(aad, out, 5);
        tls_seal(t->cipher, t->write.key, iv, aad, 5, text, size, text + size);
    } else {
        size_t explicit = t->cipher == TLS_CHACHA ? 0 : 8;
        out[0] = (uint8_t)type;
        memcpy(out + 5, iv + 4, explicit);
        text = out + 5 + explicit;
        memcpy(text, data, n);
        size = n;
        put(out + 3, explicit + size + 16);
        additional(&t->write, type, (unsigned)size, aad);
        tls_seal(t->cipher, t->write.key, iv, aad, 13, text, size, text + size);
        size += explicit;
    }
    ++t->write.sequence;
    return (int)(5 + size + 16);
}

/* Opens the record at wire + total in place. Leaves the plaintext there. */
static bool unseal(tls_client_t *t, unsigned *type, unsigned *size)
{
    uint8_t iv[12], aad[13], *body = t->wire + t->total;
    unsigned n = *size;
    if (t->read.sequence == UINT64_MAX)
        return false;
    nonce(t, &t->read, iv);
    if (t->version == 13) {
        if (*type != APP || n < 17)
            return false;
        memcpy(aad, t->header, 5);
        n -= 16; /* TLSInnerPlaintext, padding included, at most 2^14 + 1 bytes */
        if (n > 16385 || !tls_open(t->cipher, t->read.key, iv, aad, 5, body, n, body + n))
            return false;
        while (n && !body[n - 1])
            --n;
        if (!n)
            return false;
        *type = body[--n];
    } else {
        unsigned explicit = t->cipher == TLS_CHACHA ? 0 : 8;
        if (n < explicit + 16)
            return false;
        memcpy(iv + 4, body, explicit);
        n -= explicit + 16;
        additional(&t->read, *type, n, aad);
        if (!tls_open(t->cipher, t->read.key, iv, aad, 13, body + explicit, n, body + explicit + n))
            return false;
        memmove(body, body + explicit, n);
    }
    ++t->read.sequence;
    *size = n;
    return n <= 16384;
}

/* TLS 1.3 key schedule, section 7.1. */
static void keys13(tls_client_t *t, tls_traffic_t *k, const uint8_t *secret)
{
    tls_expand_label(t->hash, secret, "key", NULL, 0, k->key, key_size(t));
    tls_expand_label(t->hash, secret, "iv", NULL, 0, k->iv, 12);
    k->sequence = 0;
}

static void from_transcript(tls_client_t *t, const uint8_t *secret, const char *label, uint8_t *out)
{
    uint8_t hash[48];
    transcript(t, t->hash, hash);
    tls_expand_label(t->hash, secret, label, hash, t->hash, out, t->hash);
}

static void derived(tls_client_t *t, uint8_t *secret)
{
    uint8_t empty[48];
    tls_hash(t->hash, zeros, 0, empty);
    tls_expand_label(t->hash, secret, "derived", empty, t->hash, secret, t->hash);
}

static void handshake_keys(tls_client_t *t, const uint8_t *shared, unsigned size)
{
    tls_extract(t->hash, NULL, NULL, 0, t->secret);
    derived(t, t->secret);
    tls_extract(t->hash, t->secret, shared, size, t->secret);
    from_transcript(t, t->secret, "c hs traffic", t->client);
    from_transcript(t, t->secret, "s hs traffic", t->server);
    keys13(t, &t->read, t->server);
    keys13(t, &t->write, t->client);
    t->reading = t->writing = true;
    derived(t, t->secret);
    tls_extract(t->hash, t->secret, NULL, 0, t->secret);
}

static void finished13(tls_client_t *t, const uint8_t *secret, uint8_t *out)
{
    uint8_t key[48], hash[48];
    tls_expand_label(t->hash, secret, "finished", NULL, 0, key, t->hash);
    transcript(t, t->hash, hash);
    tls_hmac(t->hash, key, t->hash, hash, t->hash, out);
    vault_wipe(key, sizeof key);
}

/* TLS 1.2 keys, RFC 5246 section 6.3 and RFC 7627 section 4. */
static void keys12(tls_client_t *t, const uint8_t *shared, unsigned size)
{
    uint8_t block[2 * 32 + 2 * 12], hash[48];
    if (t->ems) {
        transcript(t, t->hash, hash);
        tls_prf(t->hash, shared, size, "extended master secret", hash, t->hash, zeros, 0, t->secret, 48);
    } else {
        tls_prf(t->hash, shared, size, "master secret", t->random, 32, t->server_random, 32, t->secret, 48);
    }
    unsigned k = key_size(t), iv = t->cipher == TLS_CHACHA ? 12 : 4;
    tls_prf(t->hash, t->secret, 48, "key expansion", t->server_random, 32, t->random, 32, block, 2 * k + 2 * iv);
    memset(&t->write, 0, sizeof t->write);
    memset(&t->read, 0, sizeof t->read);
    memcpy(t->write.key, block, k);
    memcpy(t->read.key, block + k, k);
    memcpy(t->write.iv, block + 2 * k, iv);
    memcpy(t->read.iv, block + 2 * k + iv, iv);
    vault_wipe(block, sizeof block);
}

static void finished12(tls_client_t *t, const char *label, uint8_t out[12])
{
    uint8_t hash[48];
    transcript(t, t->hash, hash);
    tls_prf(t->hash, t->secret, 48, label, hash, t->hash, zeros, 0, out, 12);
}

/* ClientHello, section 4.1.2, for both versions. Returns its size. */
static unsigned hello(tls_client_t *t, uint8_t *b, const uint8_t *cookie, unsigned cookie_size)
{
    static const uint8_t suites[] = {0,18, 0x13,3, 0x13,1, 0x13,2, 0xcc,0xa9, 0xcc,0xa8,
                                     0xc0,0x2b, 0xc0,0x2f, 0xc0,0x2c, 0xc0,0x30, 1,0};
    static const uint8_t fixed[] = {
        0,23,0,0,                            /* extended_master_secret */
        0xff,1,0,1,0,                        /* renegotiation_info, empty */
        0,10,0,8,0,6,0,29,0,23,0,24,         /* X25519, secp256r1, secp384r1 */
        0,11,0,2,1,0,                        /* uncompressed points */
        0,43,0,5,4,3,4,3,3,                  /* TLS 1.3, TLS 1.2 */
        0,13,0,18,0,16,                      /* signature_algorithms */
    };
    b[0] = CLIENT_HELLO;
    put(b + 4, 0x303);
    memcpy(b + 6, t->random, 32);
    b[38] = 0; /* no session ID */
    memcpy(b + 39, suites, sizeof suites);
    unsigned n = 39 + sizeof suites + 2;
    uint8_t ip[16];
    if (!tls_host(t->peer.name, ip)) {
        unsigned name = (unsigned)strlen(t->peer.name);
        put(b + n, 0);
        put(b + n + 2, name + 5);
        put(b + n + 4, name + 3);
        b[n + 6] = 0;
        put(b + n + 7, name);
        memcpy(b + n + 9, t->peer.name, name);
        n += 9 + name;
    }
    memcpy(b + n, fixed, sizeof fixed);
    n += sizeof fixed;
    memcpy(b + n, sigalgs, sizeof sigalgs);
    n += sizeof sigalgs;
    if (t->peer.alpn) {
        memcpy(b + n, "\0\x10\0\x0b\0\x09\x08http/1.1", 15);
        n += 15;
    }
    if (cookie) {
        put(b + n, 44);
        put(b + n + 2, cookie_size + 2);
        put(b + n + 4, cookie_size);
        memcpy(b + n + 6, cookie, cookie_size);
        n += 6 + cookie_size;
    }
    unsigned share = share_size(t->group);
    put(b + n, 51);
    put(b + n + 2, share + 6);
    put(b + n + 4, share + 4);
    put(b + n + 6, t->group);
    put(b + n + 8, share);
    memcpy(b + n + 10, t->share, share);
    n += 10 + share;
    put(b + 39 + sizeof suites, n - 41 - (unsigned)sizeof suites);
    put3(b + 1, n - 4);
    add(t, b, n);
    return n;
}

static bool stage_room(const tls_client_t *t, unsigned n)
{
    return n <= TLS_WIRE - t->out_end;
}

/* Starts the client's TLS 1.3 or TLS 1.2 flight at the start of wire. */
static void stage_reset(tls_client_t *t)
{
    t->at = t->total = 0;
    t->out_at = t->out_end = 0;
}

/* Client Certificate message, empty when there is no certificate or no
 * scheme the server accepts. */
static bool stage_certificate(tls_client_t *t)
{
    unsigned size = t->scheme ? (unsigned)t->peer.cert_size : 0, context = t->version == 13;
    unsigned entry = size ? 3 + size + 2 * context : 0;
    uint8_t *b = t->wire + t->out_end;
    if (!stage_room(t, 4 + context + 3 + entry) || size > 0xffff)
        return false;
    b[0] = CERTIFICATE;
    put3(b + 1, context + 3 + entry);
    b[4] = 0; /* empty certificate_request_context */
    put3(b + 4 + context, entry);
    if (size) {
        put3(b + 7 + context, size);
        memcpy(b + 10 + context, t->peer.cert, size);
        if (context)
            put(b + 10 + context + size, 0);
    }
    unsigned n = 4 + context + 3 + entry;
    add(t, b, n);
    t->out_end += n;
    return true;
}

/* CertificateVerify: start the signature into the staging area. */
static bool start_signature(tls_client_t *t)
{
    tls_private_t key;
    tls_scheme_t s;
    uint8_t hash[64];
    if (tls_private_read(t->peer.key, t->peer.key_size, &key) || !tls_scheme(t->scheme, t->version == 13, &s) ||
        !stage_room(t, 8 + TLS_RSA_BYTES))
        return false;
    if (t->version == 13) {
        static const char context[] = "TLS 1.3, client CertificateVerify";
        uint8_t content[64 + sizeof context + 48];
        memset(content, 32, 64);
        memcpy(content + 64, context, sizeof context);
        transcript(t, t->hash, content + 64 + sizeof context);
        tls_hash(s.hash, content, 64 + sizeof context + t->hash, hash);
    } else {
        transcript(t, s.hash, hash);
    }
    memcpy(t->proof, hash, s.hash);
    uint8_t *io = t->wire + t->out_end + 8;
    if (key.type == TLS_KEY_RSA) {
        uint8_t salt[64];
        tls_hmac(64, t->seed, 32, (const uint8_t *)"salt", 4, salt);
        tls_rsa_encode(&key.rsa, s.kind == TLS_PSS ? s.salt : -1, salt, s.hash, hash, io);
        tls_rsa_sign_start(&t->u.sign);
        vault_wipe(salt, sizeof salt);
    } else {
        /* k from the seed, the key and the hash, so a repeated seed alone gives nothing away. */
        uint8_t k[32];
        for (uint8_t counter = 0;; ++counter) {
            tls_hmac_t h;
            tls_hmac_begin(&h, 32, t->seed, 32);
            tls_hmac_add(&h, "ecdsa", 5);
            tls_hmac_add(&h, key.d, 32);
            tls_hmac_add(&h, hash, s.hash);
            tls_hmac_add(&h, &counter, 1);
            tls_hmac_end(&h, k);
            if (ec_scalar_ok(&ec_p256, k))
                break;
            if (counter == 8)
                return false;
        }
        bool ok = ec_sign_start(&t->u.ec, &ec_p256, key.d, k, hash, s.hash);
        vault_wipe(k, sizeof k);
        if (!ok)
            return false;
    }
    t->job = J_SIGN;
    return true;
}

/* The signature is in place: write the message around it. */
static void stage_verify(tls_client_t *t, unsigned size)
{
    uint8_t *b = t->wire + t->out_end;
    b[0] = VERIFY;
    put3(b + 1, size + 4);
    put(b + 4, t->scheme);
    put(b + 6, size);
    add(t, b, size + 8);
    t->out_end += size + 8;
}

static void stage_finished13(tls_client_t *t)
{
    uint8_t *b = t->wire + t->out_end;
    b[0] = FINISHED;
    put3(b + 1, t->hash);
    finished13(t, t->client, b + 4);
    add(t, b, 4 + t->hash);
    t->out_end += 4 + t->hash;
}

/* After the client's signature, or without one: finish the flight. */
static bool flight_done(tls_client_t *t)
{
    if (t->version == 13) {
        if (!stage_room(t, 4 + 48))
            return false;
        stage_finished13(t);
    }
    return true;
}

/* TLS 1.2 after the key exchange: ClientKeyExchange, keys, CertificateVerify. */
static bool flight12(tls_client_t *t, const uint8_t *shared, unsigned size)
{
    unsigned share = share_size(t->group);
    uint8_t *b = t->wire + t->out_end;
    if (!stage_room(t, 5 + share))
        return false;
    b[0] = CLIENT_KEY;
    put3(b + 1, share + 1);
    b[4] = (uint8_t)share;
    memcpy(b + 5, t->share, share);
    add(t, b, 5 + share);
    t->out_end += 5 + share;
    keys12(t, shared, size);
    if (t->scheme && t->peer.cert)
        return start_signature(t);
    return flight_done(t);
}

/* The second ClientHello goes after the retry request, which holds the cookie. */
static bool stage_retry(tls_client_t *t)
{
    t->out_at = t->out_end = t->total;
    if (!stage_room(t, 600 + t->mark_size))
        return false;
    t->out_end += hello(t, t->wire + t->out_end, t->mark_size ? t->wire + t->mark : NULL, t->mark_size);
    t->state = S_HELLO;
    return true;
}

/* Key shares. */
static bool start_share(tls_client_t *t, const uint8_t *point, unsigned size)
{
    uint8_t k[48];
    bool ok = size == share_size(t->group);
    if (t->group == X25519) {
        derive(t, "x25519", 32, k);
        if (ok)
            tls_x_start(&t->u.ladder, k, point);
    } else {
        const ec_curve_t *c = curve(t->group);
        ec_point_t q;
        derive(t, t->group == P256 ? "p-256" : "p-384", (unsigned)ec_size(c), k);
        ok = ok && ec_point_read(c, &q, point, size) && ec_scalar_ok(c, k);
        if (ok)
            ec_mul_start(&t->u.ec, c, k, &q);
    }
    vault_wipe(k, sizeof k);
    t->job = J_SHARE;
    return ok;
}

static bool start_keygen(tls_client_t *t)
{
    uint8_t k[48];
    const ec_curve_t *c = curve(t->group);
    derive(t, t->group == P256 ? "p-256" : "p-384", (unsigned)ec_size(c), k);
    bool ok = ec_scalar_ok(c, k);
    if (ok)
        ec_mul_start(&t->u.ec, c, k, NULL);
    vault_wipe(k, sizeof k);
    t->job = J_KEYGEN;
    return ok;
}

/* Extensions in a server message. Each seen once, each one offered. */
typedef struct {
    const uint8_t *p[8];
    unsigned n[8];
    unsigned seen;
} found_t;
enum { E_NAME, E_EMS, E_RENEGOTIATION, E_FORMATS, E_ALPN, E_VERSION, E_SHARE, E_COOKIE };

static bool extensions(const uint8_t *p, unsigned n, unsigned allowed, found_t *f)
{
    static const uint16_t ids[] = {0, 23, 0xff01, 11, 16, 43, 51, 44};
    memset(f, 0, sizeof *f);
    while (n) {
        if (n < 4 || word(p + 2) > n - 4)
            return false;
        unsigned id = word(p), size = word(p + 2), which = 8;
        for (unsigned i = 0; i < 8; ++i)
            if (ids[i] == id)
                which = i;
        if (id == 10 && (allowed & 1u << 31)) {
            /* supported_groups in EncryptedExtensions: informational. */
        } else if (which == 8 || !(allowed & 1u << which) || (f->seen & 1u << which)) {
            return false;
        } else {
            f->seen |= 1u << which;
            f->p[which] = p + 4;
            f->n[which] = size;
        }
        p += 4 + size;
        n -= 4 + size;
    }
    return true;
}

/* Checks the extensions both versions may answer. */
static bool answers(tls_client_t *t, const found_t *f)
{
    if ((f->seen & 1u << E_NAME) && f->n[E_NAME])
        return false;
    if (f->seen & 1u << E_ALPN) {
        if (f->n[E_ALPN] != 11 || memcmp(f->p[E_ALPN], "\0\x09\x08http/1.1", 11))
            return false;
        t->alpn = true;
    }
    return true;
}

static bool suite13(tls_client_t *t, unsigned suite)
{
    t->suite = (uint16_t)suite;
    t->hash = suite == 0x1302 ? 48 : 32;
    t->cipher = suite == 0x1303 ? TLS_CHACHA : suite == 0x1301 ? TLS_AES128 : suite == 0x1302 ? TLS_AES256 : 0;
    return t->cipher != 0;
}

static bool suite12(tls_client_t *t, unsigned suite)
{
    t->suite = (uint16_t)suite;
    t->hash = suite == 0xc02c || suite == 0xc030 ? 48 : 32;
    switch (suite) {
    case 0xcca8: case 0xcca9: t->cipher = TLS_CHACHA; return true;
    case 0xc02b: case 0xc02f: t->cipher = TLS_AES128; return true;
    case 0xc02c: case 0xc030: t->cipher = TLS_AES256; return true;
    default: return false;
    }
}

/* ServerHello or HelloRetryRequest, section 4.1.3. */
static bool server_hello(tls_client_t *t, const uint8_t *m, unsigned n)
{
    const uint8_t *b = m + 4;
    if (n < 38 || word(b) != 0x303 || b[34] > 32 || n < 38u + b[34])
        return false;
    unsigned sid = b[34], i = 38 + sid, suite = word(b + 35 + sid);
    if (b[37 + sid])
        return false;
    unsigned ext = 0;
    if (i < n) {
        if (n - i < 2 || word(b + i) != n - i - 2)
            return false;
        ext = n - i - 2;
        i += 2;
    }
    bool retry = !memcmp(b + 2, retry_random, 32);
    found_t f;
    unsigned common = 1u << E_VERSION | 1u << E_SHARE | (retry ? 1u << E_COOKIE : 0);
    unsigned older = 1u << E_EMS | 1u << E_RENEGOTIATION | 1u << E_FORMATS |
                     (t->peer.alpn ? 1u << E_ALPN : 0) | 1u << E_NAME | 1u << E_VERSION;
    if (!extensions(b + i, ext, common | older, &f))
        return false;
    bool v13 = f.seen & 1u << E_VERSION;
    if (v13 && (f.n[E_VERSION] != 2 || word(f.p[E_VERSION]) != 0x304))
        return false;
    if (v13) {
        if (sid || (f.seen & older & ~(1u << E_VERSION)) || (!retry && !(f.seen & 1u << E_SHARE)) ||
            (t->retried && (retry || suite != t->suite)) || !suite13(t, suite))
            return false;
        t->version = 13;
        if (retry) {
            /* Ask again, with a P-256 or P-384 share when asked for one.
             * Section 4.4.1: the first ClientHello becomes a message_hash. */
            bool share = f.seen & 1u << E_SHARE;
            unsigned group = share && f.n[E_SHARE] == 2 ? word(f.p[E_SHARE]) : 0;
            if ((share && group != P256 && group != P384) ||
                (!share && !(f.seen & 1u << E_COOKIE)) || t->at != t->total)
                return false;
            if (f.seen & 1u << E_COOKIE) {
                const uint8_t *c = f.p[E_COOKIE];
                if (f.n[E_COOKIE] < 3 || word(c) != f.n[E_COOKIE] - 2)
                    return false;
                t->mark = (uint16_t)(c + 2 - t->wire);
                t->mark_size = (uint16_t)(f.n[E_COOKIE] - 2);
            }
            uint8_t hash[48], head[4] = {MESSAGE_HASH, 0, 0, t->hash};
            tls_digest_t *d = &t->transcript[t->hash == 48];
            tls_digest_peek(d, hash);
            tls_digest_begin(d, t->hash);
            tls_digest_add(d, head, 4);
            tls_digest_add(d, hash, t->hash);
            tls_digest_add(d, m, 4 + n);
            t->retried = true;
            if (!share)
                return stage_retry(t);
            t->group = (uint16_t)group;
            return start_keygen(t);
        }
        const uint8_t *s = f.p[E_SHARE];
        if (f.n[E_SHARE] < 4 || word(s) != t->group || word(s + 2) != f.n[E_SHARE] - 4 || t->at != t->total)
            return false;
        add(t, m, 4 + n);
        t->state = S_EXTENSIONS;
        return start_share(t, s + 4, f.n[E_SHARE] - 4);
    }
    /* TLS 1.2. A server that could do TLS 1.3 says so in its random,
     * section 4.1.3; then someone removed TLS 1.3 from the ClientHello. */
    if (retry || t->retried || (f.seen & common) || !memcmp(b + 26, "DOWNGRD", 7) || !suite12(t, suite) ||
        !answers(t, &f))
        return false;
    if ((f.seen & 1u << E_RENEGOTIATION) && (f.n[E_RENEGOTIATION] != 1 || f.p[E_RENEGOTIATION][0]))
        return false;
    if ((f.seen & 1u << E_EMS) && f.n[E_EMS])
        return false;
    if (f.seen & 1u << E_FORMATS) {
        const uint8_t *p = f.p[E_FORMATS];
        if (!f.n[E_FORMATS] || p[0] != f.n[E_FORMATS] - 1 || !memchr(p + 1, 0, p[0]))
            return false;
    }
    t->version = 12;
    t->ems = f.seen & 1u << E_EMS;
    memcpy(t->server_random, b + 2, 32);
    add(t, m, 4 + n);
    t->state = S12_CERT;
    return true;
}

static bool encrypted_extensions(tls_client_t *t, const uint8_t *m, unsigned n)
{
    found_t f;
    unsigned allowed = 1u << E_NAME | (t->peer.alpn ? 1u << E_ALPN : 0) | 1u << 31;
    if (n < 2 || word(m + 4) != n - 2 || !extensions(m + 6, n - 2, allowed, &f) || !answers(t, &f))
        return false;
    add(t, m, 4 + n);
    t->state = S_REQUEST;
    return true;
}

/* The client's answer to a CertificateRequest: a scheme its key can make. */
static void choose(tls_client_t *t, const uint8_t *list, unsigned n)
{
    static const uint16_t rsa13[] = {0x804, 0x805, 0x806}, rsa12[] = {0x804, 0x401, 0x805, 0x501};
    static const uint16_t ec13[] = {0x403}, ec12[] = {0x403, 0x503};
    tls_private_t key;
    t->scheme = 0;
    if (!t->peer.cert || tls_private_read(t->peer.key, t->peer.key_size, &key))
        return;
    const uint16_t *want;
    unsigned count;
    if (key.type == TLS_KEY_RSA) {
        want = t->version == 13 ? rsa13 : rsa12;
        count = t->version == 13 ? 3 : 4;
    } else {
        want = t->version == 13 ? ec13 : ec12;
        count = t->version == 13 ? 1 : 2;
    }
    for (unsigned w = 0; w < count && !t->scheme; ++w)
        for (unsigned i = 0; i + 1 < n; i += 2)
            if (word(list + i) == want[w])
                t->scheme = want[w];
}

static bool request13(tls_client_t *t, const uint8_t *m, unsigned n)
{
    const uint8_t *b = m + 4;
    if (n < 3 || b[0] || word(b + 1) != n - 3)
        return false;
    const uint8_t *algs = NULL;
    unsigned algs_size = 0;
    for (unsigned i = 3; i < n;) {
        if (n - i < 4 || word(b + i + 2) > n - i - 4)
            return false;
        unsigned id = word(b + i), size = word(b + i + 2);
        if (id == 13) {
            if (algs || size < 4 || word(b + i + 4) != size - 2 || size % 2)
                return false;
            algs = b + i + 6;
            algs_size = size - 2;
        }
        i += 4 + size;
    }
    if (!algs)
        return false;
    choose(t, algs, algs_size);
    t->requested = true;
    add(t, m, 4 + n);
    return true;
}

static bool request12(tls_client_t *t, const uint8_t *m, unsigned n)
{
    const uint8_t *b = m + 4;
    if (n < 1 || n < 1u + b[0] + 2)
        return false;
    unsigned types = b[0], i = 1 + types, algs = word(b + i);
    if (algs % 2 || algs > n - i - 2 || n - i - 2 - algs < 2 || word(b + i + 2 + algs) != n - i - 4 - algs)
        return false;
    choose(t, b + i + 2, algs);
    if (t->scheme) {
        bool rsa = (t->scheme & 255) != 3;
        if (!memchr(b + 1, rsa ? 1 : 64, types))
            t->scheme = 0;
    }
    t->requested = true;
    add(t, m, 4 + n);
    t->state = S12_DONE;
    return true;
}

/* The path is trusted: keep the leaf key, which must suit a TLS 1.2 suite. */
static bool chain_done(tls_client_t *t)
{
    if (!tls_chain_leaf(&t->chain, t->wire, &t->leaf))
        return false;
    bool ecdsa = t->suite == 0xcca9 || t->suite == 0xc02b || t->suite == 0xc02c;
    return t->version == 13 || ecdsa == (t->leaf.type != TLS_KEY_RSA);
}

static bool certificate(tls_client_t *t, const uint8_t *m, unsigned n)
{
    const uint8_t *b = m + 4;
    unsigned context = t->version == 13, i = context + 3;
    if (n < i || (context && b[0]) || length(b + context) != n - i)
        return false;
    tls_chain_t *c = &t->chain;
    memset(c, 0, sizeof *c);
    while (i < n) {
        if (n - i < 3 || !length(b + i) || length(b + i) > n - i - 3)
            return false;
        unsigned size = length(b + i);
        if (c->count < TLS_CHAIN) {
            c->at[c->count] = (uint16_t)(b + i + 3 - t->wire);
            c->size[c->count] = (uint16_t)size;
            ++c->count;
        }
        i += 3 + size;
        if (context) {
            if (n - i < 2 || word(b + i))
                return false; /* no status or timestamps were asked for */
            i += 2;
        }
    }
    if (!c->count)
        return false;
    add(t, m, 4 + n);
    int r = tls_chain_begin(c, &t->peer, t->wire, &t->u.verify);
    if (r == TLS_CHAIN_CHECK)
        t->job = J_CHAIN;
    return r == TLS_CHAIN_CHECK || (r == TLS_CHAIN_DONE && chain_done(t));
}

/* A signature by the leaf over a hash, section 4.4.3 or RFC 5246 7.4.3. */
static bool start_verify(tls_client_t *t, unsigned code, const uint8_t *hash, const uint8_t *sig, unsigned size)
{
    tls_scheme_t s;
    tls_public_t key;
    tls_key_view(&t->leaf, &key);
    t->job = J_VERIFY;
    return tls_scheme(code, t->version == 13, &s) && tls_verify_start(&t->u.verify, &key, &s, hash, sig, size);
}

static bool verify13(tls_client_t *t, const uint8_t *m, unsigned n)
{
    static const char context[] = "TLS 1.3, server CertificateVerify";
    const uint8_t *b = m + 4;
    if (n < 4 || word(b + 2) != n - 4)
        return false;
    uint8_t content[64 + sizeof context + 48], hash[64];
    tls_scheme_t s;
    if (!tls_scheme(word(b), true, &s))
        return false;
    memset(content, 32, 64);
    memcpy(content + 64, context, sizeof context);
    transcript(t, t->hash, content + 64 + sizeof context);
    tls_hash(s.hash, content, 64 + sizeof context + t->hash, hash);
    add(t, m, 4 + n);
    t->state = S_FINISHED;
    return start_verify(t, word(b), hash, b + 4, n - 4);
}

static bool key_exchange12(tls_client_t *t, const uint8_t *m, unsigned n)
{
    const uint8_t *b = m + 4;
    if (n < 4 || b[0] != 3 || n < 4u + b[3] + 4)
        return false;
    unsigned group = word(b + 1), size = b[3], params = 4 + size;
    if (!share_size(group) || size != share_size(group) ||
        word(b + params + 2) != n - params - 4)
        return false;
    tls_scheme_t s;
    uint8_t hash[64];
    if (!tls_scheme(word(b + params), false, &s))
        return false;
    tls_digest_t d;
    tls_digest_begin(&d, s.hash);
    tls_digest_add(&d, t->random, 32);
    tls_digest_add(&d, t->server_random, 32);
    tls_digest_add(&d, b, params);
    tls_digest_end(&d, hash);
    t->group = (uint16_t)group;
    t->mark = (uint16_t)(b + 4 - t->wire);
    add(t, m, 4 + n);
    t->state = S12_REQUEST;
    return start_verify(t, word(b + params), hash, b + params + 4, n - params - 4);
}

static bool hello_done(tls_client_t *t, const uint8_t *m, unsigned n)
{
    if (n || t->at != t->total)
        return false;
    add(t, m, 4);
    stage_reset(t);
    if (t->requested && !stage_certificate(t))
        return false;
    /* The pre-master secret is waiting in client. */
    return flight12(t, t->client, t->shared);
}

static bool finished(tls_client_t *t, const uint8_t *m, unsigned n)
{
    uint8_t check[48];
    if (t->version == 12) {
        finished12(t, "server finished", check);
        if (n != 12 || !tls_equal(m + 4, check, 12) || t->at != t->total)
            return false;
        t->state = S_APP;
        t->phase = TLS_ACTIVE;
        vault_wipe(t->secret, sizeof t->secret);
        vault_wipe(t->client, sizeof t->client);
        vault_wipe(t->seed, sizeof t->seed);
        return true;
    }
    finished13(t, t->server, check);
    if (n != t->hash || !tls_equal(m + 4, check, n) || t->at != t->total)
        return false;
    add(t, m, 4 + n);
    /* Application secrets from the transcript up to here. The client's
     * handshake secret stays until its Finished is written. */
    from_transcript(t, t->secret, "s ap traffic", t->server);
    from_transcript(t, t->secret, "c ap traffic", t->secret);
    keys13(t, &t->read, t->server);
    t->state = S_APP;
    stage_reset(t);
    if (t->requested && !stage_certificate(t))
        return false;
    if (t->requested && t->scheme)
        return start_signature(t);
    return flight_done(t);
}

/* KeyUpdate, section 4.6.3. */
static bool key_update(tls_client_t *t, const uint8_t *m, unsigned n)
{
    if (n != 1 || m[4] > 1 || t->at != t->total)
        return false;
    tls_expand_label(t->hash, t->server, "traffic upd", NULL, 0, t->server, t->hash);
    keys13(t, &t->read, t->server);
    if (m[4])
        t->pending = P_UPDATE;
    return true;
}

static bool message(tls_client_t *t, const uint8_t *m, unsigned n)
{
    unsigned type = m[0];
    switch (t->state) {
    case S_HELLO:
        return type == SERVER_HELLO && server_hello(t, m, n);
    case S_EXTENSIONS:
        return type == EXTENSIONS && encrypted_extensions(t, m, n);
    case S_REQUEST:
        if (type == REQUEST) {
            t->state = S_CERT;
            return request13(t, m, n);
        }
        /* fall through */
    case S_CERT:
        t->state = S_VERIFY;
        return type == CERTIFICATE && certificate(t, m, n);
    case S_VERIFY:
        return type == VERIFY && verify13(t, m, n);
    case S_FINISHED:
    case S12_FINISHED:
        return type == FINISHED && finished(t, m, n);
    case S12_CERT:
        t->state = S12_KEY;
        return type == CERTIFICATE && certificate(t, m, n);
    case S12_KEY:
        return type == KEY_EXCHANGE && key_exchange12(t, m, n);
    case S12_REQUEST:
        if (type == REQUEST)
            return request12(t, m, n);
        /* fall through */
    case S12_DONE:
        return type == HELLO_DONE && hello_done(t, m, n);
    case S_APP:
        if (t->version == 13 && type == TICKET)
            return true; /* never resumed */
        return t->version == 13 && type == KEY_UPDATE && key_update(t, m, n);
    default:
        return false;
    }
}

/* Handles whole buffered messages until one needs work or output. */
static bool drain(tls_client_t *t)
{
    while (!t->job && !t->pending && t->out_at == t->out_end && t->phase != TLS_DONE &&
           t->total - t->at >= 4) {
        const uint8_t *m = t->wire + t->at;
        unsigned n = length(m + 1);
        if (n > t->total - t->at - 4) {
            if (n > TLS_WIRE - 4)
                return false;
            break;
        }
        t->at += 4 + n;
        if (!message(t, m, n))
            return false;
    }
    return true;
}

/* A whole record is at wire + total. */
static bool record(tls_client_t *t, tls_data_fn *data, void *context)
{
    unsigned type = t->header[0], size = t->have;
    uint8_t *body = t->wire + t->total;
    if (type == CCS) {
        if (size != 1 || body[0] != 1 || t->at != t->total)
            return false;
        if (t->version == 12) {
            if (t->state != S12_CCS)
                return false;
            t->reading = true;
            t->state = S12_FINISHED;
            return true;
        }
        /* TLS 1.3 middlebox compatibility, section 5: dropped before Finished. */
        return t->state < S_APP;
    }
    if (t->reading) {
        if (!unseal(t, &type, &size))
            return false;
    } else if (type != HANDSHAKE || size > 16384) {
        return false;
    }
    if (type == HANDSHAKE) {
        if (!size)
            return false;
        t->total += size;
        return drain(t);
    }
    if (t->at != t->total || t->state != S_APP)
        return false;
    if (type == ALERT) {
        if (size != 2 || body[1])
            return false;
        /* close_notify. Keep the write keys for tls_close. */
        vault_wipe(&t->read, sizeof t->read);
        t->phase = TLS_DONE;
        return true;
    }
    return type == APP && (!size || (data && data(context, body, size)));
}

static bool busy(const tls_client_t *t)
{
    return t->job || t->pending || t->out_at != t->out_end;
}

bool tls_busy(const tls_client_t *t)
{
    return t->phase < TLS_DONE && busy(t);
}

int tls_read(tls_client_t *t, const uint8_t *src, size_t n, tls_data_fn *data, void *context)
{
    if (t->phase >= TLS_DONE)
        return -1;
    if (busy(t))
        return 0;
    unsigned used = 0;
    while (used < n && t->headers < 5)
        t->header[t->headers++] = src[used++];
    if (t->headers != 5)
        return (int)used;
    unsigned size = word(t->header + 3);
    if (!t->have && t->at) {
        memmove(t->wire, t->wire + t->at, t->total - t->at);
        t->total -= t->at;
        t->at = 0;
    }
    if (word(t->header + 1) != 0x303 || !size || size > TLS_WIRE - t->total)
        return fail(t);
    unsigned count = size - t->have;
    if (count > n - used)
        count = (unsigned)(n - used);
    memcpy(t->wire + t->total + t->have, src + used, count);
    t->have += count;
    if (t->have == size) {
        t->headers = 0;
        if (!record(t, data, context))
            return fail(t);
        t->have = 0;
    }
    return (int)(used + count);
}

/* Steps of the current job. True once it is done and its result used. */
static bool work(tls_client_t *t, bool *ok)
{
    *ok = true;
    switch (t->job) {
    case J_HELLO: {
        if (!tls_x_step(&t->u.ladder, X_BUDGET))
            return false;
        *ok = tls_x_finish(&t->u.ladder, t->share);
        t->job = 0;
        if (*ok) {
            t->out_end = hello(t, t->wire, NULL, 0);
            t->state = S_HELLO;
        }
        return true;
    }
    case J_KEYGEN:
        if (!ec_step(&t->u.ec, TLS_BUDGET))
            return false;
        t->job = 0;
        if (!(*ok = ec_mul_result(&t->u.ec, t->share)))
            return true;
        if (t->version == 13) {
            *ok = stage_retry(t);
            return true;
        }
        *ok = start_share(t, t->wire + t->mark, share_size(t->group));
        return true;
    case J_SHARE: {
        uint8_t shared[97];
        unsigned size = 32;
        if (t->group == X25519) {
            if (!tls_x_step(&t->u.ladder, X_BUDGET))
                return false;
            *ok = tls_x_finish(&t->u.ladder, shared);
        } else {
            if (!ec_step(&t->u.ec, TLS_BUDGET))
                return false;
            size = (unsigned)ec_size(curve(t->group));
            *ok = ec_mul_result(&t->u.ec, shared);
            memmove(shared, shared + 1, size);
        }
        t->job = 0;
        t->shared = (uint8_t)size;
        if (*ok && t->version == 13)
            handshake_keys(t, shared, size);
        else if (*ok)
            memcpy(t->client, shared, size);
        vault_wipe(shared, sizeof shared);
        return true;
    }
    case J_CHAIN: {
        tls_public_t key;
        tls_chain_key(&t->chain, &t->peer, t->wire, &key);
        if (!tls_verify_step(&t->u.verify, &key, TLS_BUDGET))
            return false;
        int r = tls_chain_next(&t->chain, &t->peer, t->wire, &t->u.verify, tls_verify_result(&t->u.verify, &key));
        if (r == TLS_CHAIN_CHECK)
            return false;
        t->job = 0;
        *ok = r == TLS_CHAIN_DONE && chain_done(t);
        return true;
    }
    case J_VERIFY: {
        tls_public_t key;
        tls_key_view(&t->leaf, &key);
        if (!tls_verify_step(&t->u.verify, &key, TLS_BUDGET))
            return false;
        t->job = 0;
        *ok = tls_verify_result(&t->u.verify, &key);
        if (*ok && t->version == 12) {
            /* Our share for the key exchange the server just signed. */
            if (t->group == X25519)
                *ok = start_share(t, t->wire + t->mark, share_size(X25519));
            else
                *ok = start_keygen(t);
        }
        return true;
    }
    case J_SIGN:
    case J_CHECK: {
        tls_private_t key;
        tls_scheme_t s;
        uint8_t *io = t->wire + t->out_end + 8;
        if (tls_private_read(t->peer.key, t->peer.key_size, &key) || !tls_scheme(t->scheme, t->version == 13, &s)) {
            *ok = false;
            t->job = 0;
            return true;
        }
        if (key.type == TLS_KEY_P256) {
            uint8_t r[32], s_value[32];
            if (!ec_step(&t->u.ec, TLS_BUDGET))
                return false;
            t->job = 0;
            if (!(*ok = ec_sign_result(&t->u.ec, r, s_value)))
                return true;
            /* Ecdsa-Sig-Value, two positive INTEGERs. */
            unsigned n = 2;
            const uint8_t *parts[2] = {r, s_value};
            for (unsigned i = 0; i < 2; ++i) {
                const uint8_t *v = parts[i];
                unsigned skip = 0;
                while (skip < 31 && !v[skip])
                    ++skip;
                unsigned size = 32 - skip, pad = v[skip] >> 7;
                io[n] = 2;
                io[n + 1] = (uint8_t)(size + pad);
                io[n + 2] = 0;
                memcpy(io + n + 2 + pad, v + skip, size);
                n += 2 + pad + size;
            }
            io[0] = 0x30;
            io[1] = (uint8_t)(n - 2);
            vault_wipe(r, sizeof r);
            stage_verify(t, n);
        } else if (t->job == J_SIGN) {
            if (!tls_rsa_sign_step(&t->u.sign, &key.rsa, io, TLS_BUDGET))
                return false;
            /* Check the signature with the public key before it leaves, so
             * a fault in the private operation cannot reveal a prime. */
            *ok = tls_rsa_start(&t->u.check, key.rsa.n, key.rsa.n_size, key.rsa.e, io, key.rsa.n_size);
            t->job = J_CHECK;
            if (*ok)
                return false;
            t->job = 0;
            return true;
        } else {
            if (!tls_rsa_step(&t->u.check, key.rsa.n, key.rsa.n_size, TLS_BUDGET))
                return false;
            t->job = 0;
            *ok = tls_rsa_result(&t->u.check, key.rsa.n, key.rsa.n_size, s.kind == TLS_PSS ? s.salt : -1, s.hash,
                                 t->proof);
            if (!*ok)
                return true;
            stage_verify(t, key.rsa.n_size);
        }
        *ok = flight_done(t);
        return true;
    }
    default:
        *ok = false;
        return true;
    }
}

/* Sends staged handshake bytes, in the clear before keys and sealed after. */
static int emit(tls_client_t *t, uint8_t *out)
{
    unsigned n = t->out_end - t->out_at;
    int size;
    if (t->writing) {
        if (n > TLS_DATA)
            n = TLS_DATA;
        size = seal(t, HANDSHAKE, t->wire + t->out_at, n, out);
        if (size < 0)
            return size;
    } else {
        if (n > TLS_SEND - 5)
            n = TLS_SEND - 5;
        out[0] = HANDSHAKE;
        put(out + 1, t->version ? 0x303 : 0x301);
        put(out + 3, n);
        memcpy(out + 5, t->wire + t->out_at, n);
        size = (int)(5 + n);
    }
    t->out_at += n;
    if (t->out_at == t->out_end) {
        t->out_at = t->out_end = 0;
        if (t->version == 13 && t->state == S_APP) {
            memcpy(t->client, t->secret, sizeof t->client);
            vault_wipe(t->secret, sizeof t->secret);
            vault_wipe(t->seed, sizeof t->seed);
            keys13(t, &t->write, t->client);
            t->phase = TLS_ACTIVE;
        } else if (t->version == 12) {
            t->pending = P_FINISHED;
        }
    }
    return size;
}

/* ChangeCipherSpec and Finished of TLS 1.2, or a KeyUpdate reply. */
static int finish(tls_client_t *t, uint8_t *out)
{
    if (t->pending == P_UPDATE) {
        static const uint8_t update[5] = {KEY_UPDATE, 0, 0, 1, 0};
        t->pending = 0;
        int n = seal(t, HANDSHAKE, update, sizeof update, out);
        if (n > 0) {
            tls_expand_label(t->hash, t->client, "traffic upd", NULL, 0, t->client, t->hash);
            keys13(t, &t->write, t->client);
        }
        return n;
    }
    uint8_t message[16] = {FINISHED, 0, 0, 12};
    memcpy(out, "\x14\x03\x03\x00\x01\x01", 6);
    finished12(t, "client finished", message + 4);
    add(t, message, sizeof message);
    t->writing = true;
    t->pending = 0;
    t->state = S12_CCS;
    int n = seal(t, HANDSHAKE, message, sizeof message, out + 6);
    return n < 0 ? n : n + 6;
}

int tls_poll(tls_client_t *t, uint8_t out[TLS_SEND])
{
    if (t->phase == TLS_FAILED)
        return -1;
    if (t->phase >= TLS_DONE)
        return 0;
    if (t->job) {
        bool ok;
        if (!work(t, &ok))
            return 0;
        if (!ok)
            return fail(t);
    }
    for (;;) {
        if (t->job)
            return 0;
        if (t->out_at != t->out_end)
            return emit(t, out);
        if (t->pending)
            return finish(t, out);
        unsigned at = t->at;
        if (!drain(t))
            return fail(t);
        if (!busy(t) && (t->at == at || t->phase == TLS_DONE))
            return 0;
    }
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

bool tls_begin(tls_client_t *t, const tls_peer_t *peer, const uint8_t randomness[64])
{
    uint8_t ip[16], k[32];
    tls_private_t key;
    tls_clear(t);
    if (!peer || !peer->name || tls_host(peer->name, ip) < 0 || peer->now <= 0 ||
        (!peer->roots && !peer->ca && !peer->pin_count) || !peer->cert != !peer->key ||
        (peer->cert && (tls_private_read(peer->key, peer->key_size, &key) ||
                        !tls_private_matches(&key, peer->cert, peer->cert_size))) ||
        tls_equal(randomness, zeros, 32) || tls_equal(randomness + 32, zeros, 32))
        return false;
    t->peer = *peer;
    t->phase = TLS_HANDSHAKE;
    t->group = X25519;
    memcpy(t->random, randomness, 32);
    memcpy(t->seed, randomness + 32, 32);
    tls_digest_begin(&t->transcript[0], 32);
    tls_digest_begin(&t->transcript[1], 48);
    derive(t, "x25519", 32, k);
    tls_x_start(&t->u.ladder, k, (const uint8_t[32]){9});
    vault_wipe(k, sizeof k);
    t->job = J_HELLO;
    return true;
}
