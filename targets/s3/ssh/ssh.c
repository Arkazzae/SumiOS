/* The SSH client: version exchange, one strict key exchange, the host key
 * checks, a login with a key or a password and one exec channel. Every message is read
 * into rx whole and checked to its last byte; anything the client did not
 * ask for and does not know is refused. */
#include "ssh.h"
#include <string.h>
#include "../crypto/sha512.h"

enum {
    DISCONNECT = 1,
    IGNORE = 2,
    UNIMPLEMENTED = 3,
    DEBUG = 4,
    SERVICE_REQUEST = 5,
    SERVICE_ACCEPT = 6,
    EXT_INFO = 7,
    KEXINIT = 20,
    NEWKEYS = 21,
    KEX_INIT = 30,
    KEX_REPLY = 31,
    USERAUTH_REQUEST = 50,
    USERAUTH_FAILURE = 51,
    USERAUTH_SUCCESS = 52,
    USERAUTH_BANNER = 53,
    USERAUTH_PASSWD_CHANGEREQ = 60,
    GLOBAL_REQUEST = 80,
    REQUEST_FAILURE = 82,
    CHANNEL_OPEN = 90,
    CHANNEL_OPEN_CONFIRMATION = 91,
    CHANNEL_OPEN_FAILURE = 92,
    CHANNEL_WINDOW_ADJUST = 93,
    CHANNEL_DATA = 94,
    CHANNEL_EXTENDED_DATA = 95,
    CHANNEL_EOF = 96,
    CHANNEL_CLOSE = 97,
    CHANNEL_REQUEST = 98,
    CHANNEL_SUCCESS = 99,
    CHANNEL_FAILURE = 100,
};

/* Work between yields: X25519 and Ed25519 bits, P-256 and RSA
 * multiply-adds, each about the same time. */
enum { X_BUDGET = 12, ED_BUDGET = 10, BUDGET = 40000 };
/* Room in tx for the payload, after the header and before padding and tag. */
enum { ROOM = SSH_SEND_MAX - 5 - 19 - SSH_TAG };

#define VERSION "SSH-2.0-SumiOS"
static const char *const KEX[] = {"curve25519-sha256", "curve25519-sha256@libssh.org", "ecdh-sha2-nistp256"};
static const char *const HOST[] = {"ssh-ed25519", "ecdsa-sha2-nistp256", "rsa-sha2-512", "rsa-sha2-256"};
static const char *const CIPHER[] = {"chacha20-poly1305@openssh.com", "aes128-gcm@openssh.com",
                                     "aes256-gcm@openssh.com"};
enum { X25519, X25519_LIBSSH, P256 };
enum { ED25519, ECDSA, RSA512, RSA256 };

static bool fail(ssh_t *s, unsigned error)
{
    if (!s->job->error)
        s->job->error = (uint8_t)error;
    return false;
}

static void store32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* Reading a payload. Any overrun marks it bad and reads zeros. */
typedef struct {
    const uint8_t *p;
    size_t n;
    bool bad;
} reader_t;

static const uint8_t *take(reader_t *r, size_t n)
{
    static const uint8_t zeros[4];
    if (r->bad || r->n < n) {
        r->bad = true;
        return n <= sizeof zeros ? zeros : NULL;
    }
    const uint8_t *p = r->p;
    r->p += n;
    r->n -= n;
    return p;
}

static uint8_t get8(reader_t *r)
{
    return *take(r, 1);
}

static uint32_t get32(reader_t *r)
{
    const uint8_t *p = take(r, 4);
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static const uint8_t *get_string(reader_t *r, size_t *n)
{
    *n = get32(r);
    const uint8_t *p = take(r, *n);
    if (!p)
        *n = 0;
    return p;
}

static bool equals(const uint8_t *p, size_t n, const char *name)
{
    return p && n == strlen(name) && !memcmp(p, name, n);
}

static bool get_name(reader_t *r, const char *name)
{
    size_t n;
    const uint8_t *p = get_string(r, &n);
    return equals(p, n, name);
}

/* A positive mpint as size big-endian bytes, leading zeros dropped. */
static bool get_number(reader_t *r, const uint8_t **p, size_t *n)
{
    *p = get_string(r, n);
    if (r->bad || !*n || (**p & 0x80))
        return false;
    while (*n && !**p) {
        ++*p;
        --*n;
    }
    return *n > 0;
}

static bool fixed(reader_t *r, uint8_t out[32])
{
    const uint8_t *p;
    size_t n;
    if (!get_number(r, &p, &n) || n > 32)
        return false;
    memset(out, 0, 32);
    memcpy(out + 32 - n, p, n);
    return true;
}

static bool listed(const uint8_t *list, size_t n, const char *name)
{
    size_t size = strlen(name);
    for (size_t i = 0; list && i <= n;) {
        size_t j = i;
        while (j < n && list[j] != ',')
            ++j;
        if (j - i == size && !memcmp(list + i, name, size))
            return true;
        i = j + 1;
    }
    return false;
}

/* The first of ours, in our order, that the server also lists. */
static int pick(const uint8_t *list, size_t n, const char *const *names, unsigned count, unsigned offered)
{
    for (unsigned i = 0; i < count; ++i)
        if ((offered & (1u << i)) && listed(list, n, names[i]))
            return (int)i;
    return -1;
}

static int choose(reader_t *r, const char *const *names, unsigned count, unsigned offered)
{
    size_t n;
    const uint8_t *list = get_string(r, &n);
    return pick(list, n, names, count, offered);
}

/* Writing a payload into tx after the 5 header bytes. */
typedef struct {
    uint8_t *p;
    size_t n;
    bool bad;
} writer_t;

static writer_t begin(ssh_t *s, uint8_t type)
{
    writer_t w = {s->tx + 5, 1, false};
    w.p[0] = type;
    return w;
}

static void put(writer_t *w, const void *p, size_t n)
{
    if (w->bad || n > ROOM - w->n) {
        w->bad = true;
        return;
    }
    if (n)
        memcpy(w->p + w->n, p, n);
    w->n += n;
}

static void put8(writer_t *w, uint8_t v)
{
    put(w, &v, 1);
}

static void put32(writer_t *w, uint32_t v)
{
    uint8_t b[4];
    store32(b, v);
    put(w, b, 4);
}

static void put_string(writer_t *w, const void *p, size_t n)
{
    put32(w, (uint32_t)n);
    put(w, p, n);
}

static void put_text(writer_t *w, const char *text)
{
    put_string(w, text, strlen(text));
}

static void put_names(writer_t *w, const char *const *names, unsigned count, unsigned offered, const char *more)
{
    size_t at = w->n;
    put32(w, 0);
    for (unsigned i = 0; i < count; ++i)
        if (offered & (1u << i)) {
            if (w->n > at + 4)
                put8(w, ',');
            put(w, names[i], strlen(names[i]));
        }
    if (more) {
        put8(w, ',');
        put(w, more, strlen(more));
    }
    if (!w->bad)
        store32(w->p + at, (uint32_t)(w->n - at - 4));
}

static bool send(ssh_t *s, writer_t *w)
{
    uint8_t pad[32];
    if (w->bad)
        return fail(s, SSH_E_TOO_LONG);
    s->io->random(pad, sizeof pad);
    size_t n = ssh_packet_seal(&s->out, s->tx, w->n, sizeof s->tx, pad);
    if (!n)
        return fail(s, SSH_E_TOO_LONG);
    bool ok = s->io->write(s->io->context, s->tx, n);
    vault_wipe(s->tx, n);
    return ok || fail(s, SSH_E_IO);
}

static bool fill(ssh_t *s, uint8_t *p, size_t n)
{
    while (n) {
        int got = s->io->read(s->io->context, p, n);
        if (got <= 0 || (size_t)got > n)
            return fail(s, SSH_E_IO);
        p += got;
        n -= (size_t)got;
    }
    return true;
}

static bool spin(ssh_t *s)
{
    return s->io->yield(s->io->context) || fail(s, SSH_E_STOPPED);
}

static bool refuse_request(ssh_t *s, uint8_t type, uint32_t channel, bool want)
{
    if (!want)
        return true;
    writer_t w = begin(s, type);
    if (type == CHANNEL_FAILURE)
        put32(&w, channel);
    return send(s, &w);
}

/* The next message, its type returned and its body in r. While the first
 * key exchange runs, strict kex allows only its own messages. After it,
 * IGNORE and DEBUG are skipped and a global request is refused. */
static int next(ssh_t *s, reader_t *r)
{
    for (;;) {
        if (!fill(s, s->rx, 4))
            return -1;
        size_t rest = ssh_packet_rest(&s->in, s->rx, sizeof s->rx);
        if (!rest)
            return fail(s, SSH_E_PACKET), -1;
        if (!fill(s, s->rx + 4, rest))
            return -1;
        size_t size;
        if (!ssh_packet_open(&s->in, s->rx, rest, &size))
            return fail(s, s->in.cipher ? SSH_E_MAC : SSH_E_PACKET), -1;
        int type = s->rx[5];
        *r = (reader_t){s->rx + 6, size - 1, false};
        if (!s->encrypted) {
            if (type != KEXINIT && type != KEX_REPLY && type != NEWKEYS)
                return fail(s, type == DISCONNECT ? SSH_E_PROTOCOL : SSH_E_STRICT), -1;
            return type;
        }
        if (type == IGNORE || type == DEBUG)
            continue;
        if (type == GLOBAL_REQUEST) {
            size_t n;
            get_string(r, &n);
            bool want = get8(r);
            if (r->bad || !refuse_request(s, REQUEST_FAILURE, 0, want))
                return fail(s, SSH_E_PROTOCOL), -1;
            continue;
        }
        if (type == DISCONNECT || type == UNIMPLEMENTED || type == KEXINIT)
            return fail(s, SSH_E_PROTOCOL), -1;
        return type;
    }
}

static int expect(ssh_t *s, reader_t *r, int type)
{
    int got = next(s, r);
    if (got >= 0 && got != type)
        return fail(s, s->encrypted ? SSH_E_PROTOCOL : SSH_E_STRICT), -1;
    return got;
}

static bool done(ssh_t *s, reader_t *r)
{
    return (!r->bad && !r->n) || fail(s, SSH_E_PROTOCOL);
}

static void hash_string(ssh_t *s, const void *p, size_t n)
{
    uint8_t b[4];
    store32(b, (uint32_t)n);
    s3_sha256_add(&s->exchange, b, 4);
    s3_sha256_add(&s->exchange, p, n);
}

/* RFC 4253 section 4.2: lines before the version are skipped. */
static bool version(ssh_t *s)
{
    if (!s->io->write(s->io->context, VERSION "\r\n", sizeof VERSION + 1))
        return fail(s, SSH_E_IO);
    for (unsigned lines = 0;; ++lines) {
        size_t n = 0;
        for (;;) {
            uint8_t c;
            if (!fill(s, &c, 1))
                return false;
            if (c == '\n')
                break;
            if (n == SSH_LINE_MAX || !c)
                return fail(s, SSH_E_VERSION);
            s->rx[n++] = c;
        }
        if (n && s->rx[n - 1] == '\r')
            --n;
        if (n >= 4 && !memcmp(s->rx, "SSH-", 4)) {
            if ((n < 8 || memcmp(s->rx, "SSH-2.0-", 8)) && (n < 9 || memcmp(s->rx, "SSH-1.99-", 9)))
                return fail(s, SSH_E_VERSION);
            s3_sha256_begin(&s->exchange);
            hash_string(s, VERSION, sizeof VERSION - 1);
            hash_string(s, s->rx, n);
            return true;
        }
        if (lines == 32)
            return fail(s, SSH_E_VERSION);
    }
}

static unsigned offered(unsigned mask)
{
    return mask ? mask : 0xff;
}

static bool kexinit(ssh_t *s)
{
    ssh_job_t *j = s->job;
    uint8_t cookie[16];
    writer_t w = begin(s, KEXINIT);
    s->io->random(cookie, sizeof cookie);
    put(&w, cookie, sizeof cookie);
    put_names(&w, KEX, 3, offered(j->kex), "ext-info-c,kex-strict-c-v00@openssh.com");
    put_names(&w, HOST, 4, offered(j->host), NULL);
    for (unsigned i = 0; i < 2; ++i)
        put_names(&w, CIPHER, 3, offered(j->cipher), NULL);
    /* Never used: the AEAD ciphers carry their own tags. Listed for
     * servers that still match MAC lists. */
    for (unsigned i = 0; i < 2; ++i)
        put_text(&w, "hmac-sha2-256-etm@openssh.com,hmac-sha2-256");
    for (unsigned i = 0; i < 2; ++i)
        put_text(&w, "none");
    for (unsigned i = 0; i < 2; ++i)
        put_text(&w, "");
    put8(&w, 0);
    put32(&w, 0);
    if (w.bad)
        return fail(s, SSH_E_TOO_LONG);
    hash_string(s, w.p, w.n);
    if (!send(s, &w))
        return false;

    reader_t r;
    if (expect(s, &r, KEXINIT) < 0)
        return false;
    hash_string(s, s->rx + 5, r.n + 1);
    take(&r, 16);
    size_t n;
    const uint8_t *list = get_string(&r, &n);
    bool strict = listed(list, n, "kex-strict-s-v00@openssh.com");
    int kex = pick(list, n, KEX, 3, offered(j->kex));
    int host = choose(&r, HOST, 4, offered(j->host));
    int out = choose(&r, CIPHER, 3, offered(j->cipher));
    int in = choose(&r, CIPHER, 3, offered(j->cipher));
    get_string(&r, &n);
    get_string(&r, &n);
    bool none = listed(get_string(&r, &n), n, "none");
    none = listed(get_string(&r, &n), n, "none") && none;
    get_string(&r, &n);
    get_string(&r, &n);
    bool guess = get8(&r);
    get32(&r);
    if (!done(s, &r))
        return false;
    if (!strict)
        return fail(s, SSH_E_STRICT);
    if (kex < 0 || host < 0 || out < 0 || in < 0 || !none || guess)
        return fail(s, SSH_E_ALGORITHM);
    s->kex = (uint8_t)kex;
    s->host = (uint8_t)host;
    s->cipher_out = (uint8_t)(out + 1);
    s->cipher_in = (uint8_t)(in + 1);
    j->chosen_kex = (uint8_t)(1u << kex);
    j->chosen_host = (uint8_t)(1u << host);
    j->chosen_cipher = (uint8_t)(1u << in);
    return true;
}

/* This side's ephemeral key: X25519 of the base point, or a P-256 point. */
static bool ephemeral(ssh_t *s)
{
    if (s->kex != P256) {
        s->io->random(s->scalar, 32);
        tls_x_start(&s->work.x, s->scalar, (const uint8_t[32]){9});
        while (!tls_x_step(&s->work.x, X_BUDGET))
            if (!spin(s))
                return false;
        s->share_size = 32;
        return tls_x_finish(&s->work.x, s->share) || fail(s, SSH_E_KEX);
    }
    do
        s->io->random(s->scalar, 32);
    while (!ec_scalar_ok(&ec_p256, s->scalar));
    ec_mul_start(&s->work.ec, &ec_p256, s->scalar, NULL);
    while (!ec_step(&s->work.ec, BUDGET))
        if (!spin(s))
            return false;
    s->share_size = 65;
    return ec_mul_result(&s->work.ec, s->share) || fail(s, SSH_E_KEX);
}

/* K as an mpint, from big-endian bytes. */
static void secret(ssh_t *s, const uint8_t *k, size_t n)
{
    while (n && !*k) {
        ++k;
        --n;
    }
    size_t lead = n && (*k & 0x80);
    store32(s->secret, (uint32_t)(n + lead));
    s->secret[4] = 0;
    memcpy(s->secret + 4 + lead, k, n);
    s->secret_size = (uint8_t)(4 + lead + n);
}

static bool shared(ssh_t *s, const uint8_t *q, size_t n)
{
    uint8_t k[65];
    bool ok;
    if (s->kex != P256) {
        if (n != 32)
            return fail(s, SSH_E_KEX);
        tls_x_start(&s->work.x, s->scalar, q);
        while (!tls_x_step(&s->work.x, X_BUDGET))
            if (!spin(s))
                return false;
        /* RFC 8731: the 32 bytes as they are, read as a big-endian number. */
        ok = tls_x_finish(&s->work.x, k);
        n = 32;
    } else {
        ec_point_t point;
        if (n != 65 || !ec_point_read(&ec_p256, &point, q, n))
            return fail(s, SSH_E_KEX);
        ec_mul_start(&s->work.ec, &ec_p256, s->scalar, &point);
        while (!ec_step(&s->work.ec, BUDGET))
            if (!spin(s))
                return false;
        ok = ec_mul_result(&s->work.ec, k);
        memmove(k, k + 1, 32);
        n = 32;
    }
    if (ok)
        secret(s, k, n);
    vault_wipe(k, sizeof k);
    vault_wipe(s->scalar, sizeof s->scalar);
    return ok || fail(s, SSH_E_KEX);
}

static void sha256(const uint8_t *p, size_t n, uint8_t out[32])
{
    s3_sha256_t h;
    s3_sha256_begin(&h);
    s3_sha256_add(&h, p, n);
    s3_sha256_end(&h, out);
}

/* The server's signature on H with the host key K_S, RFC 8709, RFC 5656
 * section 3.1.2 and RFC 8332. The algorithm in the signature must be the
 * one agreed, so a plain ssh-rsa signature never passes for rsa-sha2. */
static bool signed_by(ssh_t *s, const uint8_t *blob, size_t blob_size, const uint8_t *sig, size_t sig_size)
{
    reader_t k = {blob, blob_size, false}, g = {sig, sig_size, false};
    const uint8_t *p, *q;
    size_t n, m;
    if (s->host == ED25519) {
        if (!get_name(&k, "ssh-ed25519") || !(p = get_string(&k, &n)) || n != 32 || k.bad || k.n)
            return fail(s, SSH_E_HOST_KEY);
        if (!get_name(&g, HOST[ED25519]) || !(q = get_string(&g, &m)) || m != 64 || g.bad || g.n ||
            !ed_verify_start(&s->work.ed, p, q, s->hash, 32))
            return fail(s, SSH_E_SIGNATURE);
        while (!ed_verify_step(&s->work.ed, ED_BUDGET))
            if (!spin(s))
                return false;
        return ed_verify_result(&s->work.ed) || fail(s, SSH_E_SIGNATURE);
    }
    if (s->host == ECDSA) {
        ec_point_t point;
        uint8_t r[32], v[32], digest[32];
        if (!get_name(&k, "ecdsa-sha2-nistp256") || !get_name(&k, "nistp256") || !(p = get_string(&k, &n)) ||
            k.bad || k.n || n != 65 || !ec_point_read(&ec_p256, &point, p, n))
            return fail(s, SSH_E_HOST_KEY);
        if (!get_name(&g, HOST[ECDSA]) || !(q = get_string(&g, &m)) || g.bad || g.n)
            return fail(s, SSH_E_SIGNATURE);
        reader_t pair = {q, m, false};
        sha256(s->hash, 32, digest);
        if (!fixed(&pair, r) || !fixed(&pair, v) || pair.bad || pair.n ||
            !ec_verify_start(&s->work.ec, &ec_p256, &point, digest, 32, r, v))
            return fail(s, SSH_E_SIGNATURE);
        while (!ec_step(&s->work.ec, BUDGET))
            if (!spin(s))
                return false;
        return ec_verify_result(&s->work.ec) || fail(s, SSH_E_SIGNATURE);
    }
    const uint8_t *e, *modulus;
    size_t e_size, size;
    if (!get_name(&k, "ssh-rsa") || !get_number(&k, &e, &e_size) || !get_number(&k, &modulus, &size) || k.bad ||
        k.n || e_size > 4)
        return fail(s, SSH_E_HOST_KEY);
    uint32_t exponent = 0;
    for (size_t i = 0; i < e_size; ++i)
        exponent = exponent << 8 | e[i];
    /* 2048 bits at least, as the TLS client asks. */
    if (size < TLS_RSA_MIN || size > TLS_RSA_BYTES)
        return fail(s, SSH_E_HOST_KEY);
    if (!get_name(&g, HOST[s->host]) || !(q = get_string(&g, &m)) || g.bad || g.n || m > size)
        return fail(s, SSH_E_SIGNATURE);
    /* A signature may come without its leading zeros. tx is free now. */
    memset(s->tx, 0, size - m);
    memcpy(s->tx + size - m, q, m);
    unsigned hash = s->host == RSA512 ? 64 : 32;
    uint8_t digest[64];
    if (hash == 64) {
        s3_sha512_t h;
        s3_sha512_begin(&h, false);
        s3_sha512_add(&h, s->hash, 32);
        s3_sha512_end(&h, digest, 64);
    } else {
        sha256(s->hash, 32, digest);
    }
    if (!tls_rsa_start(&s->work.rsa, modulus, size, exponent, s->tx, size))
        return fail(s, SSH_E_SIGNATURE);
    while (!tls_rsa_step(&s->work.rsa, modulus, size, BUDGET))
        if (!spin(s))
            return false;
    return tls_rsa_result(&s->work.rsa, modulus, size, -1, hash, digest) || fail(s, SSH_E_SIGNATURE);
}

void ssh_fingerprint(const uint8_t *blob, size_t size, char out[SSH_FINGERPRINT + 1])
{
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint8_t d[33] = {0};
    sha256(blob, size, d);
    memcpy(out, "SHA256:", 7);
    char *o = out + 7;
    for (unsigned i = 0; i < 33; i += 3) {
        uint32_t v = (uint32_t)d[i] << 16 | (uint32_t)d[i + 1] << 8 | d[i + 2];
        for (unsigned k = 0; k < 4 && o < out + SSH_FINGERPRINT; ++k)
            *o++ = digits[(v >> (18 - 6 * k)) & 63];
    }
    *o = 0;
}

/* RFC 4253 section 7.2: HASH(K || H || letter || session_id), extended. */
static void derive(ssh_t *s, char letter, uint8_t *out, size_t size)
{
    uint8_t k[64];
    s3_sha256_t h;
    s3_sha256_begin(&h);
    s3_sha256_add(&h, s->secret, s->secret_size);
    s3_sha256_add(&h, s->hash, 32);
    s3_sha256_add(&h, &letter, 1);
    s3_sha256_add(&h, s->session, 32);
    s3_sha256_end(&h, k);
    if (size > 32) {
        s3_sha256_begin(&h);
        s3_sha256_add(&h, s->secret, s->secret_size);
        s3_sha256_add(&h, s->hash, 32);
        s3_sha256_add(&h, k, 32);
        s3_sha256_end(&h, k + 32);
    }
    memcpy(out, k, size);
    vault_wipe(k, sizeof k);
    vault_wipe(&h, sizeof h);
}

static void keys(ssh_t *s, ssh_keys_t *k, unsigned cipher, char iv, char key)
{
    memset(k, 0, sizeof *k);
    k->cipher = (uint8_t)cipher;
    derive(s, key, k->key, cipher == SSH_CHACHA ? 64 : cipher == SSH_AES128 ? 16 : 32);
    if (cipher != SSH_CHACHA)
        derive(s, iv, k->iv, 12);
}

static bool exchange(ssh_t *s)
{
    if (!ephemeral(s))
        return false;
    writer_t w = begin(s, KEX_INIT);
    put_string(&w, s->share, s->share_size);
    if (!send(s, &w))
        return false;
    reader_t r;
    if (expect(s, &r, KEX_REPLY) < 0)
        return false;
    size_t blob_size, q_size, sig_size;
    const uint8_t *blob = get_string(&r, &blob_size);
    const uint8_t *q = get_string(&r, &q_size);
    const uint8_t *sig = get_string(&r, &sig_size);
    if (!done(s, &r))
        return false;
    hash_string(s, blob, blob_size);
    hash_string(s, s->share, s->share_size);
    hash_string(s, q, q_size);
    if (!shared(s, q, q_size))
        return false;
    s3_sha256_add(&s->exchange, s->secret, s->secret_size);
    s3_sha256_end(&s->exchange, s->hash);
    memcpy(s->session, s->hash, 32);
    /* As libssh does in connect: the signature first, then the pin. */
    if (!signed_by(s, blob, blob_size, sig, sig_size))
        return false;
    ssh_fingerprint(blob, blob_size, s->job->fingerprint);
    if (!s->job->pin || strcmp(s->job->fingerprint, s->job->pin))
        return fail(s, SSH_E_PIN);
    keys(s, &s->next_out, s->cipher_out, 'A', 'C');
    keys(s, &s->next_in, s->cipher_in, 'B', 'D');
    vault_wipe(s->secret, sizeof s->secret);
    w = begin(s, NEWKEYS);
    if (!send(s, &w))
        return false;
    /* Strict kex: both sequence numbers start again at zero. */
    s->out = s->next_out;
    if (expect(s, &r, NEWKEYS) < 0 || !done(s, &r))
        return false;
    s->in = s->next_in;
    vault_wipe(&s->next_in, sizeof s->next_in);
    vault_wipe(&s->next_out, sizeof s->next_out);
    s->encrypted = true;
    return true;
}

/* A publickey login, RFC 4252 section 7, with ssh-ed25519. The first
 * request has the signature, as there is one key and nothing to ask. */
static bool put_key(ssh_t *s, writer_t *w)
{
    static const uint8_t type[] = {0, 0, 0, 11, 's', 's', 'h', '-', 'e', 'd', '2', '5', '5', '1', '9', 0, 0, 0, 32};
    uint8_t blob[sizeof type + 32], key[32], signature[64];
    memcpy(blob, type, sizeof type);
    memcpy(blob + sizeof type, s->job->key + 32, 32);
    put_text(w, "publickey");
    put8(w, 1);
    put_text(w, "ssh-ed25519");
    put_string(w, blob, sizeof blob);
    if (w->bad)
        return fail(s, SSH_E_TOO_LONG);
    /* Signed: the session identifier as a string, then the request. */
    _Static_assert(4 + 32 + ROOM <= SSH_PACKET_MAX, "what is signed fits");
    size_t size = 36 + w->n;
    store32(s->rx, 32);
    memcpy(s->rx + 4, s->session, 32);
    memcpy(s->rx + 36, w->p, w->n);
    ed_sign_start(&s->work.sign, s->job->key);
    while (!ed_sign_step(&s->work.sign, s->rx, size, ED_BUDGET))
        if (!spin(s))
            return false;
    if (!ed_sign_result(&s->work.sign, s->rx, size, key, signature) || memcmp(key, s->job->key + 32, 32))
        return fail(s, SSH_E_KEY); /* The halves are of two keys. */
    put32(w, 4 + 11 + 4 + 64);
    put_text(w, "ssh-ed25519");
    put_string(w, signature, sizeof signature);
    return true;
}

static bool login(ssh_t *s)
{
    ssh_job_t *j = s->job;
    reader_t r;
    writer_t w = begin(s, SERVICE_REQUEST);
    put_text(&w, "ssh-userauth");
    if (!send(s, &w))
        return false;
    int type;
    while ((type = next(s, &r)) == EXT_INFO)
        ;
    if (type < 0)
        return false;
    if (type != SERVICE_ACCEPT || !get_name(&r, "ssh-userauth") || !done(s, &r))
        return fail(s, SSH_E_PROTOCOL);
    w = begin(s, USERAUTH_REQUEST);
    put_text(&w, j->user);
    put_text(&w, "ssh-connection");
    if (j->key) {
        if (!put_key(s, &w))
            return false;
    } else {
        put_text(&w, "password");
        put8(&w, 0);
        put_text(&w, j->password);
    }
    bool sent = send(s, &w);
    vault_wipe(s->tx, sizeof s->tx);
    if (!sent)
        return false;
    for (;;) {
        type = next(s, &r);
        if (type == USERAUTH_BANNER || type == EXT_INFO)
            continue;
        if (type == USERAUTH_SUCCESS)
            return done(s, &r);
        if (type == USERAUTH_FAILURE || type == USERAUTH_PASSWD_CHANGEREQ)
            return fail(s, SSH_E_AUTH);
        return type < 0 ? false : fail(s, SSH_E_PROTOCOL);
    }
}

/* Data for channel 0. The window is the room left in the answer, so the
 * server cannot send more than fits. */
static bool data(ssh_t *s, reader_t *r, bool extended)
{
    ssh_job_t *j = s->job;
    size_t n;
    if (get32(r) != 0)
        return fail(s, SSH_E_PROTOCOL);
    if (extended)
        get32(r);
    const uint8_t *p = get_string(r, &n);
    if (!done(s, r) || n > j->limit - j->used)
        return fail(s, SSH_E_PROTOCOL);
    memcpy(j->out + j->used, p, n);
    j->used += n;
    return true;
}

static bool channel(ssh_t *s)
{
    ssh_job_t *j = s->job;
    reader_t r;
    writer_t w = begin(s, CHANNEL_OPEN);
    size_t window = j->limit - j->used;
    put_text(&w, "session");
    put32(&w, 0);
    put32(&w, window > UINT32_MAX ? UINT32_MAX : (uint32_t)window);
    put32(&w, SSH_DATA_MAX);
    if (!send(s, &w))
        return false;
    int type = next(s, &r);
    if (type == CHANNEL_OPEN_FAILURE)
        return fail(s, SSH_E_CHANNEL);
    if (type != CHANNEL_OPEN_CONFIRMATION)
        return type < 0 ? false : fail(s, SSH_E_PROTOCOL);
    bool ours = get32(&r) == 0;
    s->peer = get32(&r);
    get32(&r);
    get32(&r);
    if (!done(s, &r) || !ours)
        return fail(s, SSH_E_PROTOCOL);
    s->open = true;
    w = begin(s, CHANNEL_REQUEST);
    put32(&w, s->peer);
    put_text(&w, "exec");
    put8(&w, 1);
    put_text(&w, j->command);
    if (!send(s, &w))
        return false;
    /* The answer to exec, then the output until EOF or close. Requests
     * such as exit-status and exit-signal need no reply; one that asks is
     * refused. Window adjustments are not needed: nothing is sent. */
    for (;;) {
        if (j->used == j->limit && j->running)
            return true;
        type = next(s, &r);
        switch (type) {
        case CHANNEL_SUCCESS:
        case CHANNEL_FAILURE:
            if (get32(&r) != 0 || !done(s, &r) || j->running)
                return fail(s, SSH_E_PROTOCOL);
            if (type == CHANNEL_FAILURE)
                return fail(s, SSH_E_CHANNEL);
            j->running = true;
            w = begin(s, CHANNEL_EOF);
            put32(&w, s->peer);
            if (!send(s, &w))
                return false;
            break;
        case CHANNEL_DATA:
        case CHANNEL_EXTENDED_DATA:
            if (!data(s, &r, type == CHANNEL_EXTENDED_DATA))
                return false;
            break;
        case CHANNEL_WINDOW_ADJUST:
            get32(&r);
            if (get32(&r), !done(s, &r))
                return false;
            break;
        case CHANNEL_REQUEST: {
            size_t n;
            bool ok = get32(&r) == 0;
            get_string(&r, &n);
            bool want = get8(&r);
            if (r.bad || !ok)
                return fail(s, SSH_E_PROTOCOL);
            if (!refuse_request(s, CHANNEL_FAILURE, s->peer, want))
                return false;
            break;
        }
        case CHANNEL_EOF:
        case CHANNEL_CLOSE:
            if (get32(&r) != 0 || !done(s, &r))
                return fail(s, SSH_E_PROTOCOL);
            if (type == CHANNEL_CLOSE)
                s->open = false;
            return j->running || fail(s, SSH_E_CHANNEL);
        default:
            return type < 0 ? false : fail(s, SSH_E_PROTOCOL);
        }
    }
}

/* What libssh sends when it closes: the channel, then the session. */
static void bye(ssh_t *s)
{
    uint8_t error = s->job->error;
    writer_t w;
    if (s->open) {
        w = begin(s, CHANNEL_CLOSE);
        put32(&w, s->peer);
        send(s, &w);
    }
    w = begin(s, DISCONNECT);
    put32(&w, 11);
    put_text(&w, "");
    put_text(&w, "");
    send(s, &w);
    s->job->error = error;
}

int ssh_run(ssh_t *s, const ssh_io_t *io, ssh_job_t *job)
{
    memset(s, 0, sizeof *s);
    s->io = io;
    s->job = job;
    job->error = SSH_E_NONE;
    job->running = false;
    job->fingerprint[0] = 0;
    int result = SSH_FAILED;
    if (version(s) && kexinit(s) && exchange(s)) {
        /* As the release: whatever stops the login denies. */
        if (!login(s))
            result = SSH_DENIED;
        else if (channel(s))
            result = SSH_OK;
    } else if (job->error == SSH_E_PIN) {
        result = SSH_DENIED;
    }
    if (s->encrypted && job->error != SSH_E_IO && job->error != SSH_E_MAC && job->error != SSH_E_STOPPED)
        bye(s);
    vault_wipe(s, sizeof *s);
    return result;
}
