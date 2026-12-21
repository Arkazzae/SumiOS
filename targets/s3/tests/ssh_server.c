/* The scripted SSH server. Its kex, signatures, hashes and key schedule
 * are OpenSSL's, written here from the RFCs, so they check the client's
 * own. Only the packet layer is shared. */
#include "ssh_server.h"
#include "../ssh/packet.h"
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <openssl/rand.h>
#include <pthread.h>
#include <sys/socket.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define REQUIRE(cond)                                                     \
    do {                                                                  \
        if (!(cond)) {                                                    \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #cond);             \
            exit(EXIT_FAILURE);                                           \
        }                                                                 \
    } while (0)

static EVP_PKEY *keys[4];

void server_keys(void)
{
    keys[SERVER_ED25519] = EVP_PKEY_Q_keygen(NULL, NULL, "ED25519");
    keys[SERVER_ECDSA] = EVP_PKEY_Q_keygen(NULL, NULL, "EC", "P-256");
    keys[SERVER_RSA] = EVP_PKEY_Q_keygen(NULL, NULL, "RSA", (size_t)2048);
    keys[SERVER_RSA1024] = EVP_PKEY_Q_keygen(NULL, NULL, "RSA", (size_t)1024);
    for (int i = 0; i < 4; ++i)
        REQUIRE(keys[i]);
}

typedef struct {
    uint8_t b[40000];
    size_t n;
} buf_t;

static void put(buf_t *b, const void *p, size_t n)
{
    REQUIRE(b->n + n <= sizeof b->b);
    memcpy(b->b + b->n, p, n);
    b->n += n;
}

static void put8(buf_t *b, uint8_t v)
{
    put(b, &v, 1);
}

static void put32(buf_t *b, uint32_t v)
{
    uint8_t x[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
    put(b, x, 4);
}

static void put_string(buf_t *b, const void *p, size_t n)
{
    put32(b, (uint32_t)n);
    put(b, p, n);
}

static void put_text(buf_t *b, const char *t)
{
    put_string(b, t, strlen(t));
}

static void put_mpint(buf_t *b, const uint8_t *p, size_t n)
{
    while (n && !*p) {
        ++p;
        --n;
    }
    bool lead = n && (*p & 0x80);
    put32(b, (uint32_t)(n + lead));
    if (lead)
        put8(b, 0);
    put(b, p, n);
}

static void put_bn(buf_t *b, const BIGNUM *x)
{
    uint8_t v[600];
    int n = BN_bn2bin(x, v);
    REQUIRE(n > 0);
    put_mpint(b, v, (size_t)n);
}

typedef struct {
    const uint8_t *p;
    size_t n;
} reader_t;

static uint32_t get32(reader_t *r)
{
    REQUIRE(r->n >= 4);
    uint32_t v = (uint32_t)r->p[0] << 24 | (uint32_t)r->p[1] << 16 | (uint32_t)r->p[2] << 8 | r->p[3];
    r->p += 4;
    r->n -= 4;
    return v;
}

static uint8_t get8(reader_t *r)
{
    REQUIRE(r->n >= 1);
    r->n--;
    return *r->p++;
}

static const uint8_t *get_string(reader_t *r, size_t *n)
{
    *n = get32(r);
    REQUIRE(r->n >= *n);
    const uint8_t *p = r->p;
    r->p += *n;
    r->n -= *n;
    return p;
}

static bool get_is(reader_t *r, const char *t)
{
    size_t n;
    const uint8_t *p = get_string(r, &n);
    return n == strlen(t) && !memcmp(p, t, n);
}

static void blob(int host, buf_t *b)
{
    EVP_PKEY *k = keys[host];
    b->n = 0;
    if (host == SERVER_ED25519) {
        uint8_t pub[32];
        size_t n = 32;
        REQUIRE(EVP_PKEY_get_raw_public_key(k, pub, &n) == 1);
        put_text(b, "ssh-ed25519");
        put_string(b, pub, 32);
    } else if (host == SERVER_ECDSA) {
        uint8_t q[65];
        size_t n;
        REQUIRE(EVP_PKEY_get_octet_string_param(k, OSSL_PKEY_PARAM_ENCODED_PUBLIC_KEY, q, sizeof q, &n) == 1 &&
                n == 65);
        put_text(b, "ecdsa-sha2-nistp256");
        put_text(b, "nistp256");
        put_string(b, q, 65);
    } else {
        BIGNUM *e = NULL, *n = NULL;
        REQUIRE(EVP_PKEY_get_bn_param(k, OSSL_PKEY_PARAM_RSA_E, &e) == 1);
        REQUIRE(EVP_PKEY_get_bn_param(k, OSSL_PKEY_PARAM_RSA_N, &n) == 1);
        put_text(b, "ssh-rsa");
        put_bn(b, e);
        put_bn(b, n);
        BN_free(e);
        BN_free(n);
    }
}

static void digest(const EVP_MD *md, const void *p, size_t n, uint8_t *out)
{
    unsigned size;
    REQUIRE(EVP_Digest(p, n, out, &size, md, NULL) == 1);
}

void server_fingerprint(int host, char *out)
{
    static buf_t b;
    uint8_t d[32];
    char text[64];
    blob(host, &b);
    digest(EVP_sha256(), b.b, b.n, d);
    int n = EVP_EncodeBlock((unsigned char *)text, d, 32);
    while (n && text[n - 1] == '=')
        --n;
    text[n] = 0;
    int written = snprintf(out, 64, "SHA256:%s", text);
    REQUIRE(written > 0 && written < 64);
}

typedef struct {
    server_t *s;
    int fd;
    ssh_keys_t in, out;
    bool sent_encrypted;
    uint8_t packet[40000];
    buf_t payload;
} conn_t;

static bool write_all(int fd, const void *p, size_t n)
{
    const uint8_t *b = p;
    while (n) {
        ssize_t w = write(fd, b, n);
        if (w <= 0)
            return false;
        b += w;
        n -= (size_t)w;
    }
    return true;
}

static bool read_all(int fd, void *p, size_t n)
{
    uint8_t *b = p;
    while (n) {
        ssize_t r = read(fd, b, n);
        if (r <= 0)
            return false;
        b += r;
        n -= (size_t)r;
    }
    return true;
}

static void send_packet(conn_t *c, const buf_t *b)
{
    uint8_t pad[32];
    REQUIRE(RAND_bytes(pad, sizeof pad) == 1);
    memcpy(c->packet + 5, b->b, b->n);
    size_t n = ssh_packet_seal(&c->out, c->packet, b->n, sizeof c->packet, pad);
    REQUIRE(n);
    if (c->out.cipher && !c->sent_encrypted && c->s->flip_packet)
        c->packet[n / 2] ^= 4;
    c->sent_encrypted |= c->out.cipher != SSH_PLAIN;
    write_all(c->fd, c->packet, n);
}

static int receive(conn_t *c)
{
    if (!read_all(c->fd, c->packet, 4))
        return -1;
    size_t rest = ssh_packet_rest(&c->in, c->packet, sizeof c->packet), size;
    /* A client that keeps to the rules never gets here: see the tests. */
    if (!rest || !read_all(c->fd, c->packet + 4, rest) || !ssh_packet_open(&c->in, c->packet, rest, &size))
        return -1;
    c->payload.n = 0;
    put(&c->payload, c->packet + 5, size);
    return c->packet[5];
}

static bool listed(const uint8_t *list, size_t n, const char *name)
{
    size_t size = strlen(name);
    for (size_t i = 0; i <= n;) {
        size_t j = i;
        while (j < n && list[j] != ',')
            ++j;
        if (j - i == size && !memcmp(list + i, name, size))
            return true;
        i = j + 1;
    }
    return false;
}

/* The client's first that the server lists. */
static bool agree(const uint8_t *client, size_t cn, const char *server, char *out)
{
    for (size_t i = 0; i <= cn;) {
        size_t j = i;
        while (j < cn && client[j] != ',')
            ++j;
        char name[80];
        REQUIRE(j - i < sizeof name);
        memcpy(name, client + i, j - i);
        name[j - i] = 0;
        if (listed((const uint8_t *)server, strlen(server), name)) {
            strcpy(out, name);
            return true;
        }
        i = j + 1;
    }
    return false;
}

static void derive(const buf_t *k, const uint8_t h[32], const uint8_t session[32], char letter, uint8_t *out,
                   size_t size)
{
    static buf_t b;
    uint8_t d[64];
    b.n = 0;
    put(&b, k->b, k->n);
    put(&b, h, 32);
    put8(&b, (uint8_t)letter);
    put(&b, session, 32);
    digest(EVP_sha256(), b.b, b.n, d);
    b.n = 0;
    put(&b, k->b, k->n);
    put(&b, h, 32);
    put(&b, d, 32);
    digest(EVP_sha256(), b.b, b.n, d + 32);
    memcpy(out, d, size);
}

static void set_keys(ssh_keys_t *k, const char *cipher, const buf_t *secret, const uint8_t h[32], char iv, char key)
{
    memset(k, 0, sizeof *k);
    k->cipher = !strcmp(cipher, "chacha20-poly1305@openssh.com") ? SSH_CHACHA
                : !strcmp(cipher, "aes128-gcm@openssh.com")      ? SSH_AES128
                                                                  : SSH_AES256;
    derive(secret, h, h, key, k->key, k->cipher == SSH_CHACHA ? 64 : k->cipher == SSH_AES128 ? 16 : 32);
    if (k->cipher != SSH_CHACHA)
        derive(secret, h, h, iv, k->iv, 12);
}

static EVP_PKEY *peer_key(bool x25519, const uint8_t *q, size_t n)
{
    if (x25519)
        return EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, NULL, q, n);
    OSSL_PARAM_BLD *bld = OSSL_PARAM_BLD_new();
    REQUIRE(bld && OSSL_PARAM_BLD_push_utf8_string(bld, OSSL_PKEY_PARAM_GROUP_NAME, "prime256v1", 0) == 1 &&
            OSSL_PARAM_BLD_push_octet_string(bld, OSSL_PKEY_PARAM_PUB_KEY, q, n) == 1);
    OSSL_PARAM *params = OSSL_PARAM_BLD_to_param(bld);
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_name(NULL, "EC", NULL);
    EVP_PKEY *key = NULL;
    REQUIRE(ctx && EVP_PKEY_fromdata_init(ctx) == 1 && EVP_PKEY_fromdata(ctx, &key, EVP_PKEY_PUBLIC_KEY, params) == 1);
    EVP_PKEY_CTX_free(ctx);
    OSSL_PARAM_free(params);
    OSSL_PARAM_BLD_free(bld);
    return key;
}

static size_t sign(EVP_PKEY *k, const EVP_MD *md, const uint8_t *m, size_t n, uint8_t *sig, size_t cap)
{
    EVP_MD_CTX *c = EVP_MD_CTX_new();
    size_t size = cap;
    REQUIRE(c && EVP_DigestSignInit(c, NULL, md, NULL, k) == 1 && EVP_DigestSign(c, sig, &size, m, n) == 1);
    EVP_MD_CTX_free(c);
    return size;
}

/* RFC 4253 sections 7 and 8, the server's half. */
static bool kex(conn_t *c, const char *v_c, const char *v_s, const buf_t *i_s, uint8_t session[32])
{
    server_t *s = c->s;
    static buf_t i_c, k_s, h_in, reply, secret;
    if (receive(c) != 20)
        return false;
    i_c = c->payload;
    reader_t r = {i_c.b + 17, i_c.n - 17};
    size_t kn, hn, cn, sn;
    const uint8_t *kl = get_string(&r, &kn), *hl = get_string(&r, &hn), *cl = get_string(&r, &cn),
                  *sl = get_string(&r, &sn);
    char kexname[64], hostname[64], cs[64], sc[64];
    const char *server_kex = s->kex ? s->kex : "curve25519-sha256,curve25519-sha256@libssh.org,ecdh-sha2-nistp256";
    const char *hosts = s->host == SERVER_ED25519 ? "ssh-ed25519"
                        : s->host == SERVER_ECDSA ? "ecdsa-sha2-nistp256"
                                                  : "rsa-sha2-512,rsa-sha2-256,ssh-rsa";
    const char *ciphers =
        s->ciphers ? s->ciphers : "chacha20-poly1305@openssh.com,aes128-gcm@openssh.com,aes256-gcm@openssh.com";
    if (!agree(kl, kn, server_kex, kexname) || !agree(hl, hn, hosts, hostname) || !agree(cl, cn, ciphers, cs) ||
        !agree(sl, sn, ciphers, sc) || s->no_strict || s->guess)
        return false;
    REQUIRE(listed(kl, kn, "kex-strict-c-v00@openssh.com") && listed(kl, kn, "ext-info-c"));
    strcpy(s->kex_used, kexname);
    strcpy(s->cipher_used, sc);
    bool x25519 = strncmp(kexname, "ecdh", 4);
    if (s->ignore_in_kex) {
        buf_t *b = &reply;
        b->n = 0;
        put8(b, 2);
        put_text(b, "");
        send_packet(c, b);
    }
    if (receive(c) != 30)
        return false;
    r = (reader_t){c->payload.b + 1, c->payload.n - 1};
    uint8_t q_c[65], q_s[65], k[32];
    size_t qn;
    const uint8_t *q = get_string(&r, &qn);
    REQUIRE(qn == (x25519 ? 32u : 65u) && !r.n);
    memcpy(q_c, q, qn);
    EVP_PKEY *mine = x25519 ? EVP_PKEY_Q_keygen(NULL, NULL, "X25519") : EVP_PKEY_Q_keygen(NULL, NULL, "EC", "P-256");
    size_t qs = sizeof q_s, kk = sizeof k;
    if (x25519)
        REQUIRE(EVP_PKEY_get_raw_public_key(mine, q_s, &qs) == 1);
    else
        REQUIRE(EVP_PKEY_get_octet_string_param(mine, OSSL_PKEY_PARAM_ENCODED_PUBLIC_KEY, q_s, qs, &qs) == 1);
    EVP_PKEY *peer = peer_key(x25519, q_c, qn);
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new(mine, NULL);
    REQUIRE(peer && ctx && EVP_PKEY_derive_init(ctx) == 1 && EVP_PKEY_derive_set_peer(ctx, peer) == 1 &&
            EVP_PKEY_derive(ctx, k, &kk) == 1 && kk == 32);
    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(peer);
    EVP_PKEY_free(mine);
    secret.n = 0;
    put_mpint(&secret, k, 32);

    blob(s->host, &k_s);
    h_in.n = 0;
    put_text(&h_in, v_c);
    put_text(&h_in, v_s);
    put_string(&h_in, i_c.b, i_c.n);
    put_string(&h_in, i_s->b, i_s->n);
    put_string(&h_in, k_s.b, k_s.n);
    put_string(&h_in, q_c, qn);
    put_string(&h_in, q_s, qs);
    put(&h_in, secret.b, secret.n);
    uint8_t h[32], signed_h[32], sig[600];
    digest(EVP_sha256(), h_in.b, h_in.n, h);
    memcpy(signed_h, h, 32);
    if (s->wrong_hash)
        signed_h[0] ^= 1;
    buf_t *sb = &h_in;
    sb->n = 0;
    if (s->host == SERVER_ED25519) {
        size_t n = sign(keys[s->host], NULL, signed_h, 32, sig, sizeof sig);
        if (s->flip_signature)
            sig[s->flip_signature - 1] ^= 1;
        put_text(sb, "ssh-ed25519");
        put_string(sb, sig, n);
    } else if (s->host == SERVER_ECDSA) {
        size_t n = sign(keys[s->host], EVP_sha256(), signed_h, 32, sig, sizeof sig);
        const uint8_t *der = sig;
        ECDSA_SIG *e = d2i_ECDSA_SIG(NULL, &der, (long)n);
        REQUIRE(e);
        static buf_t pair;
        pair.n = 0;
        put_bn(&pair, ECDSA_SIG_get0_r(e));
        put_bn(&pair, ECDSA_SIG_get0_s(e));
        ECDSA_SIG_free(e);
        if (s->flip_signature)
            pair.b[s->flip_signature - 1 + 5] ^= 1;
        put_text(sb, "ecdsa-sha2-nistp256");
        put_string(sb, pair.b, pair.n);
    } else {
        bool big = !strcmp(hostname, "rsa-sha2-512");
        size_t n = sign(keys[s->host], big ? EVP_sha512() : EVP_sha256(), signed_h, 32, sig, sizeof sig);
        if (s->flip_signature)
            sig[s->flip_signature - 1] ^= 1;
        put_text(sb, s->ssh_rsa_signature ? "ssh-rsa" : hostname);
        put_string(sb, sig, n);
    }
    reply.n = 0;
    put8(&reply, 31);
    put_string(&reply, k_s.b, k_s.n);
    put_string(&reply, q_s, qs);
    put_string(&reply, sb->b, sb->n);
    send_packet(c, &reply);
    reply.n = 0;
    put8(&reply, 21);
    send_packet(c, &reply);
    if (receive(c) != 21)
        return false;
    uint32_t out_seq = c->out.seq, in_seq = c->in.seq;
    set_keys(&c->out, sc, &secret, h, 'B', 'D');
    set_keys(&c->in, cs, &secret, h, 'A', 'C');
    if (s->no_seq_reset) {
        c->out.seq = out_seq;
        c->in.seq = in_seq;
    }
    if (s->skip_gcm_nonce)
        c->out.iv[11]++;
    memcpy(session, h, 32);
    return true;
}

static void send_simple(conn_t *c, uint8_t type, uint32_t channel)
{
    buf_t *b = &c->payload;
    b->n = 0;
    put8(b, type);
    put32(b, channel);
    send_packet(c, b);
}

static bool login(conn_t *c, const uint8_t session[32], bool *first)
{
    server_t *s = c->s;
    static buf_t signed_data, reply;
    reader_t r = {c->payload.b + 1, c->payload.n - 1};
    size_t n;
    const uint8_t *user = get_string(&r, &n);
    REQUIRE(n < sizeof s->user);
    memcpy(s->user, user, n);
    s->user[n] = 0;
    REQUIRE(get_is(&r, "ssh-connection"));
    s->logins++;
    reply.n = 0;
    if (*first && s->chatty) {
        put8(&reply, 53);
        put_text(&reply, "Welcome to the test server\n");
        put_text(&reply, "");
        send_packet(c, &reply);
        reply.n = 0;
    }
    *first = false;
    bool ok = false;
    size_t mn;
    const uint8_t *method = get_string(&r, &mn);
    if (mn == 8 && !memcmp(method, "password", 8)) {
        REQUIRE(!get8(&r));
        const uint8_t *p = get_string(&r, &n);
        REQUIRE(!r.n);
        s->password_seen = true;
        if (s->change_password) {
            put8(&reply, 60);
            put_text(&reply, "Change it");
            put_text(&reply, "");
            send_packet(c, &reply);
            return false;
        }
        ok = s->password && n == strlen(s->password) && !memcmp(p, s->password, n);
    } else if (mn == 9 && !memcmp(method, "publickey", 9)) {
        REQUIRE(get8(&r) == 1 && get_is(&r, "ssh-ed25519"));
        size_t bn;
        const uint8_t *key_blob = get_string(&r, &bn);
        size_t upto = c->payload.n - r.n;
        size_t sn;
        const uint8_t *sig_blob = get_string(&r, &sn);
        REQUIRE(!r.n && bn == 51);
        reader_t sr = {sig_blob, sn};
        REQUIRE(get_is(&sr, "ssh-ed25519"));
        size_t raw_n;
        const uint8_t *raw = get_string(&sr, &raw_n);
        signed_data.n = 0;
        put_string(&signed_data, session, 32);
        put(&signed_data, c->payload.b, upto);
        EVP_PKEY *k = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, NULL, key_blob + 19, 32);
        EVP_MD_CTX *m = EVP_MD_CTX_new();
        ok = s->user_key && !memcmp(s->user_key, key_blob + 19, 32) && k && m &&
             EVP_DigestVerifyInit(m, NULL, NULL, NULL, k) == 1 &&
             EVP_DigestVerify(m, raw, raw_n, signed_data.b, signed_data.n) == 1;
        EVP_MD_CTX_free(m);
        EVP_PKEY_free(k);
    }
    if (!ok) {
        put8(&reply, 51);
        put_text(&reply, "publickey,password");
        put8(&reply, 0);
        send_packet(c, &reply);
        return false;
    }
    put8(&reply, 52);
    send_packet(c, &reply);
    s->authenticated = true;
    if (s->chatty) {
        reply.n = 0;
        put8(&reply, 80);
        put_text(&reply, "keepalive@openssh.com");
        put8(&reply, 1);
        send_packet(c, &reply);
    }
    if (s->rekey || s->unknown) {
        reply.n = 0;
        put8(&reply, s->rekey ? 20 : 192);
        put(&reply, session, 16);
        send_packet(c, &reply);
    }
    return true;
}

enum { SENT, FULL, CUT };

/* Data within the window and the client's maximum packet. */
static int output(conn_t *c, uint32_t peer, size_t *left, const char *text, size_t n, bool err)
{
    server_t *s = c->s;
    buf_t *b = &c->payload;
    size_t half = n / 2;
    while (n) {
        size_t piece = n < s->max_packet ? n : s->max_packet;
        bool over = false;
        if (piece > *left) {
            if (!s->over_window)
                piece = *left;
            else
                piece = *left + 1, over = true;
        }
        if ((s->cut || s->stall) && piece > half)
            piece = half;
        if (!piece)
            return FULL;
        b->n = 0;
        put8(b, err ? 95 : 94);
        put32(b, peer);
        if (err)
            put32(b, 1);
        put_string(b, text, piece);
        send_packet(c, b);
        if (s->cut)
            return CUT;
        if (s->stall)
            return FULL;
        if (over)
            return FULL;
        text += piece;
        n -= piece;
        *left -= piece;
    }
    return SENT;
}

static void run(conn_t *c)
{
    server_t *s = c->s;
    static buf_t i_s, b;
    char v_c[256];
    const char *v_s = "SSH-2.0-OpenSSH_9.9 test";
    if (s->chatty)
        write_all(c->fd, "Welcome, this line comes first\r\n", 32);
    write_all(c->fd, v_s, strlen(v_s));
    write_all(c->fd, "\r\n", 2);
    size_t vn = 0;
    for (;;) {
        char ch;
        if (!read_all(c->fd, &ch, 1))
            return;
        if (ch == '\n')
            break;
        REQUIRE(vn < sizeof v_c - 1);
        v_c[vn++] = ch;
    }
    if (vn && v_c[vn - 1] == '\r')
        --vn;
    v_c[vn] = 0;
    if (s->ignore_first) {
        b.n = 0;
        put8(&b, 2);
        put_text(&b, "");
        send_packet(c, &b);
    }
    i_s.n = 0;
    uint8_t cookie[16];
    RAND_bytes(cookie, 16);
    put8(&i_s, 20);
    put(&i_s, cookie, 16);
    char list[300];
    int written = snprintf(list, sizeof list, "%s,ext-info-s%s",
             s->kex ? s->kex : "curve25519-sha256,curve25519-sha256@libssh.org,ecdh-sha2-nistp256",
             s->no_strict ? "" : ",kex-strict-s-v00@openssh.com");
    REQUIRE(written > 0 && (size_t)written < sizeof list);
    put_text(&i_s, list);
    put_text(&i_s, s->host == SERVER_ED25519 ? "ssh-ed25519"
                   : s->host == SERVER_ECDSA ? "ecdsa-sha2-nistp256"
                                             : "rsa-sha2-512,rsa-sha2-256,ssh-rsa");
    for (int i = 0; i < 2; ++i)
        put_text(&i_s, s->ciphers ? s->ciphers
                                  : "chacha20-poly1305@openssh.com,aes128-gcm@openssh.com,aes256-gcm@openssh.com");
    for (int i = 0; i < 2; ++i)
        put_text(&i_s, "hmac-sha2-256-etm@openssh.com,hmac-sha2-512");
    for (int i = 0; i < 2; ++i)
        put_text(&i_s, "none,zlib@openssh.com");
    for (int i = 0; i < 2; ++i)
        put_text(&i_s, "");
    put8(&i_s, s->guess);
    put32(&i_s, 0);
    send_packet(c, &i_s);
    uint8_t session[32];
    if (!kex(c, v_c, v_s, &i_s, session))
        return;
    if (s->chatty) {
        b.n = 0;
        put8(&b, 2);
        put_text(&b, "ignore me");
        send_packet(c, &b);
        b.n = 0;
        put8(&b, 4);
        put8(&b, 0);
        put_text(&b, "debug message");
        put_text(&b, "");
        send_packet(c, &b);
    }
    b.n = 0;
    put8(&b, 7);
    put32(&b, 1);
    put_text(&b, "server-sig-algs");
    put_text(&b, "ssh-ed25519,ecdsa-sha2-nistp256,rsa-sha2-512,rsa-sha2-256");
    send_packet(c, &b);
    if (s->big_packet) {
        static char junk[5000];
        b.n = 0;
        put8(&b, 2);
        put_string(&b, junk, sizeof junk);
        send_packet(c, &b);
    }
    bool first = true;
    uint32_t peer = 0;
    size_t left = 0;
    bool cut = false;
    for (;;) {
        int type = receive(c);
        reader_t r = {c->payload.b + 1, c->payload.n ? c->payload.n - 1 : 0};
        size_t n;
        if (type < 0 || type == 1) {
            s->disconnect_seen = type == 1;
            return;
        }
        switch (type) {
        case 5:
            REQUIRE(get_is(&r, "ssh-userauth"));
            b.n = 0;
            put8(&b, 6);
            put_text(&b, "ssh-userauth");
            send_packet(c, &b);
            break;
        case 50:
            login(c, session, &first);
            break;
        case 90:
            REQUIRE(s->authenticated && get_is(&r, "session"));
            peer = get32(&r);
            s->window = get32(&r);
            s->max_packet = get32(&r);
            left = s->window;
            REQUIRE(!r.n);
            b.n = 0;
            if (s->refuse_open) {
                put8(&b, 92);
                put32(&b, peer);
                put32(&b, 1);
                put_text(&b, "no");
                put_text(&b, "");
            } else {
                put8(&b, 91);
                put32(&b, peer);
                put32(&b, 7);
                put32(&b, 2097152);
                put32(&b, 32768);
            }
            send_packet(c, &b);
            break;
        case 98: {
            REQUIRE(get32(&r) == 7 && get_is(&r, "exec") && get8(&r) == 1);
            const uint8_t *cmd = get_string(&r, &n);
            REQUIRE(!r.n && n < sizeof s->command);
            memcpy(s->command, cmd, n);
            s->command[n] = 0;
            if (s->refuse_exec) {
                send_simple(c, 100, peer);
                break;
            }
            send_simple(c, 99, peer);
            if (s->pause_ms)
                usleep(s->pause_ms * 1000);
            if (s->chatty) {
                b.n = 0;
                put8(&b, 98);
                put32(&b, peer);
                put_text(&b, "keepalive@openssh.com");
                put8(&b, 1);
                send_packet(c, &b);
            }
            int sent = output(c, peer, &left, s->output ? s->output : "", s->output ? s->output_size : 0, false);
            if (sent == SENT && s->errors)
                sent = output(c, peer, &left, s->errors, strlen(s->errors), true);
            /* Cut once the client has said EOF, so its write cannot fail. */
            if (sent == CUT) {
                cut = true;
                break;
            }
            if (sent == FULL)
                break;
            send_simple(c, 96, peer);
            b.n = 0;
            put8(&b, 98);
            put32(&b, peer);
            if (s->status >= 0) {
                put_text(&b, "exit-status");
                put8(&b, 0);
                put32(&b, (uint32_t)s->status);
            } else {
                put_text(&b, "exit-signal");
                put8(&b, 0);
                put_text(&b, "KILL");
                put8(&b, 0);
                put_text(&b, "");
                put_text(&b, "");
            }
            send_packet(c, &b);
            send_simple(c, 97, peer);
            break;
        }
        case 82:
            s->request_refused = true;
            break;
        case 100:
            s->channel_request_refused = true;
            break;
        case 96:
            s->eof_seen = true;
            if (cut)
                return;
            break;
        case 97:
            s->close_seen = true;
            break;
        default:
            printf("server: unexpected message %d\n", type);
            exit(EXIT_FAILURE);
        }
    }
}

static pthread_t thread;
static conn_t conn;
static int listening = -1;

static void *serve(void *arg)
{
    (void)arg;
    if (listening >= 0) {
        conn.fd = accept(listening, NULL, NULL);
        listening = -1;
        if (conn.fd < 0)
            return NULL;
    }
    run(&conn);
    close(conn.fd);
    return NULL;
}

void server_start(server_t *s, int fd)
{
    memset(&conn, 0, sizeof conn);
    conn.s = s;
    conn.fd = fd;
    REQUIRE(!pthread_create(&thread, NULL, serve, NULL));
}

void server_accept(server_t *s, int listener)
{
    memset(&conn, 0, sizeof conn);
    conn.s = s;
    listening = listener;
    REQUIRE(!pthread_create(&thread, NULL, serve, NULL));
}

void server_wait(void)
{
    pthread_join(thread, NULL);
}
